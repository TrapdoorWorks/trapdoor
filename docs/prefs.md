# trapdoor: system preferences

Written 2026-12-29. Built the same day, set from **Settings** on the first screen; starting when power comes back is **not yet proven
on the machine**.

## The file

    trapdoor/config/prefs.txt

Plain `key=value` lines, as `app.txt` ([apps.md](apps.md)). It can be edited on a PC, and trapdoor can write it
(`h6_write_file`, up to 4 KB). A missing file or key means the built-in setting; a line that is not understood is kept
and ignored.

| Key | Meaning | Without it |
|---|---|---|
| `autostart` | the app that starts by itself, by its `name` (or `THE A1200`), e.g. `autostart=Bare Metal A1200` | nothing does |
| `delay` | seconds it waits first; any key or button stops the count; 0 starts at once | 5 |
| `remember` | `yes`: what was started last is highlighted first next time (trapdoor writes the file) | `no` |
| `poweron` | `yes`: when power comes back, go on without waiting for the power button | `no` |
| `standbylight` | `yes`: the yellow floppy light is lit in standby, while trapdoor waits for the power button. It flashes while starting either way, and with no stick in it is always lit (`boot/stockboot`) | `no` |

The network has a file of its own beside it: [network.md](network.md).

At the start trapdoor looks through the NAND for THE A1200, about 5 seconds. The apps do not wait for that: they are
listed, and one can start, by itself too, as soon as the stick has been read. THE A1200 comes in above them when it is
found, and the highlight stays on its app, unless THE A1200 was started last and `remember` is on. Backup, Restore and
Install wait until the NAND has been looked through. `test/early.sh` tries this.

## Starting when power comes back

Asked for by the user. With `poweron=yes`, applying power acts as a press of the power button: the screen comes up and
`autostart` applies as usual (without it the menu waits).

Power coming back is told from a restart by a mark in an RTC general register (0x0700011c), which lasts over a restart.
Apps write their own notes there when they shut down or restart, and trapdoor takes those for "has stayed on" too. After
an exit or a restart from an app the menu is up at once, and nothing starts by itself.
To check on the machine:

- **After a shutdown from THE A1200** the log must say `power: has stayed on`, or the machine would start again at once.
- **After unplugging** it must say `power: has just come back`.
- The stick has to be awake: nothing happens until its file has been read.

## Where it lives

**On the USB stick** (decided by the user). It needs no NAND write, so it cannot damage the system, and the stick code
to read and write it is there. With no stick the machine has no preferences, and another stick brings its own.
So the menu shows no Settings then, and Tools only Remove trapdoor.

## Open

- With `delay=0` there is no time to reach the menu: a key held at power-on would have to stop it.
- An app on a stick that is not in, or a name that matches nothing: the menu waits.
- With more than one stick, which file counts? Proposed: the first stick found that has one.
- Which other settings are wanted?
