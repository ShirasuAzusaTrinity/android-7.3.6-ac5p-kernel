/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __ASM_AC5P_EARLYLOG_H
#define __ASM_AC5P_EARLYLOG_H

#include <linux/compiler.h>

void ac5p_earlylog_write(const char *text);
void ac5p_earlylog_printf(const char *fmt, ...) __printf(1, 2);

#endif /* __ASM_AC5P_EARLYLOG_H */
