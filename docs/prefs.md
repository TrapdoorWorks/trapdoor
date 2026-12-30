# trapdoor: system preferences

Written 2026-12-29. A design, not built. Asked for by the user: **a system preferences file** on the USB stick. What it
holds is a proposal.

## The file

    trapdoor/prefs.txt

Plain `key=value` lines, as `app.txt` ([apps.md](apps.md)). It can be edited on a PC, and trapdoor can write it
(`h6_write_file`, up to 4 KB). A missing file or key means the built-in setting; a line that is not understood is kept
and ignored.

| Key | Meaning | Without it |
|---|---|---|
| `autostart` | the app that starts by itself, by its `name` (or `THE A1200`), e.g. `autostart=Bare Metal A1200` | nothing does |
| `delay` | seconds it waits first; any key or button stops the count; 0 starts at once | 5 |
| `remember` | `yes`: what was started last is highlighted first next time (trapdoor writes the file) | `no` |
| `poweron` | `yes`: when power comes back, go on without waiting for the power button | `no` |

## Starting when power comes back

Asked for by the user. With `poweron=yes`, applying power acts as a press of the power button: the screen comes up and
`autostart` applies as usual (without it the menu waits).

Two things to settle before building it:

- **Shutting down must still work.** After a shutdown or restart the machine may come through trapdoor again. If that
  looks like power coming back, it would start at once and could not be turned off. Telling the two apart is not
  proven: a mark kept in the RTC's registers, which last over a restart, is the first thing to try.
- **The stick has to be awake first**, as the setting is on it. It shows up a few seconds after power; with no stick by
  then, the machine waits for the button.

## Where it lives

**On the USB stick** (decided by the user). It needs no NAND write, so it cannot damage the system, and the stick code
to read and write it is there. With no stick the machine has no preferences, and another stick brings its own.

## Open

- With `delay=0` there is no time to reach the menu: a key held at power-on would have to stop it.
- An app on a stick that is not in, or a name that matches nothing: the menu waits.
- With more than one stick, which file counts? Proposed: the first stick found that has one.
- Which other settings are wanted?
