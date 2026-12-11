# Wireshark Profile

A Wireshark configuration profile, `kepler-demo`, with filter buttons for the
link between the STM32 and the ground station on UDP port 5005. Wireshark
can't decrypt the secured packets, by design: the session keys are never
stored. The buttons pick out each kind of packet, so you can see what an
eavesdropper sees; see [What an eavesdropper
sees](../../documentation/link_security.md#what-an-eavesdropper-sees).

## Install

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
covers only the 8-byte UDP header, so a slice past it never matches.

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
