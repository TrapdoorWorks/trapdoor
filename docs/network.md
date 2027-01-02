# trapdoor: network

Written 2026-12-30. By cable and by Wi-Fi. Tried in QEMU and on a PC. On the machine (2026-12-30) Wi-Fi,
the cable, FTP and the API work. QEMU has no Wi-Fi
adapter: there it is a pretend one with a pretend router.

## What it does

With a USB Ethernet adapter (CDC-ECM, such as a Realtek RTL8153) or a Wi-Fi adapter (below) trapdoor gets an address by DHCP and answers as
`a1200.local`. With file access on, the whole stick can be reached by FTP: `Amiga/`, stock's files, and in `trapdoor/` the apps, boot files and backups,
without taking the stick out.

**Settings, Network** shows the state or address of the cable and of Wi-Fi, sets the FTP password (8 to 64 characters) and
switches file access on or off. It is off until a password is set.

- FTP: port 21, passive mode, two connections at a time (in FileZilla set the limit to 2), any user name. Windows' own
  `ftp.exe` does not work: it needs active mode.
- With two connections you can browse or download while a file arrives. Only one upload goes on at a time: the other waits
  its turn. Making, deleting or renaming waits too, and is refused after 15 seconds (450: try again). A file that one
  connection is downloading cannot be changed by the other.
- Everything on the stick can be changed, but the `trapdoor` folder itself cannot be deleted or renamed.
- While a file arrives the screen says so, and Esc stops it. The file that was there stays until the new one is whole.
- An app that is uploaded shows up in the box of disks about two seconds later.
- It works in standby too.

## Wi-Fi

Choose **Wi-Fi** on the Network page, then a network from the list, and type its password. The Network page then says how
the joining goes. The network is saved on the stick once it has worked, and joined by itself from then on.

| Adapter chip | USB IDs | Firmware file |
|---|---|---|
| RTL8188EUS | `7392:b811`, `0bda:8179` | `rtl8188eufw.bin` |
| RTL8188CUS | `0bda:8176` | `rtl8192cufw_TMSC.bin` |

- The firmware is Realtek's, from linux-firmware. It is read from `trapdoor/firmware/` on the stick, or else from the
  `firmware/` folder of an app that has it, as BareMetal1200's does. The download has both files.
- Only WPA2 (AES) with a password, on 2.4 GHz, channels 1 to 13. Networks that cannot be joined are faint in the list. A
  network that hides its name is not listed.
- One network is saved. "Forget the saved network" at the end of the list removes it.
- A cable with a link is used rather than Wi-Fi. When it is pulled out, the saved network is joined.
- A saved network that is not there is tried again every 30 seconds.
- The adapter is woken only when it is needed. That takes about a second, in which the menu stands still.

## The web page and API

For building and trying trapdoor from a PC. Off until it is switched on under Settings, Network. Every call needs the
FTP password, or the key, in an `X-Password` header. `tools/a1200.py` makes the calls.

`http://a1200.local/` is a page for a browser (`app/page.html`): the picture, the keys, the apps, a restart and the log. It asks for
the password, and keeps it until the browser's tab is closed. When an app has taken trapdoor's place it changes to the app's
page by itself.

| Call | Answer |
|---|---|
| `GET /v1/info` | JSON: `program`, `version`, `can` (the calls [every program answers alike](web.md)), the build (as `build.sh` leaves in `build-id.txt`), time since power-on, whether the menu is on, the stick. `starting` names what is about to take trapdoor's place: with a page open, a start waits up to 2 seconds so that it can be told |
| `GET /v1/log?from=N` | what the program has printed, the last 64 KB. `X-Log-End` is the N for what comes after |
| `GET /v1/screen` | the picture on the screen, as a PNG, without the mouse pointer |
| `PUT /v1/keys/down,down,enter` | presses keys one after another: `up down left right enter esc space tab backspace minus dot`, letters, digits, `shift-a`, and `power` for the power button |
| `GET /v1/apps` | JSON: `folder`, `name` and `wired` of each app on the stick, in the menu's order, and `apps_read`. That number is in `info` too: it changes when the stick has been read again |
| `PUT /v1/apps/FOLDER:start` | answers, then starts the app as the menu does, from standby too; 404 without such an app, 409 while a file, backup or the like is under way, or something is starting already |
| `PUT /v1/restart` | restarts the machine, back to the menu; 409 while a file, backup or the like is under way |

- THE A1200 is not in the list of apps: it has no way back over the network. Keys can start it.
- Keys cannot confirm Install, Remove or Restore: that needs a key held down at the machine.
- After a crash the network stops, so the crash report is only on the screen and the serial port.

`key-hash=sha256$1$salt$hash` in `network.txt` lets a long random key in as well as the password, for a program: `salt` is
16 bytes in hex, `hash` the SHA-256 of the salt's bytes and the key. Delete the line to take it back.

## The files

    trapdoor/config/network.txt

| Key | Meaning |
|---|---|
| `ftp` | `on` or `off` |
| `api` | `on` or `off`: the web API. Off without this line |
| `port` | the API's port, 80 without this line |
| `password-hash` | the password, salted and hashed |
| `password` | typed here on a PC, it is replaced by its hash the next time trapdoor reads the stick |

    trapdoor/config/wifi.bin

The Wi-Fi network's name and password, encrypted with a key made from this machine's chip number: another machine cannot
read it. That keeps it from someone who finds the stick, not from someone with the machine.

`address=manual` with `ip=`, `netmask=`, `gateway=` and `dns=` sets a static address (**Settings, Network, Address**), for the
cable and Wi-Fi alike; without it, or if it cannot work, the router is asked (DHCP). The lines are bare metal's.

The time comes from a time server (NTP), and files written to the stick are dated with it: `ntp=` names the server
(without it `pool.ntp.org`, `ntp=off` for none) and `utc=-05:00` the time zone. There is no summer time: change the zone.
**Settings, Time** has both. A name needs a DNS server, which a static address does not bring by itself.

BareMetal1200 uses this file and `wifi.bin` too, so all of this is set once for both. trapdoor keeps the lines only bare
metal uses (`use=`, `developer=`, `memory-write=`) and answers to the `hostname=` set there.

They are on the stick, so another stick brings its own settings. **The FTP password crosses the network unencrypted**, as FTP
does: use it at home only, never forward the port, and do not reuse a password.

## Rules

- Nothing on the network can write the NAND. Install and Restore are started at the machine, with the three-second hold.
  An upload can replace the files Install reads; its own checks still apply.
- FTP stands still while a backup, restore, export or install is at work.
- An upload is written only to the stick it began on (`usb_h6_disk_number`).
- Keys and the mouse are handled inside the USB driver, where the stick cannot be used: what they ask of the network is
  done by `network_step()`.

## Where it is

`app/network.c` (settings, status, which adapter), `app/wifi.c` (looking, joining, saving), `app/ftp_files.c` (the stick
for the FTP server), `common/net/` (lwIP and the rest) and `common/wifi/` (the Realtek driver and WPA2), both shared with
BareMetal1200. The code works in either byte order: bare metal is big-endian, trapdoor little-endian.

## Tests

- `test/ftp.sh`: four kinds of stick, power cuts, full sticks, a changed stick.
- `test/wifi.sh`: the driver against a model of the chip, WPA2 against the published examples.
- `test/network.sh`: eight QEMU machines driven from outside, five of them with the pretend Wi-Fi of `test/wifi_air.c`.
  It wants about eight processor cores free. `PARTS="menu wifi-join"` runs only those.

## Not done

- Open, WPA3-only and hidden networks, and 5 GHz.
- Passwords are typed as on a US keyboard.
- A fixed address.
- Files are dated 1980: trapdoor does not know the time.
- On BareMetal1200 an adapter pulled out and put back sometimes got no address until a restart. It does in QEMU.
