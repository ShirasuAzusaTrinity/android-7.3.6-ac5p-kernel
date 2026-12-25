// SPDX-License-Identifier: GPL-2.0-only
/*
 * AC5P early boot log persistence.
 *
 * The first 2 MiB of the reserved camera (dcam) region is left reserved by
 * the stock kernel and is not part of memblock memory on the mainline kernel.
 * Both kernels therefore leave it alone across reboots.  Early boot code and
 * the kernel fault path append text to it through early_memremap() or the
 * permanent memremap() mapping.  The next boot prints the previous log and
 * then starts a fresh one.
 */
#include <linux/init.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/kmsg_dump.h>
#include <linux/memblock.h>
#include <linux/minmax.h>
#include <linux/printk.h>
#include <linux/stdarg.h>
#include <linux/string.h>
#include <linux/types.h>

#include <asm/ac5p_earlylog.h>

#define AC5P_EARLYLOG_PHYS	0x8c0000000ULL
#define AC5P_EARLYLOG_SIZE	0x200000UL
#define AC5P_EARLYLOG_EARLY_SIZE	0x40000UL
#define AC5P_EARLYLOG_MAGIC	0x41433550U
#define AC5P_EARLYLOG_VERSION	1U

struct ac5p_earlylog_hdr {
	u32 magic;
	u32 version;
	u32 head;
	u32 reserved;
	u64 seq;
};

static struct ac5p_earlylog_hdr *ac5p_earlylog;
static char *ac5p_earlylog_data;
static size_t ac5p_earlylog_size;
static bool ac5p_earlylog_use_permanent;

static void ac5p_earlylog_reset(struct ac5p_earlylog_hdr *hdr, char *data)
{
	hdr->magic = AC5P_EARLYLOG_MAGIC;
	hdr->version = AC5P_EARLYLOG_VERSION;
	hdr->head = 0;
	hdr->reserved = 0;
	hdr->seq++;
	data[0] = '\0';
}

static void __ref ac5p_earlylog_write_early(const char *text)
{
	struct ac5p_earlylog_hdr *hdr;
	char *data;
	size_t size;
	u32 head;
	size_t len;
	size_t space;

	hdr = early_memremap(AC5P_EARLYLOG_PHYS, AC5P_EARLYLOG_EARLY_SIZE);
	if (!hdr)
		return;

	data = (char *)hdr + sizeof(*hdr);
	size = AC5P_EARLYLOG_EARLY_SIZE - sizeof(*hdr);

	if (hdr->magic != AC5P_EARLYLOG_MAGIC ||
	    hdr->version != AC5P_EARLYLOG_VERSION)
		ac5p_earlylog_reset(hdr, data);

	head = hdr->head;
	if (head >= size)
		head = 0;

	len = strlen(text);
	space = size - head;
	if (space > 1) {
		size_t copy = min_t(size_t, len, space - 1);

		memcpy(data + head, text, copy);
		head += copy;
		data[head] = '\0';
		hdr->head = head;
	}

	early_iounmap(hdr, AC5P_EARLYLOG_EARLY_SIZE);
}

void __ref ac5p_earlylog_write(const char *text)
{
	struct ac5p_earlylog_hdr *hdr;
	char *data;
	size_t size;
	u32 head;
	size_t len;
	size_t space;

	if (!text || !*text)
		return;

	if (!ac5p_earlylog_use_permanent) {
		ac5p_earlylog_write_early(text);
		return;
	}

	hdr = ac5p_earlylog;
	data = ac5p_earlylog_data;
	size = ac5p_earlylog_size;
	if (!hdr || !data || !size)
		return;

	if (hdr->magic != AC5P_EARLYLOG_MAGIC ||
	    hdr->version != AC5P_EARLYLOG_VERSION)
		ac5p_earlylog_reset(hdr, data);

	head = hdr->head;
	if (head >= size)
		head = 0;

	len = strlen(text);
	space = size - head;
	if (space > 1) {
		size_t copy = min_t(size_t, len, space - 1);

		memcpy(data + head, text, copy);
		head += copy;
		data[head] = '\0';
		hdr->head = head;
	}
}

void __ref ac5p_earlylog_printf(const char *fmt, ...)
{
	char buf[512];
	va_list args;

	va_start(args, fmt);
	vsnprintf(buf, sizeof(buf), fmt, args);
	va_end(args);
	ac5p_earlylog_write(buf);
}

static void ac5p_earlylog_kmsg_dump(struct kmsg_dumper *dumper,
				    struct kmsg_dump_detail *detail)
{
	struct kmsg_dump_iter iter;
	char line[256];
	size_t len;

	(void)dumper;
	(void)detail;

	ac5p_earlylog_write("\n=== panic kmsg dump ===\n");
	kmsg_dump_rewind(&iter);
	while (kmsg_dump_get_line(&iter, false, line, sizeof(line), &len))
		ac5p_earlylog_write(line);
}

static struct kmsg_dumper ac5p_earlylog_kmsg_dumper = {
	.dump = ac5p_earlylog_kmsg_dump,
	.max_reason = KMSG_DUMP_PANIC,
};

static int __init ac5p_earlylog_init(void)
{
	struct ac5p_earlylog_hdr *hdr;

	if (!memblock_is_region_memory(AC5P_EARLYLOG_PHYS, AC5P_EARLYLOG_SIZE)) {
		pr_info("AC5P earlylog: %#llx not backed by RAM, disabled\n",
			(unsigned long long)AC5P_EARLYLOG_PHYS);
		return 0;
	}

	hdr = memremap(AC5P_EARLYLOG_PHYS, AC5P_EARLYLOG_SIZE, MEMREMAP_WB);
	if (!hdr) {
		pr_warn("AC5P earlylog: memremap failed\n");
		return 0;
	}

	ac5p_earlylog = hdr;
	ac5p_earlylog_data = (char *)hdr + sizeof(*hdr);
	ac5p_earlylog_size = AC5P_EARLYLOG_SIZE - sizeof(*hdr);
	ac5p_earlylog_use_permanent = true;

	if (hdr->magic == AC5P_EARLYLOG_MAGIC &&
	    hdr->version == AC5P_EARLYLOG_VERSION) {
		pr_info("AC5P_EARLYLOG: previous boot log (seq %llu)\n",
			(unsigned long long)hdr->seq);
		pr_info("AC5P_EARLYLOG: %s\n", ac5p_earlylog_data);
	}

	ac5p_earlylog_reset(hdr, ac5p_earlylog_data);

	pr_info("AC5P earlylog: region %#llx-%#llx mapped\n",
		(unsigned long long)AC5P_EARLYLOG_PHYS,
		(unsigned long long)(AC5P_EARLYLOG_PHYS + AC5P_EARLYLOG_SIZE));

	if (kmsg_dump_register(&ac5p_earlylog_kmsg_dumper))
		pr_warn("AC5P earlylog: kmsg dumper registration failed\n");

	ac5p_earlylog_printf("AC5P earlylog ready at %#llx\n",
			     (unsigned long long)AC5P_EARLYLOG_PHYS);
	return 0;
}
arch_initcall(ac5p_earlylog_init);
