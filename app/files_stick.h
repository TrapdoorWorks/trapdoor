/* SPDX-License-Identifier: GPL-2.0-only
 * Where extract.c's files go on the stick: TheA1200Export/<folder>/<name>. A file that is there is left alone. Plain C,
 * the stick behind a function, so that test/extract.sh can run it on a PC against a FAT image. */
#ifndef FILES_STICK_H
#define FILES_STICK_H
#include "extract.h"
#include "write_h6.h"

/* make the folders and fill in io's begin, write and end: 0, or -1 */
int files_stick_open(struct extract_io *io, write_raw_t raw);
/* why the last of these failed, or "" */
const char *files_stick_why(void);
#endif
