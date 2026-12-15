//
// Created by ateco on 15/12/2026.
//

#include "mic_report.h"
#include "common.h"

void mic_report_add(Mic_Report_t *report, const Mic_Level_t *block) {

    if (report == nullptr || block == nullptr) {
        return;
    }

    if (report->blocks == 0u) {
        report->level = *block;
        report->blocks = 1u;
        return;
    }

    Mic_Level_t *held = &report->level;

    held->min = block->min < held->min ? block->min : held->min;
    held->max = block->max > held->max ? block->max : held->max;
    held->mean = block->mean;
    held->rms = block->rms > held->rms ? block->rms : held->rms;
    held->peak = block->peak > held->peak ? block->peak : held->peak;
    held->clipped += block->clipped;
    report->blocks++;
}

// A count for a field that takes a signed number: held at the largest it can show
[[nodiscard]]
static int32_t shown(const uint32_t count) {
    return count > (uint32_t)INT32_MAX ? INT32_MAX : (int32_t)count;
}

size_t mic_report_format_line(const Mic_Report_t *report, const Mic_Stats_t *stats, char *buf, const size_t cap) {

    if (report == nullptr || stats == nullptr || buf == nullptr) {
        return 0u;
    }

    const Mic_Level_t *level = &report->level;
    size_t pos = 0u;

    if (!common_format_field(buf, cap, &pos, "mic_mean=", level->mean, ' ')
        || !common_format_field(buf, cap, &pos, "mic_rms=", level->rms, ' ')
        || !common_format_field(buf, cap, &pos, "mic_peak=", level->peak, ' ')
        || !common_format_field(buf, cap, &pos, "mic_clip=", shown(level->clipped), ' ')
        || !common_format_field(buf, cap, &pos, "blocks=", shown(report->blocks), ' ')
        || !common_format_field(buf, cap, &pos, "drop=", shown(stats->dropped), ' ')
        || !common_format_field(buf, cap, &pos, "err=", shown(stats->dma_errors), ' ')
        || !common_format_field(buf, cap, &pos, "ovr=", shown(stats->overruns), ' ')
        || !common_format_field(buf, cap, &pos, "rec=", shown(stats->recoveries), '\n')) {
        return 0u;
    }

    return pos;
}
