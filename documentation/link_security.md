# Link Security

How the STM32 and the ground station set up an authenticated, encrypted
session, and how every packet after that is protected. This extends
[link_protocol.md](link_protocol.md), which defines the unencrypted packets.

## Status

Design agreed Dec 4, 2026, for Slice 3; see [Decisions](#decisions).

Implemented on both ends, Dec 7 to 9, tested on the PC, and run on the board
on Dec 9:

- The STM32 makes an X25519 key in 15 ms and a signature in 14 ms, and
  answers a Hello in 50 ms. The session starts 24 ms later, when the Finish
  checks out.
- After a reset, the daemon's Hellos go unanswered until the STM32 has
  booted, and the session is back about 2.5 s after the reset.
- `on`, `off` and `watch` work over the secured link.
- A `tcpdump` capture shows secured Status packets of 40 bytes (before the
  counters made them 46) every 500 ms
  and secured Keep-alives of 31 bytes every second. The 14 bytes of headers
  are readable and the rest is ciphertext; see [What an eavesdropper
  sees](#what-an-eavesdropper-sees).
- The free heap stays at 10,664 bytes, so the handshake doesn't use the
  heap.

What the code does:

- `app/src/rng.c` and `rng_hw.c`: random bytes from the hardware RNG, with
  its error flags checked; see [The RNG](#the-rng).
- `app/src/identity.c`: the device's signature and the check of the ground
  station's, behind the interface Slice 8 keeps; see [Keys](#keys).
- Monocypher built into the firmware, and the key header generated from
  `keys/`; see [Link keys](build_system.md#link-keys).
- `app/src/link_handshake.c`: the STM32's side of the handshake, answering a
  Hello and checking the Finish, with no I/O.
- `ground_station/kepler_ground/handshake.py`: the ground station's side,
  and a twin of the STM32's for the tests and test vectors.
- `app/src/link_secure.c` and `kepler_ground/secure.py`: the secured
  packets, wrapping and unwrapping plain ones, so the packet code stays as
  it was.
- `tests/vectors/link_handshake.json`: one complete handshake, which both
  sides reproduce, and secured packets each way under its keys; see
  [Testing](#testing).
- `app/src/link.c` and the daemon run it all: the session lifetime below,
  the 500 ms Hello limit, and the refusal of plain commands.

The [counters](#counters) are in Status since Dec 10, tested on the PC but
not yet on the board. Not yet: the attacker tool.

## Goals

From the [threat model](system_threat_model.md):

| Requirement | How this design meets it |
| ----------- | ------------------------ |
| R6: mutually authenticated handshake with ephemeral keys | Ephemeral X25519, with each side signing the handshake using a pinned long-term key |
| R7: AEAD on every frame, never reusing a nonce under one key | ChaCha20-Poly1305 (RFC 8439) on every packet after the handshake, with a nonce built from a 64-bit sequence number and a separate key in each direction |
| R8: sequence numbers with replay protection, both directions | Each receiver accepts only a sequence number higher than the last one it accepted in this session |
| R9: keys from a health-checked hardware RNG | Ephemeral keys come from the STM32's RNG; an RNG error stops the handshake |
| R13: log security events | Counters for bad tags, replays and failed handshakes, sent in Status |

Out of scope, as in the threat model: denial of service on the link. An
attacker on the link can always stop the session; this design makes sure they
can't read it, change it, or take it over.

## Summary

```text
Ground station                                          STM32
(initiator)                                             (responder)

Hello        suite, ground's ephemeral X25519 key  -->
                                                        new ephemeral key
                                                        shared secret
                                                        sign transcript
             <--  STM32's ephemeral key, signature,     Hello reply
                  Finished MAC
check signature and MAC
sign transcript
Finish       signature, Finished MAC               -->
                                                        check both
                                                        session starts

Status, acks <-- ChaCha20-Poly1305, own key, own sequence numbers
Commands     --> ChaCha20-Poly1305, own key, own sequence numbers
```

Three messages, then every packet is encrypted and authenticated. A session
lasts until either end loses the other, and the next connection runs a new
handshake with new ephemeral keys. [Sequence of events](#sequence-of-events)
shows the timing, including restarts, lost packets and attacks.

## Keys

| Key | Type | Private half lives | Public half lives | Slice |
| --- | ---- | ------------------ | ----------------- | ----- |
| Device identity, test | Ed25519 | Built into debug firmware | Ground station | 3 |
| Device identity | ECDSA P-256 | ATECC608B slot, can't be read out | Ground station | 8 |
| Ground station identity | Ed25519 | Ground station host, file permissions only | Built into firmware | 3 |
| Ephemeral key, each side | X25519 | RAM, wiped after the shared secret is computed | Sent in the handshake | 3 |
| Traffic keys | ChaCha20-Poly1305, one per direction | RAM on both ends, wiped when the session ends | Never public | 3 |

- **Pinned, not certified.** Each end knows the other's one public key at
  build or start time. There are no certificates, because there is one
  device and one ground station.
- **The test key stays out of release builds.** The device's Ed25519 test key
  is only built in when a debug switch is on, like `ATECC_PROBE`. A release
  build without the ATECC608 path has no device key and can't handshake.
- **Key files stay out of git.** `make keys` runs
  `tools/keys/make_test_keys.py`, which writes each key pair into `keys/` as
  raw 32-byte files: `device_test.seed` and `.pub`, and `ground.seed` and
  `.pub`, plus the boot test key, `boot_test.seed` and `.pub`, which signs
  the boot images; see [Signing](build_system.md#signing). `.gitignore`
  excludes `keys/`, and the private `.seed` files are
  readable by their owner only. It keeps existing keys unless given
  `FORCE=1`, because a new key means reflashing the firmware and restarting
  the ground station together. CI generates throwaway keys of its own.
- **A generated header carries them into the firmware.**
  `tools/keys/gen_key_header.py` writes the ground station's public key, and
  the device's test seed only when `LINK_TEST_KEY=1`, into
  `build/app/gen/link_keys.h`; see [Link
  keys](build_system.md#link-keys).
- **One interface for the device's signature.** The handshake calls
  `identity_device_alg()` for the Hello reply's algorithm byte and
  `identity_device_sign()` for the signature, and checks the ground
  station's with `identity_ground_verify()`; see `app/inc/identity.h`. In
  Slice 8 only `identity.c` changes. The test key's 64-byte secret form is
  derived from the seed for each signature and wiped after, rather than
  kept in RAM between handshakes.
- The memory and lifetime of each key are in
  [system_memory.md](system_memory.md).

## Handshake

The ground station starts the handshake, as a ground station starts contact
at the beginning of a pass. The handshake packets are CCSDS Space Packets like
the others, sent in the clear: they carry only public keys, signatures and
MACs.

| APID | Name | Type | Direction | Packet size |
| ---- | ---- | ---- | --------- | ----------- |
| `0x030` | Hello | TC | Ground to STM32 | 39 bytes |
| `0x031` | Hello reply | TM | STM32 to ground | 139 bytes |
| `0x032` | Finish | TC | Ground to STM32 | 102 bytes |

### 0x030 Hello

| Offset | Size | Field | Value |
| ------ | ---- | ----- | ----- |
| 0 | 6 | Primary header | |
| 6 | 1 | Suite | `1`: X25519, Ed25519 ground signature, HKDF-SHA-512, ChaCha20-Poly1305 |
| 7 | 32 | Ground ephemeral key | X25519 public key |

### 0x031 Hello reply

| Offset | Size | Field | Value |
| ------ | ---- | ----- | ----- |
| 0 | 6 | Primary header | |
| 6 | 4 | Secondary header | Uptime, as in every TM |
| 10 | 1 | Device signature algorithm | `1`: Ed25519 (Slice 3). `2`: ECDSA P-256 (Slice 8) |
| 11 | 32 | STM32 ephemeral key | X25519 public key |
| 43 | 64 | Device signature | Over `TH2`; see [Key schedule](#key-schedule) |
| 107 | 32 | Device Finished MAC | |

An ECDSA P-256 signature, as `r` then `s`, is also 64 bytes, so Slice 8
changes the algorithm byte and not the layout.

### 0x032 Finish

| Offset | Size | Field | Value |
| ------ | ---- | ----- | ----- |
| 0 | 6 | Primary header | |
| 6 | 64 | Ground signature | Ed25519, over `TH3` |
| 70 | 32 | Ground Finished MAC | |

### Key schedule

`||` is concatenation. `H` is SHA-512. `HMAC` is HMAC-SHA-512, and `Expand` is
HKDF-Expand with SHA-512 (RFC 5869). The context string `C` is the ASCII bytes
of `kepler-link v1`, with no terminator.

```text
TH2       = H(C || Hello || Hello reply up to its ephemeral key)
TH3       = H(C || Hello || whole Hello reply)

shared    = X25519(own ephemeral secret, other side's ephemeral public key)
PRK       = HMAC(key = TH2, message = shared)            (HKDF-Extract)

dev_fin   = Expand(PRK, "device finished", 32)
gnd_fin   = Expand(PRK, "ground finished", 32)
tm_key    = Expand(PRK, "tm key" || TH3, 32)
tc_key    = Expand(PRK, "tc key" || TH3, 32)

Device signature    = Sign(device key, "device signature" || TH2)
Device Finished MAC = first 32 bytes of HMAC(dev_fin, TH2)
Ground signature    = Sign(ground key, "ground signature" || TH3)
Ground Finished MAC = first 32 bytes of HMAC(gnd_fin, TH3)
```

Whole packets go into the transcript, headers included, so a change to any
byte of the handshake, the Suite byte included, breaks both signatures.

### What each side does

**STM32, on a Hello:**

1. Checks 1 to 5 of [Receiving a packet](link_protocol.md#receiving-a-packet),
   then the Data length and the Suite. Discards the Hello if any fails.
2. Ignores the Hello if it processed one in the last 500 ms. Each Hello costs
   it a key generation, a key exchange and a signature, so this limits what
   a flood of them can cost.
3. Draws 32 bytes from the RNG for its ephemeral secret. On an RNG error it
   stops, counts a failed handshake and sends nothing.
4. Computes `shared`, and discards the Hello if `shared` is all zeros, which
   means the ground's key was a low-order point (RFC 7748, section 6.1).
   Wipes its ephemeral secret.
5. Derives the keys, signs, sends the Hello reply, and keeps the result as a
   pending handshake. A new Hello replaces a pending one.

**Ground station, on a Hello reply:** checks that it matches the Hello it
sent last, then checks the MAC and the device signature. If both pass, it
sends Finish and starts the session. If either fails, it counts a failed
handshake and sends a new Hello after a short delay.

**STM32, on a Finish:** checks the MAC and the ground signature against the
pending handshake. If both pass, the pending handshake becomes the session,
replacing any current one. If either fails, it discards the pending handshake
and counts a failed handshake. It doesn't acknowledge a Finish either way.
The first Status under the new keys tells the ground station the session is
up.

The STM32 keeps its current session while a new handshake is pending, and
replaces it only once Finish checks out. Otherwise anyone could end a working
session by sending a Hello.

## Secured packets

After the handshake, every packet except the three handshake packets is
secured. Its primary header stays readable, as CCSDS SDLS does, so the
packet can still be routed and counted, but it's authenticated.

```text
+----------------+------------------+------------------------+-----------+
| Primary header | Security header  | Encrypted:             | Tag       |
| 6 bytes        | 8 bytes          | secondary header (TM)  | 16 bytes  |
| in the clear   | sequence number  | and user data          |           |
+----------------+------------------+------------------------+-----------+
|<----- associated data ----------->|
```

- **Data length** counts everything after the primary header, as before. A
  secured Status is 6 + 8 + 16 + 16 = 46 bytes.
- **Sequence number:** 64 bits, big-endian. Each sender keeps one per session,
  starting at 0 and adding 1 for every secured packet it sends, of any APID.
  A sender ends the session rather than send number 2^64 - 1, which at two
  packets a second would take far longer than the hardware will last.
- **Nonce:** 4 zero bytes, then the sequence number: 12 bytes, as RFC 8439
  needs. Each direction has its own key, so the two ends can use the same
  sequence numbers without sharing a nonce.
- **The 14-bit sequence count stays** in the primary header and keeps its job
  of spotting lost packets and matching acknowledgements.

### What an eavesdropper sees

The primary header and the sequence number are associated data: they're
authenticated but not encrypted. So someone watching the network can't read
the inputs, outputs, uptime or counters, or change anything without failing
the tag, but they can still see:

- the kind of each packet, from its APID and its length;
- when packets are sent, and how many;
- both sequence numbers.

So a watcher can tell when a command is sent, but not what it does. Hiding
that would need padding and cover traffic, which this demo doesn't need. A
capture on the board on Dec 9 shows exactly this. A secured Status, for
example, from before the counters made it 46 bytes:

```text
08 10 c3 2b 00 21 | 00 00 00 00 00 00 03 2b | 1d ad fa ... | ... 86 a9 f7 83
primary header    | sequence number 811     | ciphertext  | tag
```

To look at the link yourself, the Wireshark profile in
[tools/wireshark/](../tools/wireshark/README.md) has a filter button for each
kind of packet.

### Receiving a secured packet

After checks 1 to 5 of [Receiving a
packet](link_protocol.md#receiving-a-packet), the receiver:

1. Discards the packet if there's no session, or if it's too short to hold a
   security header and a tag.
2. Checks the tag with the receive key, and discards the packet and counts a
   bad tag if it fails.
3. Discards the packet and counts a replay if its sequence number isn't
   higher than the last one accepted in this session. Then it records the new
   number.
4. Carries on with checks 6 to 8 on the decrypted packet, as in Slice 2.

The tag is checked before the sequence number, so only authenticated packets
can raise the replay counter. A forged packet with an old number counts as a
bad tag.

Accepting only a higher number drops packets that arrive out of order. UDP
over one cable or one Wi-Fi hop rarely reorders, and a dropped command is sent
again when its acknowledgement doesn't arrive. A window of recent numbers, as
IPsec and DTLS use, can come later if reordering shows up.

An unencrypted Set outputs or Keep-alive is discarded without an
acknowledgement, with or without a session, so an attacker can't bypass the
encryption by sending a plain command.

## Session lifetime

- **The STM32 boots with no session** and sends nothing but Hello replies
  until a handshake completes. Status and acknowledgements need a session.
- **The ground station sends a Hello** when it starts, and again every 2 s
  until a session is up.
- **The STM32 ends the session** when the ground station is lost, after
  `LINK_GS_TIMEOUT_MS` (3000 ms) without a valid TC. It wipes the keys and
  stops sending Status.
- **The ground station ends the session** when the STM32 is lost, after
  `STM32_TIMEOUT_S` (1.5 s) without a valid Status, and starts a new
  handshake.
- **Either end restarting** loses its keys, so the other end loses contact and
  the two run a new handshake.

So each contact gets fresh keys, and keys live for minutes or hours, not the
life of the device.

## Sequence of events

Time runs down the page. In every diagram:

```text
----->   handshake packet, unencrypted
=====>   secured packet: encrypted and authenticated
  x      packet lost, or discarded by the receiver
```

### A contact, from boot to loss

```text
         Ground station                             STM32
         --------------                             -----
                                                    boots: no session,
                                                    sends nothing

t0       daemon starts
         new ephemeral key
         Hello                --- Hello -------->   suite and length OK
                                                    new ephemeral key (RNG)
                                                    shared secret, keys
                                                    signs TH2
                              <-- Hello reply ---   handshake pending
         shared secret, keys
         checks MAC and
         device signature
         signs TH3
         session starts       --- Finish ------->   checks MAC and ground
                                                    signature
                                                    session starts

t0 +     first secured Status <== Status #0 =====   next 500 ms tick
< 0.5 s  confirms the session

         every 1 s            == Keep-alive ====>   valid TC: not acked
         every 500 ms         <== Status ========
         kepler-ground on 1   == Set outputs ===>   applies it
                              <== Command ack ===

t1       daemon stops         (nothing more)
t1 + 3 s                                            no valid TC for 3 s:
                                                    ground station lost,
                                                    ends the session,
                                                    wipes keys, no Status
```

The next time the daemon starts, it runs the same handshake again, with new
ephemeral keys and new traffic keys.

### The STM32 restarts

```text
         Ground station                             STM32
         --------------                             -----
         session running      <== Status ========
                                                    resets: keys lost
         Keep-alive           == Keep-alive =x==>   no session: discarded
t2       last Status
t2 + 1.5 s
         STM32 lost
         ends the session,
         wipes keys
         Hello                --- Hello -------->   new handshake, as above
```

### A handshake packet is lost

```text
         Ground station                             STM32
         --------------                             -----
         Hello                --- Hello -------->
                              <-- Hello reply x--   handshake pending
t3 + 2 s no reply:
         new Hello            --- Hello -------->   replaces the pending one
                              <-- Hello reply ---
         Finish               --- Finish ------->   session starts
```

A lost Finish ends the same way: the ground station gets no Status under the
new keys, loses the STM32 after 1.5 s, and starts again.

### A stray Hello during a session

```text
         Ground station          Attacker           STM32
         --------------          --------           -----
         session running      <== Status ========
                                 Hello ---------->  handshake pending,
                                                    session unchanged
                                       <---------   Hello reply
         no Hello sent:       <-- Hello reply ---
         ignored
                              <== Status ========   still the old keys
```

The attacker can't send a valid Finish without the ground station's private
key, so the pending handshake never replaces the session.

### A man in the middle swaps the keys

```text
         Ground station          Attacker           STM32
         --------------          --------           -----
         Hello, key eG    --->   replaces eG
                                 with eA   ------>  signs TH2 over
                                                    eA and eS
                                 replaces eS <----  Hello reply
         Hello reply      <---   with eB
         TH2 over eG and eB:
         device signature
         fails
         failed handshake +1,
         no Finish
t4 + 2 s new Hello
```

The attacker can make each side compute a shared secret with itself, but
can't re-sign the transcript, so no session is set up. The STM32's pending
handshake is never finished.

## Counters

The STM32 adds three 16-bit counters to Status, each counting since boot and
stopping at 65535: bad tags, replays and failed handshakes. The layout is in
[link_protocol.md](link_protocol.md#0x010-status). They stop rather than
wrap, so a flood of forged packets can't bring a counter back to a small
number that looks harmless.

| Counter | Counts at the STM32 |
| ------- | ------------------- |
| Bad tags | A TC other than Hello and Finish, in a session, that fails its tag or is too short to be secured. A plain command counts here. |
| Replays | A TC whose tag is right but whose sequence number isn't above the last one accepted |
| Failed handshakes | A Hello the STM32 couldn't answer: an RNG error, a low-order ephemeral key, or no identity key. And a Finish that doesn't check out: no Hello answered before it, or a wrong MAC or signature. |

Not counted: a TC with no session, a Hello or Finish of the wrong length or
suite, and a Hello less than 500 ms after the last. They're dropped and logged.
Counting them would let anyone raise a counter with packets that can't do
anything.

The ground station keeps the same three counters for what it receives: bad
tags and replays for TM, and failed handshakes for Hello replies that don't
check out. They count since the daemon started.

- `kepler-ground status` shows both sides' counters.
- `kepler-ground watch` shows the STM32's in a `SEC` column, as bad
  tags/replays/failed handshakes. It marks a line when a counter on either
  side goes up, for example `STM32 BAD TAGS +1` or `GROUND REPLAYS +1`. The
  STM32's counters start again from 0 when it restarts, which isn't marked.

## Handling secrets

- Never log keys, ephemeral secrets, the shared secret, `PRK`, nonces or MACs.
  Log events and counters only.
- Wipe each secret with `crypto_wipe` as soon as it's no longer needed: the
  ephemeral secret after `shared`, `shared` and `PRK` after the keys are
  derived, the traffic keys when the session ends.
- Keep the session state in a static structure owned by `linkTask`, not on its
  stack, so it can be wiped in one place and placed in DTCM later.
- Compare MACs with `crypto_verify32`, which takes the same time whatever the
  bytes.

## The RNG

The ephemeral keys come from the STM32's hardware RNG, through `rng_fill()`
in `app/src/rng.c`:

- **It reads the registers itself.** `HAL_RNG_GenerateRandomNumber()` only
  waits for data ready; it never looks at the seed or clock error flags.
  `rng_hw.c` checks them before taking each word, and again after reading
  it, because a word made while an error was raised can't be trusted
  either. See
  [known_issues.md](known_issues.md#hal-rng-polling-ignores-the-rng-error-flags).
- **Any error gives nothing.** On a seed error, a clock error, no data
  within 2 ms, or the same 32-bit word twice in a row, `rng_fill()` zeroes
  the whole buffer, restarts the RNG and returns the error. The handshake
  then stops, as step 3 of [What each side does](#what-each-side-does)
  says. It doesn't retry: the ground station's next Hello does.
- **The repeated word check** is the continuous test FIPS 140-2 asked for,
  within each call only, so no random word is kept after the call. A
  healthy RNG fails it once in 2^32 words, which costs one handshake.
- **It's counted.** `rng_error_count()` gives the errors since boot, for the
  logs and the failed-handshake counter.

At startup, `linkTask` draws an X25519 key and makes one identity signature
as a check, and logs how long each takes; it logs no key.

## Background: SIGMA

The handshake follows SIGMA, a family of authenticated key exchanges that
Hugo Krawczyk published in 2003. IKEv2, the IPsec key exchange, is built on
it, and the TLS 1.3 handshake has the same shape.

### The problem it solves

A plain Diffie-Hellman exchange, X25519 here, gives both sides a shared
secret, but doesn't tell either side who is on the other end. A man in the
middle can run one exchange with each side and pass traffic between them.
SIGMA, short for "SIGn-and-MAc", adds two things:

- **Sign:** each side signs both ephemeral public keys with its long-term
  identity key. If an attacker swaps a key, the signature no longer matches.
- **MAC:** each side also sends a MAC of its identity, under a key derived
  from the new shared secret. That proves it computed the secret, and binds
  "who I am" to "this session". Without it, an attacker can get a session
  accepted as belonging to the wrong identity, which is called an identity
  misbinding attack.

### SIGMA-I's three messages

`g^x` and `g^y` are the two ephemeral public keys, and `Enc` is encryption
under a key derived from the shared secret.

```text
Initiator (I)                                   Responder (R)

g^x                       ------------------>

                          <------------------   g^y,
                                                Enc( ID_R, Sig_R(g^x, g^y),
                                                     MAC(ID_R) )

Enc( ID_I, Sig_I(g^y, g^x),
     MAC(ID_I) )          ------------------>
```

### The variants

They differ in whose identity is hidden from someone watching the link:

| Variant | Identity protection |
| ------- | ------------------- |
| Basic SIGMA | None: identities are sent in the clear |
| SIGMA-I | Both identities are encrypted. The initiator's is safe even from an active attacker, because it's sent only after the responder has proved who it is. The responder's is protected from passive eavesdroppers only. |
| SIGMA-R | The reverse: the responder's identity gets the stronger protection |

### What this design takes from it

- **Kept:** the three-message flow, a signature over both ephemeral keys from
  each side, and a Finished MAC under a key derived from the shared secret.
- **Left out:** identity encryption, the "-I" part, and identities in the
  messages at all. Each end has one pinned public key for the other, so
  there's nothing to hide and no other identity to misbind to.
- **From TLS 1.3:** the signatures and MACs cover a hash of the whole
  transcript so far, not only the two keys or an identity. Any change to any
  handshake byte breaks them, and the MAC still proves both ends derived the
  same key.

## Why this design

- **SIGMA's sign-and-MAC structure, without identity hiding.** See
  [Background: SIGMA](#background-sigma). Signing both ephemeral keys stops a
  man in the middle from swapping them, and the identities are fixed and
  public, so hiding them would only make the handshake harder to read and to
  test.
- **Signatures rather than Noise.** A Noise pattern such as `KK` would also
  fit, but it authenticates with Diffie-Hellman between static keys. The
  device key from Slice 8 is an ATECC608 P-256 signing key, which can't take
  part in an X25519 exchange, so signatures keep one design for both slices.
- **Separate keys per direction**, so the two ends can count sequence numbers
  independently without ever sharing a nonce.
- **SHA-512 throughout**, because Ed25519 already needs it and Monocypher
  provides SHA-512, HMAC and HKDF in the same optional file.

## Slice 8 changes

- The device signs with the ATECC608: ECDSA P-256 over SHA-256 of `"device
  signature" || TH2`, with the hash computed on the chip. The Hello reply's
  algorithm byte becomes `2`, and the ground station checks it against the
  device's P-256 public key.
- The software test key and its debug switch go away from that build.
- Nothing else in the handshake or the secured packets changes.

## Libraries

| End | Library | Gives |
| --- | ------- | ----- |
| STM32 | Monocypher 4.0.2, `monocypher.c` | X25519, ChaCha20-Poly1305 (`crypto_aead_init_ietf`), `crypto_wipe`, `crypto_verify32` |
| STM32 | Monocypher 4.0.2, `optional/monocypher-ed25519.c` | Ed25519 with SHA-512 (RFC 8032), SHA-512, HMAC-SHA-512, HKDF-SHA-512 |
| Ground station | `cryptography` (Python) | X25519, Ed25519, ChaCha20-Poly1305, HMAC and HKDF with SHA-512, and ECDSA P-256 for Slice 8 |

Monocypher's own `crypto_eddsa_*` functions use BLAKE2b, not SHA-512, so they
don't match RFC 8032 Ed25519. The STM32 must use the `crypto_ed25519_*`
functions from the optional file. The Slice 4 bootloader uses the same ones.

## Testing

- **Published vectors** for each primitive on the PC: RFC 7748 (X25519), RFC
  8032 (Ed25519), RFC 8439 (ChaCha20-Poly1305), RFC 4231 (HMAC-SHA-512),
  and RFC 5869's HKDF inputs with SHA-512. Done Dec 5, in both the C and the
  Python tests; see [Crypto test
  vectors](build_system.md#crypto-test-vectors).
- **Shared handshake vectors** in `tests/vectors/`, like the packet vectors:
  fixed ephemeral secrets and identity keys, with the expected Hello, Hello
  reply, Finish, traffic keys and one secured packet each way. Ed25519
  signatures are deterministic, so these are fixed bytes, and the C and
  Python sides must both reproduce them. The handshake part is done (Dec 7):
  `link_handshake.json`, with RFC 8032 identity keys and RFC 7748 section
  6.1's ephemeral keys, so its shared secret is a published value. See
  [Handshake tests](build_system.md#handshake-tests). The secured packets
  each way are done too (Dec 9), including one with a sequence number above
  2^32.
- **Negative tests:** a bit flipped in each handshake field, a swapped
  ephemeral key, a replayed Finish, a replayed and a reordered secured
  packet, an unencrypted command, an RNG error. The RNG wrapper's own
  errors are tested since Dec 7, with a fake RNG; see [Firmware crypto
  tests](build_system.md#firmware-crypto-tests). Since Dec 11, every RNG
  error is also tested stopping the handshake: no reply, nothing pending,
  a failed handshake counted, and the next Hello answered; see [Hello
  tests](build_system.md#hello-tests).
- **Nonces never repeat:** the sender's sequence number only goes up, and the
  session ends before it could wrap.

## Decisions

Agreed on Dec 4:

1. **The STM32 ends the session when the ground station is lost** (3 s
   without a valid TC), so it stops sending Status until a new handshake.
   Keeping the session until a new one replaces it was the alternative.
2. **`cryptography` is the ground station's first runtime dependency.**
   PyNaCl is smaller but has no P-256, which Slice 8 needs.
3. **Monocypher 4.0.2 is a git submodule** at
   `vendors/loupvaillant/monocypher`, like Unity. It's dual-licensed CC0 or
   BSD-2-Clause.
4. **Test keys are generated by a script into a git-ignored `keys/`
   directory**, with the ground station's private key there too until the Pi
   is set up.

## References

- H. Krawczyk, "SIGMA: the 'SIGn-and-MAc' Approach to Authenticated
  Diffie-Hellman and its Use in the IKE Protocols", CRYPTO 2003.
- RFC 7748, Elliptic Curves for Security (X25519).
- RFC 8032, Edwards-Curve Digital Signature Algorithm (Ed25519).
- RFC 8439, ChaCha20 and Poly1305 for IETF Protocols.
- RFC 5869, HMAC-based Extract-and-Expand Key Derivation Function (HKDF).
- RFC 8446, TLS 1.3, for the transcript hash and Finished MAC pattern.
- CCSDS 355.0-B, Space Data Link Security Protocol.
- [Monocypher manual](https://monocypher.org/manual/).
