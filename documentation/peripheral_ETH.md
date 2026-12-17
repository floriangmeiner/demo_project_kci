# Ethernet Peripheral

How Ethernet is set up on the STM32F746G-DISCO, using FreeRTOS, lwIP and DMA, to
carry the encrypted UDP link to the Raspberry Pi 5.

These values are from the CubeMX project (`kepler_demo_stm32f746g-disco.ioc`)
and the generated code. Ethernet works on the board: it answers pings at
`10.1.1.123` from a wired host (Nov 26), and the UDP link works over the home
network (Dec 2; see [UDP link](#udp-link)). TFTP and the memory placement
below haven't been tested, so the recommendations are proposals until they
are.

## UDP link

`linkTask` runs `link_run()` from `app/src/link.c`, using lwIP's socket API.
It uses UDP port 5005 on both ends, and the ground station's address is set in
`app/inc/link.h`.

- It sends the packets in [link_protocol.md](link_protocol.md): Status every
  500 ms and when a CAN module input changes, and a Command acknowledgement
  for each telecommand. Set outputs goes to `canOpenTask` through
  `app/src/io_state.c`.
- It drops datagrams from any address but the ground station's.
- The ground station sends a Keep-alive every second. After 3000 ms with no
  valid telecommand (`LINK_GS_TIMEOUT_MS`), `linkTask` logs the ground
  station as lost, and as found again at the next one. It does nothing else
  yet.
- It logs to SystemView's Terminal window; see [Messages the firmware
  logs](tracing_systemview.md#messages-the-firmware-logs).
- It waits with `select()`, so lwIP's `LWIP_SO_RCVTIMEO` can stay off.
- It waits until `MX_LWIP_Init()` in `defaultTask` has brought the interface
  up before opening its socket.

For now the board is on the home network (`10.1.1.0/24`, router at
`10.1.1.1`), and the ground station is the laptop at `10.1.1.214`. Before
going back to the direct cable, change `LINK_GS_IP0` to `LINK_GS_IP3` to the
Pi's address, and give the Pi an address that isn't on the home subnet's
interface. The plan's `10.1.1.1` is the home router's address, so the Pi can't
use it while its Wi-Fi is on `10.1.1.0/24`.

Tested from the laptop over Wi-Fi:

- **Dec 2,** with the bring-up version, which sent a heartbeat line every
  second and echoed datagrams back: a 5-byte and a 400-byte datagram came
  back unchanged, in 3.5 ms and 11.3 ms.
- **Dec 3,** with the packet format: Status arrived every 500 ms. Set outputs
  was acknowledged with result 0, and the next Status showed the new outputs
  and one more command accepted. A command with a reserved bit was
  acknowledged with result 3 and counted as rejected.

## Settings

| Setting            | Value                         | Status                                     |
| ------------------ | ----------------------------- | ------------------------------------------ |
| Interface and PHY  | RMII, LAN8742                 | Good                                       |
| RX mode            | Interrupt                     | Good: a task wakes when a frame arrives    |
| Ethernet interrupt | On, priority 6                | Good: FreeRTOS `FromISR` calls are allowed |
| lwIP               | 2.1.2 (ST's Cube version)     | Good                                       |
| FreeRTOS           | CMSIS-RTOS v2                 | Good                                       |
| DHCP               | Off                           | Good: the direct cable has no DHCP server  |
| STM32 IP address   | `10.1.1.123`                  | Good                                       |
| Netmask            | `255.255.255.0`               | Good                                       |
| Gateway            | `10.1.1.1`                    | Not needed on a direct cable, but harmless |
| Default task stack | 1024 words (4 KB)             | Good if lwIP starts from this task         |
| FreeRTOS heap      | 32,768 bytes                  | Good: see [Memory](middleware_RTOS.md#memory) |
| Descriptor and buffer addresses | Not set          | **Open:** see [Memory placement](#memory-placement) |
| Data cache         | Not enabled                   | Good: off by decision, see [Caches](#caches) |
| Instruction cache  | Enabled                       | Good: see [core_cortexM7.md](core_cortexM7.md) |

CubeMX shows addresses with leading zeros, such as `010.001.001.123`. These are
still decimal values. The Pi needs a static address on the same subnet, such as
`10.1.1.1`.

### Pins

| Signal      | STM32 pin |
| ----------- | --------- |
| `REF_CLK`   | `PA1`     |
| `MDIO`      | `PA2`     |
| `MDC`       | `PC1`     |
| `CRS_DV`    | `PA7`     |
| `RXD0`      | `PC4`     |
| `RXD1`      | `PC5`     |
| `TX_EN`     | `PG11`    |
| `TXD0`      | `PG13`    |
| `TXD1`      | `PG14`    |

These go to the on-board PHY and RJ45 connector CN9, so they don't need any
wiring.

## Network protocols

lwIP provides the network protocols. The values below come from the `.ioc`, or
from lwIP's defaults where the `.ioc` and `lwipopts.h` don't list a setting.

### Enabled

| Protocol | Layer     | General function                                     | How it's useful here                                                        |
| -------- | --------- | ---------------------------------------------------- | --------------------------------------------------------------------------- |
| Ethernet | Link      | Carries frames between devices on the same cable     | The physical link from the STM32 to the Pi                                  |
| ARP      | Link      | Finds the Ethernet (MAC) address for an IP address   | Lets the STM32 and Pi find each other from their static IPs                 |
| IPv4     | Network   | Addresses packets and routes them between networks   | Carries the `10.1.1.x` addressing, and splits or rejoins oversized packets  |
| ICMP     | Network   | Sends network status and error messages              | Makes `ping` work, which is the quickest first test of the link             |
| UDP      | Transport | Sends individual packets, with no connection or retries | Carries telemetry and commands; a late reading is better replaced than resent |
| TCP      | Transport | Sends a reliable, ordered byte stream over a connection | Not used by this project; on by default (see below)                         |
| TFTP     | Application | Transfers files in small numbered blocks over UDP  | Loads signed firmware images onto the board, only after an authenticated Update command (code written Dec 17, 2026, not yet tested on the board) |

Each protocol is carried inside the one below it:

```text
Encrypted telemetry or command (our protocol, not part of lwIP)
  inside UDP (which port)
    inside IPv4 (which device)
      inside Ethernet (which MAC address on the cable)
```

ARP and ICMP are helpers that work alongside this. They don't carry application
data.

**Why UDP:** the link is soft real-time, and telemetry goes out every 500 ms. If
a packet is lost, the next one replaces it, whereas TCP would hold up newer data
while resending the old. Commands still need confirming, so the design adds its
own command IDs and acknowledgements. UDP also doesn't protect data, which is
what the AEAD encryption and replay protection are for.

**Recommendation for TCP:** turn it off in lwIP if nothing ends up using it.
That saves memory and removes code an attacker could reach over the link.

**Security note:** ARP and ICMP have no authentication, so someone on the link
could fake their messages. That could disrupt traffic or redirect it, but they
couldn't read or forge commands, because that protection comes from the
encrypted link above them.

### Loading firmware images with TFTP

The Pi sends a signed image to a TFTP server in the running application, on UDP
port 69, using lwIP's TFTP server. `LWIP_TFTP` is enabled in CubeMX as of Nov
5. The code was written on Dec 17, 2026, in `app/src/update.c` (the rules,
with host tests) and `app/src/update_hw.c`, and isn't tested on the board
yet. See [lwIP's TFTP server](#lwips-tftp-server) for its settings and what our
callbacks do, and [link_protocol.md](link_protocol.md#0x023-update) for the
commands.

```text
Ground station: Update, with the image's length, over the secured link
  |
linkTask erases just enough 4 KB subsectors of the slot that isn't good,
one per pass of its loop, then turns the TFTP server on: Update report, Ready
  |
Pi: tftp -m binary 10.1.1.123 -c put image.bin
  |
tcpip_thread writes each 512-byte block to the slot
  |
linkTask turns the server off, reads the slot back and hashes it with
SHA-512: Update report, Received, with the hash
  |
Ground station: compares the hash with sha512sum of its file, then Install
  |
linkTask marks the slot pending and restarts
  |
Boot stage 2 verifies the signature and version, then installs the image
```

Things to design for:

- **TFTP has no security of its own.** It has no login or encryption, so anyone
  on the link could try to send a file. An image without a valid signature is
  still refused at boot, but someone could keep overwriting the inactive slot to
  disrupt an update. Keep the server off until the ground station sends an
  authenticated "update" command over the encrypted link, and turn it off again
  afterward.
- **The image isn't secret.** TFTP sends it unencrypted, so a capture reveals
  the firmware. That's acceptable here because no secrets are stored in images.
- **Slow flash can stall the network.** lwIP's TFTP server runs on lwIP's raw
  API, so its callbacks run in `tcpip_thread`. Erasing QSPI inside a callback
  would block all network traffic, so the slot is erased before the transfer
  starts, by `linkTask`, one 4 KB subsector (at most 0.8 s) per pass of its
  loop, checking in with the watchdog between them.
- **The server can't check who sends.** lwIP's server calls our `open`
  before it records the sender, so while it's on, any host on the network
  could send the image. It's on only between Ready and the end of one
  transfer, or 60 s. Nothing is installed without Install over the secured
  link after the ground station has checked the hash, and boot stage 2
  checks the signature anyway.
- **Only the application receives images.** The bootloader has no network code,
  which keeps it small and easier to trust.
- **An interrupted transfer must be harmless.** Only mark an update as pending
  after the full image has arrived. The active slot is never touched.

#### Checking that an image is complete and correct

TFTP runs over UDP. It sends numbered 512-byte blocks and waits for each one to
be acknowledged. It can say a transfer finished, but not that the image is
correct.

**Complete:**

- **End of transfer:** a block shorter than 512 bytes, including an empty one,
  ends the transfer. If the image size is an exact multiple of 512, the sender
  adds an empty last block.
- **The Pi's view:** `tftp put` exits successfully once the last block is
  acknowledged, and fails on a timeout or an error packet.
- **The STM32's view:** lwIP's TFTP server calls the close callback when the
  transfer ends. Treat that as "ended", not "succeeded": `tftp_server.c` calls
  the same callback, with no status, after the last block, after a failed
  write, after 10 seconds with no packet, and from `tftp_cleanup`.
- **The two views can disagree.** The server closes as soon as it acknowledges
  the last block. If that acknowledgment is lost, the Pi resends the block, gets
  a "No connection" error and reports a failure, although the STM32 has the
  whole image. The length and hash report below settles which side is right.
- **Length check:** the signed image header holds the image length. At close,
  compare the bytes written with it. If they differ, discard the slot and mark
  nothing as pending.

**Correct:** the UDP and Ethernet checksums only catch damage to single packets
in transit. They miss a failed flash write, a block written to the wrong place
and the wrong file. Check in layers:

| Check | Where | Catches |
| ----- | ----- | ------- |
| Bytes received equal the header length | STM32, at close | Short or overlong transfers |
| Read the slot back from QSPI and hash it | STM32, after writing | Failed flash programming, block placement bugs |
| Report the length and hash over the encrypted link, and the daemon compares them with its own | Pi | The wrong file sent, or any mismatch, shown at once |
| Ed25519 signature over the image | Boot stage 2, at boot | Tampering, a wrong key, anything the checks above missed |
| Check again after copying to internal flash | Boot stage 2 | Copy errors, and the check-then-use gap (threat model R5) |

The signature check is the security check. The earlier checks give the ground
station a quick answer before any restart. The application could also run the
signature check before restarting, using boot stage 2's code, so a bad image is
refused without a reboot.

**Use binary mode.** Some `tftp` clients default to netascii mode, which
rewrites line endings and corrupts a binary image. Use `tftp -m binary`, `mode
binary` at the client's prompt, or octet mode in a Python client. The length
and hash checks would catch it, but it's easy to lose time on.

#### lwIP's TFTP server

CubeMX location: Pinout & Configuration > Middleware and Software Packs > LWIP >
Configuration. The first two rows are in the `.ioc` and `lwipopts.h`. The rest
are lwIP's defaults from `tftp_opts.h`, which CubeMX doesn't show.

| Setting | Value | What it does |
| ------- | ----- | ------------ |
| `LWIP_TFTP` | 1 | Builds lwIP's TFTP server (`tftp_server.c`) |
| `TFTP_MAX_FILENAME_LEN` | 32 (default 20) | Longest filename accepted; longer requests get an error |
| `TFTP_PORT` | 69 | Port the server listens on |
| `TFTP_TIMEOUT_MSECS` | 10,000 | Silence after which a transfer is abandoned and closed |
| `TFTP_MAX_RETRIES` | 5 | Resends of a data block, which only happen when the board sends a file |
| `TFTP_DEBUG` | Off | lwIP's debug messages for TFTP |

How lwIP 2.1.2's server behaves, from reading `tftp_server.c`:

- **One port:** it uses a single UDP socket on port 69 for the whole transfer,
  rather than moving to a new port as many TFTP servers do. Only the Pi's side
  uses a new port.
- **One transfer at a time:** a request from another address or port gets an
  error while a transfer is running.
- **Image size limit:** block numbers are 16 bits, so a transfer tops out at
  about 32 MB, far above any application image.
- **No checks of its own:** it passes the filename and mode to our `open`
  callback and accepts reads as well as writes. Refusing anything is up to us.

What our callbacks must do:

| Callback | Must do |
| -------- | ------- |
| `open` | Return `NULL`, which refuses the request, unless it's a write, the mode is `octet` (compared without case) and an authenticated Update has made the slot Ready. Reads are refused, so slots can't be downloaded |
| `write` | Write the block to the slot after the bytes so far: lwIP calls it once per new block, in order. Copy with `pbuf_copy_partial`, because a packet can be split across several pbufs. Return a negative value on a flash error, or a block past the Length from Update, which stops the transfer |
| `close` | Only note that the transfer ended. `linkTask` then compares the bytes written with Update's Length, reads the slot back and hashes it, reports, and turns the server off; `tftp_cleanup` can't be called from inside the callback |

`tftp_init` and `tftp_cleanup` use lwIP's raw API, so call them in
`tcpip_thread`, for example through `tcpip_callback`, not directly from
`linkTask`. All three callbacks also run in `tcpip_thread`. Each 512-byte block
is two 256-byte QSPI pages, which take about 1 ms to program, or up to 10 ms at
the datasheet maximum (see [Erase and program
times](peripheral_QSPI.md#erase-and-program-times)). Other
network traffic waits for that time.

### Turned off

| Protocol or service | General function                          | Why it's off                                  |
| ------------------- | ----------------------------------------- | --------------------------------------------- |
| DHCP                | Assigns IP addresses automatically        | Static IPs; the direct cable has no server    |
| DNS                 | Turns names into IP addresses             | Devices use IP addresses directly             |
| AutoIP              | Picks an address when there's no DHCP     | Static IPs                                    |
| IPv6                | Newer version of IP                       | IPv4 is enough for a direct cable             |
| IGMP                | Manages multicast groups                  | There are only two devices on the link        |
| HTTP server (HTTPD) | Serves web pages                          | No web interface, and less to attack          |
| SNMP                | Monitors and manages network devices      | Telemetry already reports status              |
| SNTP                | Sets the clock from a time server         | Not needed: there's no server on the link     |

## DMA

DMA isn't optional here. The F746's Ethernet controller has its own built-in
DMA, and ST's driver only works through it. This is also the simplest setup.

**Why CubeMX shows no DMA options for Ethernet:** CubeMX's DMA Settings tab is
for the general-purpose DMA1 and DMA2 controllers, where you choose a stream and
channel. The Ethernet controller doesn't use those. Its DMA is part of the
Ethernet peripheral, so there's nothing to assign, and it's always in use. It's
configured through descriptors and buffers instead: the driver sets them up, and
[Memory placement](#memory-placement) covers where they go.

### What DMA does

DMA moves network data between the Ethernet controller and RAM without the CPU.
A received frame takes this path:

```text
Frame arrives from the PHY
  |
Ethernet DMA copies it into a receive buffer in RAM (no CPU involved)
  |
Ethernet interrupt fires
  |
EthIf thread wakes and passes the frame to lwIP
  |
linkTask receives it from its UDP socket
```

Sending works the other way: the driver points the DMA at the frame in RAM, and
the DMA feeds it to the controller.

### Why it helps this project

- **The CPU is free for other work.** It doesn't have to copy each frame byte by
  byte, so it stays available for crypto and CAN polling.
- **A busy CPU doesn't lose frames straight away.** During a slow handshake
  calculation, incoming frames still land in the receive buffers. Frames are
  only dropped if all the buffers fill up.
- **It suits FreeRTOS.** Threads can sleep until the interrupt says a frame has
  arrived, so nothing wastes time checking for data.
- **There's less custom code.** ST's driver and lwIP port already work this way.

Speed isn't the main reason. A telemetry packet every 500 ms wouldn't stress the
CPU either way. The practical reason is that this is how the hardware and ST's
driver work, and the other benefits come with it.

### What it costs

- **Memory placement:** descriptors and buffers must go in the right RAM, using
  linker sections. See [Memory placement](#memory-placement).
- **Cache handling:** with the data cache on, the CPU and DMA can see different
  data. Starting with it off avoids this. See [Caches](#caches).
- **Harder debugging:** a wrong descriptor or buffer setting can stop traffic
  without any obvious error.
- **RAM use:** the buffers take up RAM permanently.

## Recommended setup

1. **Keep interrupt RX mode.** A dedicated Ethernet task sleeps until a frame
   arrives, so it uses no CPU in between.
2. **Keep static IPs and DHCP off.** The Pi and the STM32 connect directly.
3. **Use lwIP's `netconn` or socket API from a task.** This keeps network code
   out of interrupts.
4. **Decide where descriptors and buffers go.** See [Memory
   placement](#memory-placement).
5. **Keep the data cache off and the instruction cache on.** See
   [Caches](#caches).

## Memory placement

[system_memory.md](system_memory.md) plans to put descriptors and buffers in
SRAM2 at `0x2004C000`, but that doesn't work with the generated code as it
stands.

The generated code places the descriptors in sections named `.RxDescripSection`
and `.TxDescripSection`, but `STM32F746xx_FLASH.ld` has no entries for them and
has one 320 KB RAM region. The current build's linker map shows where everything
ends up:

| Item                   | Size         | Address now  | Memory |
| ---------------------- | ------------ | ------------ | ------ |
| TX descriptors         | 160 bytes    | `0x20000088` | DTCM   |
| RX descriptors         | 160 bytes    | `0x20000128` | DTCM   |
| RX buffers, 12         | 18,819 bytes | `0x20000668` | DTCM   |
| lwIP packet pool       | 9,731 bytes  | `0x2000E3BC` | Crosses from DTCM into SRAM1 |
| lwIP heap              | 1,600 bytes  | `0x20048000` | SRAM1  |
| Main stack (top)       | 2 KB minimum | `0x20050000` | SRAM2  |

Moving these to SRAM2 runs into two problems:

- **Size:** SRAM2 is 16 KB, and the 12 RX buffers alone need 18.8 KB. About 10
  buffers would fit alongside the descriptors, with nothing else there.
- **Main stack:** the stack used before the scheduler starts, and by interrupts
  afterward, starts at the top of SRAM2 and grows down. It would need to move.

The lwIP heap address is fixed by `LWIP_RAM_HEAP_POINTER`, and the linker
doesn't reserve it. Linked data currently ends at `0x200115D0`, so it's safe
while other RAM use stays below it. Check it if the RAM layout changes.

**Recommendation:** leave these where the linker puts them for the first
bring-up, and get `ping` working. RM0385 section 2.1.10 lists SRAM1, SRAM2 and
DTCM as targets of the Ethernet DMA, so all of today's locations are reachable.
With the data cache off, there's no coherency reason to separate them. SRAM2
placement only becomes necessary if the data cache is turned on later, because
that's what the MPU non-cacheable region would cover.

## Caches

**Decision: the data cache is off.** With it off, the CPU and the Ethernet DMA
always see the same data in RAM, so this whole type of bug can't happen, and no
MPU regions or cache maintenance are needed to get Ethernet working. The demo
traffic is light, and DTCM is fast without a cache, so the cost should be small.
It can be revisited if crypto is measurably too slow. The details are below.

### What a cache is

A cache is a small, fast memory inside the Cortex-M7 that keeps copies of
recently used data, because reading main memory is slower. The F746 has two:

- **Instruction cache:** holds copies of code. Code doesn't change while
  running, so it can't go out of date in normal use.
- **Data cache:** holds copies of data from RAM. With it on, a CPU write can
  stay in the cache for a while before reaching RAM, and a CPU read can return
  the cached copy without looking at RAM at all.

This works without any special handling as long as the CPU is the only thing
using that RAM.

### Why the Ethernet DMA makes this harder

The DMA reads and writes RAM directly and can't see the cache, so the CPU and
the DMA can end up with different values for the same address. This can go wrong
in two ways:

```text
Sending: the DMA sends old data
  CPU writes a new frame      -> new data is still only in the cache
  DMA reads the buffer in RAM -> finds old data and sends it

Receiving: the CPU reads old data
  DMA writes a new frame to RAM -> RAM has the new data
  CPU reads the buffer          -> gets the old copy from the cache
```

The same problem can affect descriptors, the small records the CPU and DMA use
to pass buffers back and forth. It can look like corrupted frames, repeated old
frames or traffic stopping. These bugs are hard to find because they depend on
what's in the cache at the time, and they can seem to disappear when you change
the code or attach a debugger.

For this project, a corrupted frame would normally fail the AEAD tag check, so
it would look like a crypto or network error rather than a cache problem.

### Where the cache matters in the Ethernet stack

Only the bottom of the stack shares memory with the DMA. Everything above it is
ordinary CPU code.

| Layer                    | Job                                       | Affected by the cache? |
| ------------------------ | ----------------------------------------- | ---------------------- |
| `linkTask`               | Encrypts telemetry, decrypts commands     | No                     |
| lwIP                     | Handles IP and UDP                        | No                     |
| `ethernetif.c`           | Connects lwIP to ST's driver              | Yes, if handling buffers directly |
| ST's ETH driver          | Manages descriptors and buffers           | Yes                    |
| Ethernet MAC and DMA     | Moves frames between hardware and RAM     | Source of the problem  |
| LAN8742 PHY              | Converts to and from signals on the cable | No                     |

### The three ways to handle it

| Option                          | How it works                                                     | Effort and risk                                                       |
| ------------------------------- | ---------------------------------------------------------------- | --------------------------------------------------------------------- |
| Data cache off (our start)      | The CPU always uses RAM directly, so both sides see the same data | No extra setup, but other CPU code loses the cache's speed           |
| MPU non-cacheable region        | The cache stays on, but the MPU excludes the DMA's memory from it | One MPU region, which must cover all descriptors and buffers         |
| Manual cache maintenance        | Code cleans the cache before sending and invalidates it before reading | Easy to get wrong: one missed call causes the bugs above; needs buffers aligned to 32-byte cache lines |

### What we're doing

1. **Keep the data cache off and the instruction cache on.** The instruction
   cache has no coherency problem with the Ethernet DMA, and the demo traffic is
   light.
2. **Get Ethernet working and measure crypto speed.** Only change this if crypto
   is measurably too slow.
3. **If the data cache is needed, use an MPU non-cacheable region** for the
   Ethernet part of SRAM2, rather than manual maintenance. Check that the region
   covers every descriptor and buffer, and retest all the link demos.

Turning the data cache on may not help as much as expected. DTCM, where
[system_memory.md](system_memory.md) plans to keep stacks and session keys, is
never cached and is already fast.

## To check on hardware

- The FreeRTOS heap has room for the lwIP tasks, mailboxes and application
  tasks.
- ~~A wired host can ping `10.1.1.123`.~~ Done Nov 26 with the current build:
  10 of 10 replies, average 0.54 ms. An earlier test from a host on Wi-Fi took
  2 to 5 ms, which was the Wi-Fi link, not the board.
