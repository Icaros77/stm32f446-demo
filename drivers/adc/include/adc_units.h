//
// Created by ateco on 14/12/2026.
//

#ifndef BLINK_ADC_UNITS_H
#define BLINK_ADC_UNITS_H

#include <stdbool.h>
#include <stdint.h>

#include "adc.h"

// From the counts the ADC gives to volts and degrees. Pure arithmetic: no register, no memory
// read, so every function here is tested on the host with numbers worked out by hand. Integer
// only (millivolts, millidegrees): no float, no rounding surprise between chips.
//
// A count is relative to the ADC's reference, VDDA, and not to a fixed 3.3 V: the supply of a
// board is 3.3 V give or take a few percent, and every reading moves with it. adc_vdda_mv
// measures it from the internal reference, whose factory reading at exactly 3.3 V is known.
// Counts are converted as volts = counts * VDDA / full scale, with the full scale being
// 2^bits - 1 as in ST's own formulas (4095 at 12 bit).

// What the factory stored, from ADC_VREFINT_CAL_ADDRESS, ADC_TS_CAL1_ADDRESS and
// ADC_TS_CAL2_ADDRESS (all raw 12-bit readings taken at VDDA = 3.3 V).
typedef struct {
    uint16_t vrefint_cal;       // VREFINT, at 30 degrees C
    uint16_t ts_cal1;           // the temperature sensor at 30 degrees C
    uint16_t ts_cal2;           // the temperature sensor at 110 degrees C
} Adc_Factory_t;

// Reads the three values from the chip's ROM. The one function in this file that reads memory,
// and a fixed address is not there on the host, so it is checked on the board: the supply
// measured from VREFINT has to come out near 3300 mV and the temperature near the room's.
[[nodiscard]]
Adc_Factory_t adc_factory_read(void);

constexpr uint32_t ADC_FACTORY_VDDA_MV = 3300u;
constexpr int32_t ADC_TS_CAL1_MDEGC = 30000;
constexpr int32_t ADC_TS_CAL2_MDEGC = 110000;

// The datasheet's own figures for the temperature sensor, for when the factory values are not used:
// 0.76 V at 25 degrees C and 2.5 mV per degree.
constexpr int32_t ADC_TEMP_V25_MV = 760;
constexpr int32_t ADC_TEMP_MDEGC_PER_MV = 400;      // 1 mV is 1 / 2.5 degrees = 0.4 degrees
constexpr int32_t ADC_TEMP_V25_MDEGC = 25000;

// VBAT is measured through a divider, and the ADC sees a quarter of it (check RM0390: some
// F4 parts have /2).
constexpr uint32_t ADC_VBAT_DIVIDER = 4u;

// Counts to millivolts for a reference of `vdda_mv`, rounded to the nearest. A count above the
// full scale (a corrupt value) counts as the full scale.
[[nodiscard]]
uint32_t adc_raw_to_mv(uint32_t raw, uint32_t vdda_mv, ADC_RESOLUTION resolution);

// The battery voltage, in millivolts, from the count of the VBAT channel (the divider included).
[[nodiscard]]
uint32_t adc_vbat_mv(uint32_t raw, uint32_t vdda_mv, ADC_RESOLUTION resolution);

// VDDA in millivolts from a reading of the internal reference: the reference is the same voltage
// whatever the supply is, so the lower the count, the higher VDDA. false (and `out` untouched)
// for a reading or a factory value of 0, or a null pointer.
[[nodiscard]]
bool adc_vdda_mv(uint32_t vrefint_raw, ADC_RESOLUTION resolution, const Adc_Factory_t *factory, uint32_t *out);

// Temperature in millidegrees C from a reading of the temperature sensor, by the two factory
// points: the reading is first scaled to what it would be at 3.3 V, then placed on the line through
// (ts_cal1, 30 degrees) and (ts_cal2, 110 degrees). Exact integer arithmetic, rounded to the nearest
// millidegree. false (and `out` untouched) when the factory points are not in rising order or a
// pointer is null.
[[nodiscard]]
bool adc_temperature_mdegc(
    uint32_t ts_raw,
    ADC_RESOLUTION resolution,
    uint32_t vdda_mv,
    const Adc_Factory_t *factory,
    int32_t *out
);

// The same from the datasheet's average figures and the sensor's voltage in millivolts
// (adc_raw_to_mv of the reading). Less accurate than the factory points: the slope and the offset
// differ from chip to chip, which is what the factory points correct.
[[nodiscard]]
int32_t adc_temperature_datasheet_mdegc(uint32_t sense_mv);

#endif //BLINK_ADC_UNITS_H
