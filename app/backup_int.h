/* SPDX-License-Identifier: GPL-2.0-only
 * What restore.c takes from backup.c: the backup on the stick, and the chip read the way a backup reads it. */
#ifndef BACKUP_INT_H
#define BACKUP_INT_H
#include <stdint.h>

/* backup i of backup_list(): opens it and gives the checksum from its .sha256 (65 bytes). NULL, or why not. */
const char *backup_open(int i, char *wanted_sum);
int backup_file_block(uint32_t block, uint8_t *out);            /* one raw block of the open file: 1, or 0 */
int backup_chip_page(uint32_t block, unsigned p, uint8_t *out); /* one page of the chip, repaired: 0, or -1 */
int backup_chip_marked(uint32_t block);                         /* it carries a bad mark */
void backup_hex(char *to, const uint8_t *p, int n);
void backup_show(const char *text, int log);                    /* the status the menu shows */
#endif
