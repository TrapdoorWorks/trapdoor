# trapdoor: network

Written 2026-12-30. Wired only so far. Tried in QEMU and on a PC; **not yet on the machine**.

## What it does

With a USB Ethernet adapter (CDC-ECM, such as a Realtek RTL8153) trapdoor gets an address by DHCP and answers as
`a1200.local`. With file access on, the stick's `trapdoor/` folder can be reached by FTP: apps, boot files and backups,
without taking the stick out.

**Settings, Network** shows the cable's state or address, sets the password (8 to 64 characters) and switches file access
on or off. It is off until a password is set.

- FTP: port 21, passive mode, one client at a time (in FileZilla set the limit to 1), any user name. Windows' own
  `ftp.exe` does not work: it needs active mode.
- While a file arrives the screen says so, and Esc stops it. The file that was there stays until the new one is whole.
- An app that is uploaded shows up in the box of disks about two seconds later.
- It works in standby too.

## The file

    trapdoor/config/network.txt

| Key | Meaning |
|---|---|
| `ftp` | `on` or `off` |
| `password-hash` | the password, salted and hashed |
| `password` | typed here on a PC, it is replaced by its hash the next time trapdoor reads the stick |

It is on the stick, so another stick brings its own settings. **The password crosses the network unencrypted**, as FTP
does: use it at home only, never forward the port, and do not reuse a password.

## Rules

- Nothing on the network can write the NAND. Install and Restore are started at the machine, with the three-second hold.
  An upload can replace the files Install reads; its own checks still apply.
- FTP stands still while a backup, restore, export or install is at work.
- An upload is written only to the stick it began on (`usb_h6_disk_number`).
- Keys and the mouse are handled inside the USB driver, where the stick cannot be used: what they ask of the network is
  done by `network_step()`.

## Where it is

`app/network.c` (settings, status), `app/ftp_files.c` (the stick for the FTP server), `common/net/` (lwIP and the rest,
shared with BareMetal1200). The code works in either byte order: bare metal is big-endian, trapdoor little-endian.

## Tests

`test/ftp.sh` (four kinds of stick, power cuts, full sticks, a changed stick) and `test/network.sh` (three QEMU machines
driven from outside).

## Not done

- **Wi-Fi.** The driver is in BareMetal1200; it needs a list of networks and a passphrase page.
- A fixed address.
- Files are dated 1980: trapdoor does not know the time.
- On BareMetal1200 an adapter pulled out and put back sometimes got no address until a restart. It does in QEMU.
