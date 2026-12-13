//
// Created by ateco on 14/12/2026.
//

#ifndef BLINK_ADC_MONITOR_H
#define BLINK_ADC_MONITOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "adc.h"
#include "adc_units.h"

// What the firmware knows about its analog side: the supply voltage, the chip's temperature and
// one voltage on a pin (the potentiometer). It gets an ADC that is already running and knows
// nothing about pins, clocks or which board it runs on; the caller says which channel the
// potentiometer is on.
//
// The supply is measured first, from the internal reference, and every other reading is worked
// out against it: the ADC counts relative to VDDA, so a 3.2 V supply would otherwise show up as
// a changed potentiometer and a changed temperature.
//
// What the caller has to prepare (it is the board's job, with the `Board_Adc1_Config` of the
// board): the potentiometer's pin in analog mode and a sampling time that suits it, and channels
// 17 and 18 sampled for at least the datasheet's 10 us, which the ADC driver refuses to set lower.

// Sampling times that go with this library, for the caller's channel list
constexpr ADC_SAMPLE_TIME ADC_MONITOR_INTERNAL_SAMPLE_TIME = ADC_SAMPLE_480_CYCLES;     // 21.3 us at 22.5 MHz
constexpr ADC_SAMPLE_TIME ADC_MONITOR_POTENTIOMETER_SAMPLE_TIME = ADC_SAMPLE_144_CYCLES;

// `potentiometer_channel` of a configuration that has none
constexpr uint8_t ADC_MONITOR_NO_POTENTIOMETER = 0xFFu;

// Time the internal channels need to start after they are switched on: the temperature sensor takes
// up to 10 us and the ADC itself a few. Measured in whole milliseconds of the caller's clock, and a
// tick can be a microsecond old when it counts, so two are waited.
constexpr uint32_t ADC_MONITOR_STARTUP_MS = 2u;

typedef enum : uint8_t {
    ADC_MONITOR_OK = 0u,
    ADC_MONITOR_ERR_NULL,
    ADC_MONITOR_ERR_CONFIG,     // a channel that is not on a pin; `code` is the channel
    ADC_MONITOR_ERR_FACTORY,    // the factory values are not usable (erased, or not in rising order)
    ADC_MONITOR_ERR_NOT_READY,  // asked before ADC_MONITOR_STARTUP_MS had passed
    ADC_MONITOR_ERR_ADC,        // the adc driver refused or the conversion failed; `code` is the ADC_STATUS
    ADC_MONITOR_ERR_REFERENCE,  // the internal reference read 0: the supply cannot be worked out
} ADC_MONITOR_STATUS;

typedef struct {
    ADC_MONITOR_STATUS status;
    uint32_t code;
} Adc_Monitor_Result_t;

typedef struct {
    Adc_Factory_t factory;              // from adc_factory_read(), or made up in a test
    uint8_t potentiometer_channel;      // 0 .. 15, or ADC_MONITOR_NO_POTENTIOMETER
    uint32_t countdown;                 // polls of the end-of-conversion flag before a conversion times out
} Adc_Monitor_Config;

typedef struct {
    Adc_t *adc;
    Adc_Monitor_Config config;
    uint32_t started_ms;
} Adc_Monitor_t;

// The counts of one round, as the ADC gave them
typedef struct {
    uint16_t vrefint;
    uint16_t temperature;
    uint16_t potentiometer;
} Adc_Monitor_Raw_t;

typedef struct {
    Adc_Monitor_Raw_t raw;
    uint32_t vdda_mv;                       // the supply, from the internal reference
    uint32_t potentiometer_mv;              // 0 when there is no potentiometer
    int32_t temperature_mdegc;              // by the factory points
    int32_t temperature_datasheet_mdegc;    // by the datasheet figures, to see how far they are
} Adc_Reading_t;

// Switches on the temperature sensor and the reference and records when, at `now_ms`. The ADC has
// to be initialised and the channels' sampling times set (the board does both). `out` is only
// written on ADC_MONITOR_OK.
[[nodiscard]]
Adc_Monitor_Result_t adc_monitor_init(Adc_Monitor_t *out, Adc_t *adc, const Adc_Monitor_Config *config, uint32_t now_ms);

// One round: the reference, the temperature sensor and the potentiometer, converted one after the
// other, then worked out against the supply that was just measured. ADC_MONITOR_ERR_NOT_READY under
// ADC_MONITOR_STARTUP_MS after the init, with nothing converted. `out` is only written on OK.
[[nodiscard]]
Adc_Monitor_Result_t adc_monitor_measure(Adc_Monitor_t *monitor, uint32_t now_ms, Adc_Reading_t *out);

// The worked-out part of a round, without the ADC: counts to a reading. Separate so it is tested
// with numbers worked out by hand. `has_potentiometer` false leaves its voltage 0. ERR_REFERENCE for
// a reference count of 0, ERR_FACTORY for factory values that are not usable. `out` is only written on OK.
[[nodiscard]]
Adc_Monitor_Result_t adc_monitor_compute(
    const Adc_Monitor_Raw_t *raw,
    ADC_RESOLUTION resolution,
    const Adc_Factory_t *factory,
    bool has_potentiometer,
    Adc_Reading_t *out
);

// Writes "vdda=<mV> pot=<mV> temp=<mdegC> temp_ds=<mdegC>\n" into buf (no NUL terminator).
// Returns the number of characters written, or 0 if an argument is null or the line does not fit
// in cap (buf contents are then unspecified).
[[nodiscard]]
size_t adc_monitor_format_line(const Adc_Reading_t *reading, char *buf, size_t cap);

#endif //BLINK_ADC_MONITOR_H
