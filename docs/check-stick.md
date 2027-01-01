# Check stick

Tools, Check stick. For a FAT32 or exFAT stick that was pulled out, or lost power, while something was written to it. Such
a stick carries a mark, and trapdoor and BareMetal1200 do not write to it until the mark is gone ("the stick was not
ejected").

trapdoor looks for the mark when it starts and when a stick is put in, and offers the check: **Check it** or **Not now** (Esc).
It asks once for each stick, on the first screen; while another page is up it waits until that is left. A default app
still starts by itself when its time is up, unless a key is pressed.

It walks through every folder and compares what the files have with the stick's tables. That changes nothing, and Esc
stops it. Then it says what it found.

**Repair** is offered for these, and puts right all of them:

| It says | What it is | What Repair does |
|---|---|---|
| it was not ejected | the mark | takes it away, at the very end and only if a second look finds nothing |
| 19 MB is in no file | room that is taken, but by no file | gives it back |
| files have room past their end | a file's chain is longer than the file | cuts it off at the file's end |
| its tables do not agree | the copies of the table differ, the count of free room is wrong, or (exFAT) a file's room is marked free | makes them agree |

No file that is there loses anything. What is in no file is given up, though. If a file you need has vanished, do not
repair: use `chkdsk X: /f` on a PC, which makes files of such pieces (in `FOUND.000`).

**Check this stick on a PC** comes up for anything worse, with the first file or folder it concerns: two files in the same
place, a file whose rest is missing, a damaged folder, or a stick that has had read errors. Then nothing is changed, not
even the smaller things, as what seems to be in no file may be the rest of a damaged one.

It is not a full `chkdsk`: it does not read what is in the files, or compare names.

If the power goes during a repair, the stick keeps its mark and can be repaired again.

On the serial port: `check`, and `check repair`.

The work is in `common/stick/check_h6.c`. `test/check.sh` damages small images at random, repairs them, also with the power
cut on the way, and has `fsck` judge the result; `test/check_menu.sh` does it from the menu in QEMU.
