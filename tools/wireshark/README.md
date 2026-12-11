# Wireshark Profile and Dissector

Two things for looking at the link between the STM32 and the ground station,
on UDP port 5005, in Wireshark:

| File | What it's for |
| ---- | ------------- |
| [`kepler-demo/`](kepler-demo/) | A configuration profile, with a filter button for each kind of packet |
| [`kepler_link.lua`](kepler_link.lua) | A dissector, which names each packet and decodes its fields |

Wireshark can't decrypt the secured packets, with or without these, by
design: the session keys are never stored. They show what an eavesdropper
sees; see [What an eavesdropper
sees](../../documentation/link_security.md#what-an-eavesdropper-sees).

## Install the profile

Copy the profile into Wireshark's profiles folder, from the repo root:

```sh
mkdir -p ~/.config/wireshark/profiles
cp -r tools/wireshark/kepler-demo ~/.config/wireshark/profiles/
```

Then choose `kepler-demo` from the Profile menu at the bottom right of the
Wireshark window. The buttons appear at the right end of the filter bar.

The installed copy is Wireshark's own: if you add or change a button there,
copy `~/.config/wireshark/profiles/kepler-demo/dfilter_buttons` back here to
keep it.

## Buttons

Each filter reads the packet type from the first two bytes of the UDP
payload, as defined in [link_protocol.md](../../documentation/link_protocol.md).

| Button | Shows | First two bytes |
| ------ | ----- | --------------- |
| Link | Every packet on the link, both ways | |
| Handshake | Hello, Hello reply and Finish, in the clear | `10 30`, `08 31`, `10 32` |
| Secured | Everything after the handshake | |
| Status | Status, STM32 to ground station | `08 10` |
| Set outputs | Set outputs, ground station to STM32 | `10 20` |
| Ack | Command acknowledgement, STM32 to ground station | `08 21` |
| Keep-alive | Keep-alive, ground station to STM32 | `10 22` |
| Plain | Packets too short to be secured, under 31 bytes | |

Plain uses `udp.length`, which counts the 8-byte UDP header too, so `< 39`
means a packet under 31 bytes, the smallest a secured packet can be. The
[bad tag test](../../ground_station/README.md#watching-the-link) sends one.

The filters use `udp.payload`, not `udp[8:2]`: in Wireshark, `udp[...]`
covers only the 8-byte UDP header, so a slice past it never matches. They
work without the dissector.

## The dissector

Without it, Wireshark shows each packet as UDP with a block of "Data". With
it, the Protocol column says `KEPLER`, the Info column names the packet, and
a "Kepler demo link" tree decodes it:

| Packet | Info column | Decoded |
| ------ | ----------- | ------- |
| Every packet | | The primary header: type, APID, sequence count, Data length |
| Hello | `Hello, seq 2` | Suite and the ground station's ephemeral key |
| Hello reply | `Hello reply, seq 0` | Uptime, signature algorithm, the STM32's ephemeral key, signature and Finished MAC |
| Finish | `Finish, seq 1` | The ground station's signature and Finished MAC |
| Secured | `Status, seq 811, secured #811` | The 64-bit sequence number, the ciphertext and the tag |
| Plain | `Keep-alive, seq 4, PLAIN` | Every field, with a warning that it isn't secured |

A packet is secured if it isn't a handshake packet and is at least 31 bytes.
The dissector also warns when a datagram's length doesn't match its Data
length, or a packet has the wrong size for its type.

### Install it

Wireshark loads Lua plugins from a folder in your home directory. Link the
file there, from the repo root, so it follows the repo:

```sh
mkdir -p ~/.local/lib/wireshark/plugins
ln -s "$PWD/tools/wireshark/kepler_link.lua" ~/.local/lib/wireshark/plugins/
```

Then restart Wireshark, or use Analyze → Reload Lua Plugins
(Ctrl+Shift+L). To check it loaded, look for `kepler_link.lua` under Help →
About Wireshark → Plugins. If the folder differs on your system, Help →
About Wireshark → Folders shows it as "Personal Lua Plugins".

### Use it

Click a packet, then expand "Kepler demo link" in the middle pane. Clicking
a field highlights its bytes in the hex pane.

The dissector adds its own fields, which work as display filters too:

| Filter | Shows |
| ------ | ----- |
| `kepler` | Every link packet |
| `kepler.apid == 0x010` | Status |
| `kepler.secured == 0` | Plain packets, which a receiver refuses in a session |
| `kepler.sec_seq > 1000` | Secured packets past sequence number 1000 |
| `kepler.sig_alg == 1` | Hello replies signed with Ed25519 |

To add a field as a column, right-click it in the tree and choose Apply as
Column; `kepler.sec_seq` makes a useful one.

To turn the dissector off for a while, untick KEPLER in Analyze → Enabled
Protocols. To remove it, delete the link from the plugins folder.

## Capturing

To record only the link, set the capture filter `udp port 5005` in Capture →
Options before starting. To catch a handshake, start capturing first, then
restart the daemon.

Or capture with `tcpdump` and open the file afterwards:

```sh
sudo tcpdump -i eth0 -w link.pcap udp port 5005
wireshark -r link.pcap
```

The interface is the one `ip route get <STM32 address>` names.
