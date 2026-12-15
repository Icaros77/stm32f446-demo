//
// Created by ateco on 15/12/2026.
//

#ifndef BLINK_MIC_REPORT_H
#define BLINK_MIC_REPORT_H

#include <stddef.h>
#include <stdint.h>

#include "mic.h"
#include "mic_level.h"

// What the microphone says about itself over a stretch of time, in one line of text: the levels of
// the blocks measured in that time (kept as the loudest, since a click that lasts 16 ms must still show in
// a line written once a second) and the counts of the stream (mic_stats). Pure bookkeeping and
// formatting, no hardware.
//
// Use: start from a report of zeros (`report = (Mic_Report_t){0}`), add every block measured
// with mic_level_measure, and when the time is up write the line and start again from zeros.

typedef struct {
    Mic_Level_t level;      // the loudest rms and peak of the blocks, the extremes of min and max, the offset
                            // of the last block, and the clipping of all of them added up
    uint32_t blocks;        // how many blocks were added
} Mic_Report_t;

// Adds one block. The first one is the report; each next one: `rms` and `peak` keep the larger,
// `min` and `max` the extremes, `mean` is the last block's, `clipped` adds up.
void mic_report_add(Mic_Report_t *report, const Mic_Level_t *block);

// Writes "mic_mean=<offset> mic_rms=<> mic_peak=<> mic_clip=<> blocks=<> drop=<> err=<> ovr=<> rec=<>\n"
// into buf (no NUL terminator). A report with no block gives zeros and `blocks=0`, which is how a
// mic that is not producing shows. Counts above 2147483647 are written as 2147483647. Returns the
// number of characters written, or 0 if an argument is null or the line does not fit in cap (buf is
// then unspecified).
[[nodiscard]]
size_t mic_report_format_line(const Mic_Report_t *report, const Mic_Stats_t *stats, char *buf, size_t cap);

#endif //BLINK_MIC_REPORT_H
