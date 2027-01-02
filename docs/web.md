# One web page and API for trapdoor and its apps

Written 2027-01-02. **Steps 1 to 3 are built and work on the A1200**: the apps on trapdoor's page, the
common calls, and all three pages changing by themselves. Step 4, the password, is still a design.
It covers trapdoor, BareMetal1200 and baremetal64.

## Aim

The A1200 is one machine in the browser, whichever program is running: the same address, password and basic calls, and a
page that changes by itself. From trapdoor an app can be started by name, and from an app the way back to trapdoor is one button.

## Decided by the user

- **The running program has the whole machine.** Nothing of trapdoor stays behind to serve the page, and USB, the stick and
  the network are not shared between programs. Each serves its own page, so there is a gap while one makes way for another.
- **The apps' speed comes before the page.** See [Speed](#speed).
- **The password is set only in trapdoor** and used by all.
- **The browser's tab keeps the password**; no cookie.

What the programs share is source code. The rest of this note is a proposal.

## As it was before step 2

| | trapdoor | BareMetal1200 | baremetal64 |
|---|---|---|---|
| Page | picture, keys, restart, log | configurations, disks, settings and more | its own, since 2027-01-02 |
| `GET /v1/info` names itself in | `program` | `product` | `program` |
| `GET /v1/screen` | PNG | BMP | PNG |
| Keys | `PUT /v1/keys/...` | none | `PUT /v1/keys/...`, `PUT /v1/type` |
| Log | `GET /v1/log`, text | `GET /v1/debug/log`, JSON, only with `developer=on` | `GET /v1/log`, text |
| Restart | `PUT /v1/restart` | `PUT /v1/machine:reboot`, `PUT /v1/machine:linux` | `PUT /v1/restart` |
| Starting an app | by pressing keys | | |

## Common calls

Every program answers these alike. Every call needs `X-Password`; only the page itself does not. An answer that is not
a picture or a log is JSON with an `errors` list, empty when all went well.

| Call | Answer |
|---|---|
| `GET /v1/info` | JSON, below |
| `GET /v1/screen` | the picture as an image; `Content-Type` says PNG or BMP |
| `GET /v1/log?from=N` | the log as text; `X-Log-End` is the N for what comes after |
| `PUT /v1/keys/down,enter` | presses keys one after another. Only where `can` has `keys` |
| `PUT /v1/restart` | restarts the machine, which comes back in trapdoor's menu. 409 while a file is being written |

**Restart and "exit to trapdoor" are one call.** A restart always ends in trapdoor's menu, from all three programs, so two
calls would do the same thing. In an app the page's button says "Exit to trapdoor", in trapdoor "Restart".

`info` has at least:

    {"program": "BareMetal64", "version": "0.1.0", "build": "b07786e6b891", "address": "192.168.1.50",
     "uptime_ms": 81234, "log_end": 5120, "can": ["screen", "log", "keys", "restart"], "errors": []}

- `program` is `trapdoor`, `BareMetal1200` or `BareMetal64`.
- `can` lists what this program answers. The page shows only what is there.
- Each program adds its own members, as now.

### What changes in each

| Program | Changes |
|---|---|
| trapdoor | `version` and `can` in `info`; the app calls below |
| baremetal64 | `can` in `info`: `["screen", "log", "keys", "restart"]` |
| BareMetal1200 | `program`, `build`, `address`, `uptime_ms`, `log_end` and `can` in `info`; `/v1/log` and `/v1/restart` |

- **Old calls stay**: `product` in `info`, `/v1/machine:reboot`, `/v1/machine:linux`, `/v1/debug/log`. The MCP server and
  the deploy script use them.
- BareMetal1200's log needs `developer=on`, and so does its `/v1/log`: without it `can` has no `log`. It could answer without,
  as in the other two, since the password is asked for either way. Not decided.
- `version` is the release's number, with `+` and the commit for a build in between, or `+local`. `APP_VERSION` gives it to
  `build.sh`. BareMetal1200 said 0.1.0 until then, on its screen too.
- BareMetal1200 has no keys at first. Pressing Amiga keys from the network is a feature of its own.

## Starting an app from trapdoor

| Call | Answer |
|---|---|
| `GET /v1/apps` | `{"apps": [{"folder": "baremetal64", "name": "Bare Metal C64", "wired": true}], "apps_read": 1, "errors": []}`, in the menu's order |
| `PUT /v1/apps/FOLDER:start` | answers, closes the connection, then starts it as the menu does |

- The folder names the app, percent-encoded: it is unique on a stick, and `name` need not be.
- 404 with no such app. 409 while a backup, restore, install, file job or upload is under way, as for a restart.
- It goes through the same path as a choice in the menu (`menu_launch()`, `launch()` in `app/main.c`), so that there is one
  way to start an app. `launch()` drops a start without a word while something is running, and does not look at an install:
  the call checks all of it first, to be able to answer 409.
- It works in standby as well, without the power button: whoever has the password can already send `power`.
- **THE A1200 (stock) is not in the list.** It has no page, so there is no way back over the network.
- Starting an app writes nothing to the NAND. The rule in [network.md](network.md) stays as it is.

**Wi-Fi.** baremetal64 works only with a cable. Started over Wi-Fi, it cannot be reached. `app.txt` gets an optional line,
`network=wired`; `/v1/apps` passes it on and the page says so before it starts such an app.

## The page

**Decided by the user, 2027-01-02: no shared look, only a smooth change from one program to the next.** Each page stays its
program's own, with its own look, and is one file inside the program, never read from the stick while an app is using it.
There is no shared file either: what a page needs for the change is a few lines, and trapdoor and BareMetal1200 have them.

Every page has to:

- notice that another program answers, and load that one's page
- keep the password in the tab over the change, also after "Exit to trapdoor"
- say what it waits for while nothing answers, and go on by itself

All three do, baremetal64 since its commit d5d04b4 (2027-01-02). It asks for `info` every 3 seconds and shows a small live
picture, with a switch. Measured on the A1200 at the BASIC prompt at 1 MHz: load 63% with and without the picture, the worst
64% instead of 63%, nothing late and no gap in the sound. From baremetal64 to trapdoor took 35 seconds, back again 25.

**Changing programs.** After a restart or a start the page asks for `info` twice a second until something answers. If
`program` or `build` is not what it was, it loads itself again and so gets the new program's page. The password is in the
tab's `sessionStorage`, which belongs to the address, so it is not asked for again as long as the address in the browser
stays the same.

trapdoor's page looks every second, BareMetal1200's every 5 seconds and not while its tab is hidden.
While nothing answers, both ask twice a second and give up on a question after 2 seconds, as there is no app to disturb then.
Before trapdoor starts something it says so in `info` (`starting`), and the page shows it. THE A1200 has no page: the page says so,
and that it will reload when trapdoor is available again. Another program without a page is named instead, and the page waits for the next one.

## The password

All three already check the same salted hash, in `trapdoor/config/network.txt`. Only BareMetal1200 can set it as well.

- **trapdoor**: no change. Settings, Network.
- **baremetal64**: no change. It only reads the file.
- **BareMetal1200**: take out "Set password" on the Machine tab, the Password field on the web page and
  `PUT /v1/settings/password`. The Machine tab says "Password: set in trapdoor", or "not set: set it in trapdoor".
- The first line written to `network.txt` says "Set the password in either": that changes too.

An app reads the file when it starts, so a new password counts from the next start. It can then no longer be changed over
the network. `password=` typed into the file on a PC still works, and so does `key-hash=`.

The API and FTP switches stay in BareMetal1200. They are lines in the same file, so they count for all three, and the
screen is to say so.

### Staying signed in

The tab keeps the password (see [The page](#the-page)), so changing programs does not ask for it again. A new tab, or the
browser started again, does. The address has to stay the same: `a1200.local` and `192.168.1.50` are two places to a browser.

## Speed

- With no browser connected there is nothing new to do each turn beyond the listener that is there today.
- The page asks for the picture by itself in trapdoor and baremetal64, where it was measured. In BareMetal1200 there is a button.
- The page asks an app for `info` every 3 to 5 seconds, and for the log only while the log is open. It asks nothing while its tab is
  hidden.
- One call at a time, and long answers leave in pieces between the program's other work, as now.
- Measure on the A1200 with no browser, with the page open, and while a screenshot is taken:
  - baremetal64: `load`, `worst` and `late` in `info`
  - BareMetal1200: the timing report (`GET /v1/debug/status`)
- **If the open page makes those worse, it is not released.** A screenshot may cost something, as it is asked for by hand;
  how much is to be measured.

## Licence

baremetal64 contains GPL-3.0-or-later code, so what goes into it has to be GPL-2.0-or-later. `http.c` and the network files
are that already in trapdoor and baremetal64. So are, since 2027-01-02, the page and API files of trapdoor (`app/api.c`,
`app/page.html`) and BareMetal1200 (`h6/api/`, `h6/api_h6.c`). BareMetal1200 as a whole
stays GPL-2.0: its chip core and Wi-Fi driver are other people's and GPL-2.0-only.

## Order of work

1. **trapdoor: `/v1/apps` and starting one**, with the list on its page. Useful by itself, and `tools/a1200.py` gets `apps`
   and `start`.
2. **The common calls** in all three, tested in QEMU.
3. **baremetal64's page follows** the running program, as the other two do. Measure on the A1200.
4. **The password** only in trapdoor.

Each step can be released by itself. The page has to get along with an older program after a change: one that has no
`can` is treated as having only `info`.

## Left out

- File upload and a file manager: FTP does that. They could become a panel later.
- HTTPS. The password crosses the network unencrypted, as now: for use at home only.
- A live picture (VNC).
- A cookie, to stay signed in across tabs. It needs a secret shared in `network.txt`, which older programs drop when they save
  (`h6_access_write()` writes only the lines it knows).

## Open

- Is BareMetal1200's log to be readable without `developer=on`?
- Are Amiga keys from the network wanted?
