//
// Created by ateco on 14/12/2026.
//

#include "adc_units.h"

// The count that means "the input is at VDDA": 2^bits - 1, with bits 12, 10, 8, 6
[[nodiscard]]
static uint32_t full_scale(const ADC_RESOLUTION resolution) {
    return (1u << (12u - 2u * (uint32_t)resolution)) - 1u;
}

// raw * numerator / denominator, rounded to the nearest (halves up); the product needs 64 bits
[[nodiscard]]
static uint64_t divide_rounded(const uint64_t numerator, const uint64_t denominator) {
    return (numerator + denominator / 2u) / denominator;
}

// the same for a signed numerator and a positive denominator, halves away from zero
[[nodiscard]]
static int64_t divide_rounded_signed(const int64_t numerator, const int64_t denominator) {

    if (numerator >= 0) {
        return (numerator + denominator / 2) / denominator;
    }

    return -((-numerator + denominator / 2) / denominator);
}

[[nodiscard]]
static uint32_t scaled_mv(const uint32_t raw, const uint32_t vdda_mv, const ADC_RESOLUTION resolution, const uint32_t factor) {
    const uint32_t full = full_scale(resolution);
    const uint32_t counts = raw < full ? raw : full;

    return (uint32_t)divide_rounded((uint64_t)counts * vdda_mv * factor, full);
}

uint32_t adc_raw_to_mv(const uint32_t raw, const uint32_t vdda_mv, const ADC_RESOLUTION resolution) {
    return scaled_mv(raw, vdda_mv, resolution, 1u);
}

uint32_t adc_vbat_mv(const uint32_t raw, const uint32_t vdda_mv, const ADC_RESOLUTION resolution) {
    return scaled_mv(raw, vdda_mv, resolution, ADC_VBAT_DIVIDER);
}

// A reading at a lower resolution as the 12-bit count the factory values are in
[[nodiscard]]
static uint32_t as_12_bit(const uint32_t raw, const ADC_RESOLUTION resolution) {
    return raw << (2u * (uint32_t)resolution);
}

bool adc_vdda_mv(
    const uint32_t vrefint_raw,
    const ADC_RESOLUTION resolution,
    const Adc_Factory_t *factory,
    uint32_t *out
) {

    if (factory == nullptr || out == nullptr || factory->vrefint_cal == 0u || vrefint_raw == 0u) {
        return false;
    }

    // VREFINT is a fixed voltage: raw = cal * 3.3 V / VDDA, so VDDA = 3.3 V * cal / raw
    const uint64_t numerator = (uint64_t)ADC_FACTORY_VDDA_MV * factory->vrefint_cal;

    *out = (uint32_t)divide_rounded(numerator, as_12_bit(vrefint_raw, resolution));

    return true;
}

bool adc_temperature_mdegc(
    const uint32_t ts_raw,
    const ADC_RESOLUTION resolution,
    const uint32_t vdda_mv,
    const Adc_Factory_t *factory,
    int32_t *out
) {

    if (factory == nullptr || out == nullptr || factory->ts_cal2 <= factory->ts_cal1) {
        return false;
    }

    // At 3.3 V the reading would be raw * vdda / 3300. The line through the two points is
    //   T = 30 + 80 * (reading - cal1) / (cal2 - cal1)    in degrees
    // and the 3300 is kept in the fraction so that nothing is rounded before the end.
    const int64_t reading = (int64_t)as_12_bit(ts_raw, resolution) * vdda_mv;
    const int64_t at_cal1 = (int64_t)factory->ts_cal1 * ADC_FACTORY_VDDA_MV;
    const int64_t span_mdegc = ADC_TS_CAL2_MDEGC - ADC_TS_CAL1_MDEGC;
    const int64_t span_counts = ((int64_t)factory->ts_cal2 - factory->ts_cal1) * ADC_FACTORY_VDDA_MV;

    *out = (int32_t)(ADC_TS_CAL1_MDEGC + divide_rounded_signed(span_mdegc * (reading - at_cal1), span_counts));

    return true;
}

int32_t adc_temperature_datasheet_mdegc(const uint32_t sense_mv) {
    return ADC_TEMP_V25_MDEGC + ((int32_t)sense_mv - ADC_TEMP_V25_MV) * ADC_TEMP_MDEGC_PER_MV;
}

Adc_Factory_t adc_factory_read(void) {

    return (Adc_Factory_t){
        .vrefint_cal = *(const volatile uint16_t *)ADC_VREFINT_CAL_ADDRESS,
        .ts_cal1 = *(const volatile uint16_t *)ADC_TS_CAL1_ADDRESS,
        .ts_cal2 = *(const volatile uint16_t *)ADC_TS_CAL2_ADDRESS,
    };
}
