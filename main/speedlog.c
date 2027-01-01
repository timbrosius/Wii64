/* speedlog.c - see speedlog.h
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public Licence as published by the Free Software
 * Foundation; either version 2 of the Licence, or any later version. */

#include <stdio.h>
#include <string.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include "winlnxdefs.h"
#include "rom.h"
#include "timers.h"
#include "wii64config.h"
#include "speedlog.h"

#ifndef BUILD_LABEL
#define BUILD_LABEL "unlabelled"
#endif
#ifdef RICE_GFX
#define GFX_NAME "Rice"
#else
#define GFX_NAME "glN64"
#endif

#define SPAN_US 5000000		/* one line every 5 seconds */
#define MAX_LINES 1440		/* two hours; after that only the totals go on */
#define MAX_HELD 5

typedef struct {
	unsigned int us, waited, vis, pictures, skipped, gaps, lost;
	unsigned int slowest;			/* longest single VI of work, us */
	unsigned int held[MAX_HELD];	/* pictures shown for 1, 2, 3, 4, 5+ TV refreshes */
	int sound_min, sound_max;
} reading;

typedef struct {
	unsigned short vis10, pic10, skipped, gaps, lost, slow10, sound_min, sound_max;
	unsigned char busy;
} line;

extern float VILimit;
extern timers Timers;
extern char scalePitch;

volatile unsigned int speedlog_gaps, speedlog_lost;
static volatile unsigned int pictures, skipped, held[MAX_HELD];
static volatile unsigned int last_retrace;
static volatile int have_picture, running;

static line lines[MAX_LINES];
static int num_lines;
static reading now, total;
static unsigned int slow_spans;
static u64 span_start, last_vi;

static void clear_now(void)
{
	u32 level = IRQ_Disable();
	memset(&now, 0, sizeof(now));
	now.sound_min = 9999;
	pictures = skipped = speedlog_gaps = speedlog_lost = 0;
	memset((void*)held, 0, sizeof(held));
	IRQ_Restore(level);
}

static unsigned short u16_of(unsigned int v) { return v > 65535 ? 65535 : v; }

static void close_span(u64 t)
{
	int i;
	u32 level = IRQ_Disable();
	now.pictures = pictures; now.skipped = skipped;
	now.gaps = speedlog_gaps; now.lost = speedlog_lost;
	for (i = 0; i < MAX_HELD; i++) now.held[i] = held[i];
	IRQ_Restore(level);
	now.us = ticks_to_microsecs(t - span_start);
	span_start = t;

	if (now.us && now.vis) {
		if (num_lines < MAX_LINES) {
			line *l = &lines[num_lines++];
			l->vis10 = u16_of(now.vis * 10000000.0 / now.us + 0.5);
			l->pic10 = u16_of(now.pictures * 10000000.0 / now.us + 0.5);
			l->skipped = u16_of(now.skipped);
			l->gaps = u16_of(now.gaps);
			l->lost = u16_of(now.lost);
			l->slow10 = u16_of(now.slowest / 100);
			l->sound_min = now.sound_min == 9999 ? 0 : u16_of(now.sound_min);
			l->sound_max = u16_of(now.sound_max);
			l->busy = now.waited >= now.us ? 0 : 100 - (int)(now.waited * 100.0 / now.us);
		}
		if (now.vis * 1000000.0 / now.us < VILimit * 0.98) slow_spans += now.us / 1000;
		total.us += now.us / 1000;		/* totals in ms, to last for hours */
		total.waited += now.waited / 1000;
		total.vis += now.vis; total.pictures += now.pictures; total.skipped += now.skipped;
		total.gaps += now.gaps; total.lost += now.lost;
		if (now.slowest > total.slowest) total.slowest = now.slowest;
		if (now.sound_max > total.sound_max) total.sound_max = now.sound_max;
		for (i = 0; i < MAX_HELD; i++) total.held[i] += now.held[i];
	}
	clear_now();
}

void speedlog_begin(void)
{
	num_lines = 0;
	slow_spans = 0;
	memset(&total, 0, sizeof(total));
	clear_now();
	have_picture = 0;
	span_start = last_vi = gettime();
	running = 1;
}

void speedlog_vi(unsigned int waited_us)
{
	u64 t;
	unsigned int took;
	if (!running) return;
	t = gettime();
	took = ticks_to_microsecs(t - last_vi);
	last_vi = t;
	took = took > waited_us ? took - waited_us : 0;
	if (took > now.slowest) now.slowest = took;
	now.waited += waited_us;
	now.vis++;
	if (ticks_to_microsecs(t - span_start) >= SPAN_US) close_span(t);
}

void speedlog_picture(void)
{
	unsigned int r, d;
	if (!running) return;
	r = VIDEO_GetRetraceCount();
	pictures++;
	if (have_picture) {
		d = r - last_retrace;
		if (d == 0) skipped++;	/* replaced before the TV could show it */
		else held[d > MAX_HELD ? MAX_HELD - 1 : d - 1]++;
	}
	last_retrace = r;
	have_picture = 1;
}

void speedlog_sound(int ms)
{
	if (!running) return;
	if (ms < now.sound_min) now.sound_min = ms;
	if (ms > now.sound_max) now.sound_max = ms;
}

void speedlog_end(void)
{
	FILE *f;
	int i;
	char name[21];
	double s;

	if (!running) return;
	running = 0;
	close_span(gettime());
	if (total.us < 3000) return;	/* a moment in a menu is not worth a page */

	f = fopen("sd:/wii64/speedlog.txt", "a");
	if (!f) f = fopen("usb:/wii64/speedlog.txt", "a");
	if (!f) return;

	memcpy(name, ROM_HEADER.Name, 20);
	name[20] = 0;
	s = total.us / 1000.0;
	fprintf(f, "==== %s | build %s, %s | CRC %08X %08X\r\n", name, BUILD_LABEL, GFX_NAME,
		(unsigned int)ROM_HEADER.CRC1, (unsigned int)ROM_HEADER.CRC2);
	fprintf(f, "settings: cpu %d, count per op %d, speed limit %d, screen %d, tv mode %d, pitch %d\r\n",
		(int)dynacore, (int)count_per_op, Timers.limitVIs, screenMode, videoMode, scalePitch);
	fprintf(f, "%.0f s played: speed %.2f of %.0f, pictures %.1f/s, processor busy %.0f%%, below 98%% speed for %.0f s\r\n",
		s, total.vis / s, VILimit, total.pictures / s, 100.0 - total.waited / 10.0 / s, slow_spans / 1000.0);
	fprintf(f, "per minute: pictures skipped %.1f, sound gaps %.1f, sound pieces lost %.1f. longest sound delay %d ms. slowest step %.1f ms\r\n",
		total.skipped * 60 / s, total.gaps * 60 / s, total.lost * 60 / s, total.sound_max, total.slowest / 1000.0);
	fprintf(f, "pictures shown for 1/2/3/4/5+ tv refreshes: %u %u %u %u %u\r\n",
		total.held[0], total.held[1], total.held[2], total.held[3], total.held[4]);
	fprintf(f, "  sec  speed  pics busy%% skip gaps lost  slowest  sound ms\r\n");
	for (i = 0; i < num_lines; i++) {
		line *l = &lines[i];
		fprintf(f, "%5d %6.1f %5.1f %4d %5u %4u %4u %6.1f %6u-%u\r\n", (i + 1) * (SPAN_US / 1000000),
			l->vis10 / 10.0, l->pic10 / 10.0, l->busy, l->skipped, l->gaps, l->lost,
			l->slow10 / 10.0, l->sound_min, l->sound_max);
	}
	fprintf(f, "\r\n");
	fclose(f);
}
