/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef NAND_H
#define NAND_H
#include <stdint.h>

#define NAND_PAGE   2176
#define NAND_PPB    64

/* Set up the controller and check that the chip is the one known. NULL, or why not. */
const char *nand_open(uint8_t id[8]);
/* one raw page, row = block * 64 + page: 0, or -1 */
int nand_read(uint32_t row, uint8_t *out);
#if defined(NAND_WRITE) || defined(NAND_SCRATCH)
/* the only two things that change the chip: 0, or -1 if the chip says it failed */
int nand_erase(uint32_t block);
int nand_program(uint32_t row, const uint8_t *raw);
#endif
/* how many blocks there are */
uint32_t nand_blocks(void);

/* The console's "nand" command: what is "id", "page" or "sum"; reads only. */
void nand_command(const char *what, int has_first, uint64_t first, int has_count, uint64_t count);
#endif
