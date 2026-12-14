//
// Created by ateco on 14/12/2026.
//

#ifndef BLINK_ADC_H
#define BLINK_ADC_H

#include <stdbool.h>
#include <stdint.h>

#include "stm32f4xx.h"

// One ADC at register level, and the block the three ADCs share. It knows no pins (that is
// board), no DMA (that is the pairing above it) and no units (raw counts become volts and degrees
// in adc_convert).
//
// The shared block holds what one ADC cannot decide alone: the clock divider and the switches of
// the internal channels. The ADC clock may not pass 36 MHz, which at 90 MHz on APB2 means a
// divider of 4 (22.5 MHz); adc_common_init refuses a divider that would break the limit.

typedef enum : uint8_t {
    ADC_OK = 0u,
    ADC_ERR_NULL,
    ADC_ERR_CONFIG,         // a value the chip has no setting for, or a combination it cannot do
    ADC_ERR_TIMEOUT,        // the conversion did not finish in time
    ADC_ERR_OVERRUN,        // a result was lost: the one in DR was not read before the next
} ADC_STATUS;

typedef enum : uint8_t {
    ADC_OP_INIT = 0u,
    ADC_OP_COMMON_INIT,
    ADC_OP_INTERNAL,
    ADC_OP_SAMPLE_TIME,
    ADC_OP_SEQUENCE,
    ADC_OP_CONVERT,
    ADC_OP_SCAN,
    ADC_OP_COMMON_VERIFY,
} ADC_OP;

// status: the outcome. When it is not ADC_OK:
//   operation  which operation failed
//   code       ADC_ERR_CONFIG: the value that was refused (the divided clock for a divider that is
//              too fast, the channel or time for a bad number), ADC_ERR_TIMEOUT / ADC_ERR_OVERRUN:
//              the SR at that moment, 0 otherwise
//   line       where in adc.c it was decided
// `source` is left to the layer above, which knows what to call this driver in a log.
typedef struct {
    ADC_STATUS status;
    ADC_OP operation;
    uint32_t source;
    uint32_t code;
    uint32_t line;
} Adc_Result_t;

// What the chip's resolution setting is worth: fewer bits convert in fewer cycles.
typedef enum : uint8_t {
    ADC_RES_12BIT = 0u,     // the values are the RES field of CR1
    ADC_RES_10BIT,
    ADC_RES_8BIT,
    ADC_RES_6BIT,
} ADC_RESOLUTION;

// How long the input is connected to the sampling capacitor, in ADC clock cycles. The values are
// the SMP field of SMPR1 / SMPR2. A conversion takes this plus 12 cycles at 12 bit.
typedef enum : uint8_t {
    ADC_SAMPLE_3_CYCLES = 0u,
    ADC_SAMPLE_15_CYCLES,
    ADC_SAMPLE_28_CYCLES,
    ADC_SAMPLE_56_CYCLES,
    ADC_SAMPLE_84_CYCLES,
    ADC_SAMPLE_112_CYCLES,
    ADC_SAMPLE_144_CYCLES,
    ADC_SAMPLE_480_CYCLES,
} ADC_SAMPLE_TIME;

// The values are the ADCPRE field of CCR.
typedef enum : uint8_t {
    ADC_PRESCALER_DIV2 = 0u,
    ADC_PRESCALER_DIV4,
    ADC_PRESCALER_DIV6,
    ADC_PRESCALER_DIV8,
} ADC_PRESCALER;

// The internal channels, a set. The temperature sensor and VREFINT share one switch (TSVREFE),
// and the temperature sensor and VBAT share ADC1's channel 18: asking for both at once is
// refused, they have to be read one after the other.
typedef enum : uint8_t {
    ADC_INTERNAL_NONE        = 0u,
    ADC_INTERNAL_TEMPERATURE = 1u << 0,     // ADC1 channel 18
    ADC_INTERNAL_VREFINT     = 1u << 1,     // ADC1 channel 17
    ADC_INTERNAL_VBAT        = 1u << 2,     // ADC1 channel 18, a quarter of the battery voltage (check RM0390)
} ADC_INTERNAL;

constexpr uint8_t ADC_CHANNEL_VREFINT = 17u;
constexpr uint8_t ADC_CHANNEL_TEMPERATURE = 18u;
constexpr uint8_t ADC_CHANNEL_VBAT = 18u;
constexpr uint8_t ADC_CHANNEL_MAX = 18u;
constexpr uint8_t ADC_SEQUENCE_MAX = 16u;

// The longest the ADC clock may run, and the shortest an internal channel may be sampled
// (datasheet). The temperature sensor and VREFINT need 10 us, VBAT 5 us (check the units of the
// last two against the datasheet: they were given as nanoseconds, read here as microseconds).
constexpr uint32_t ADC_CLOCK_MAX_HZ = 36000000u;
constexpr uint32_t ADC_MIN_SAMPLE_NS_TEMPERATURE = 10000u;
constexpr uint32_t ADC_MIN_SAMPLE_NS_VREFINT = 10000u;
constexpr uint32_t ADC_MIN_SAMPLE_NS_VBAT = 5000u;

// Where the factory stored what VREFINT read at 3.3 V (a 16-bit value, 12 bit resolution).
// adc_factory_read (adc_units.h) reads it.
constexpr uintptr_t ADC_VREFINT_CAL_ADDRESS = 0x1FFF7A2Au;

// The temperature sensor's reading at 30 and at 110 degrees C, VDDA = 3.3 V, also 16-bit values
constexpr uintptr_t ADC_TS_CAL1_ADDRESS = 0x1FFF7A2Cu;
constexpr uintptr_t ADC_TS_CAL2_ADDRESS = 0x1FFF7A2Eu;

// What starts a conversion (the EXTSEL field of CR2, with EXTEN for the edge). Only the sources
// this project uses are here; the others are added when something needs them.
typedef enum : uint8_t {
    ADC_TRIGGER_SOFTWARE = 0u,      // adc_start
    ADC_TRIGGER_TIM8_TRGO,          // the rising edge of TIM8's TRGO output (EXTSEL = 0b1110)
} ADC_TRIGGER;

// The bits of the status register, as adc_flags() returns them
constexpr uint32_t ADC_FLAG_EOC = 1u << 1;          // end of a conversion
constexpr uint32_t ADC_FLAG_OVERRUN = 1u << 5;      // a result was lost

typedef struct {
    ADC_RESOLUTION resolution;
} Adc_Config;

typedef struct {
    ADC_TypeDef *regs;
    ADC_Common_TypeDef *common;     // the block all the ADCs share: the clock and the internal channels
    uint32_t pclk2_hz;              // the APB2 clock the ADC clock is divided from
    uint8_t sequence_length;        // how many conversions adc_sequence set up: 0 until it has
    ADC_TRIGGER trigger;            // what adc_scan_config chose
    Adc_Config config;
} Adc_t;

// The ADC clock for an APB2 clock and a divider.
[[nodiscard]]
uint32_t adc_clock_hz(uint32_t pclk2_hz, ADC_PRESCALER prescaler);

// Sets the clock divider of the shared block. ADC_ERR_CONFIG (code: the clock it would have
// given) when that is over ADC_CLOCK_MAX_HZ, and nothing is written.
[[nodiscard]]
Adc_Result_t adc_common_init(ADC_Common_TypeDef *common, ADC_PRESCALER prescaler, uint32_t pclk2_hz);

// The smallest sampling time that lasts at least `min_ns` at an ADC clock of `adc_clock_hz`.
// ADC_ERR_CONFIG (code: the cycles it would need) when even 480 cycles is too short. `out` is
// only written on ADC_OK.
[[nodiscard]]
Adc_Result_t adc_sample_time_for(uint32_t min_ns, uint32_t adc_clock_hz, ADC_SAMPLE_TIME *out);

// Powers the ADC on in single-conversion mode: one channel at a time, started by software, result
// right-aligned, no scan, no interrupts, no DMA. The settings of CR1 and CR2 are written whole.
// The chip needs a few microseconds after this before it converts (tSTAB, check the datasheet);
// the caller waits. `common` is the shared block this ADC belongs to (the clock divider is set
// there by adc_common_init, before the ADC is used). `pclk2_hz` is the APB2 clock: with the divider
// found in `common` it gives the ADC clock, which adc_sample_time needs. ADC_ERR_CONFIG when it is
// 0. `out` is only written on ADC_OK.
[[nodiscard]]
Adc_Result_t adc_init(
    Adc_t *out, ADC_TypeDef *regs, ADC_Common_TypeDef *common, const Adc_Config *config, uint32_t pclk2_hz
);

// Switches the internal channels in `channels` (a set of ADC_INTERNAL) on and all the others off,
// in the block the ADC shares with the others.
// ADC_ERR_CONFIG for the temperature sensor together with VBAT, and for bits that are no channel;
// nothing is written then. An internal channel needs time to start (the temperature sensor up to
// 10 us) before its first reading is valid: the caller waits.
[[nodiscard]]
Adc_Result_t adc_internal_select(Adc_t *adc, uint8_t channels);

// Sets how long `channel` (0 .. ADC_CHANNEL_MAX) is sampled and leaves the other channels alone.
// The internal channels have a minimum in the datasheet, and a time under it gives a wrong reading
// and no error, so it is refused here: ADC_ERR_CONFIG (code: the cycles needed at the ADC clock the
// divider in the shared block gives right now) and nothing is written. Channel 17 needs
// ADC_MIN_SAMPLE_NS_VREFINT; channel 18 is the temperature sensor and VBAT, and takes the longer of
// the two minimums, since which of them is switched on is not known here.
[[nodiscard]]
Adc_Result_t adc_sample_time(Adc_t *adc, uint8_t channel, ADC_SAMPLE_TIME time);

// The channels to convert, in order: 1 .. ADC_SEQUENCE_MAX of them, each 0 .. ADC_CHANNEL_MAX.
// Writes the three sequence registers whole, so nothing of an earlier sequence stays.
[[nodiscard]]
Adc_Result_t adc_sequence(Adc_t *adc, const uint8_t *channels, uint8_t count);

// Starts the sequence from software. First clears the status flags, so a result left over from
// before cannot pass for the new one.
void adc_start(Adc_t *adc);

[[nodiscard]]
uint32_t adc_flags(const Adc_t *adc);

// The result of the last conversion. Reading it clears the end-of-conversion flag.
[[nodiscard]]
uint16_t adc_read(Adc_t *adc);

// One channel, converted and waited for: makes it the whole sequence, starts, waits up to
// `countdown` polls for the end of the conversion and reads. ADC_ERR_TIMEOUT if it did not end,
// ADC_ERR_OVERRUN if a result was lost. `out` is only written on ADC_OK.
[[nodiscard]]
Adc_Result_t adc_convert(Adc_t *adc, uint8_t channel, uint16_t *out, uint32_t countdown);

// Checks that the shared block is set as the caller expects, and writes nothing. The three ADCs share
// one divider (the ADCPRE field of CCR), so the second ADC to be brought up must not set it again
// with a different value: that would change the clock of the first, and with it the sampling
// times it was given. ADC_ERR_CONFIG, with `code` telling which check failed:
//   `expected` is not a divider the chip has: the value
//   `expected` would give a clock over ADC_CLOCK_MAX_HZ: that clock in Hz
//   the field in CCR is not `expected`: the divider that is there (0 to 3, the ADC_PRESCALER values)
// The last one is also what an ADC brought up before the one that sets the divider sees: the
// field holds its reset value (divide by 2).
[[nodiscard]]
Adc_Result_t adc_common_verify(const ADC_Common_TypeDef *common, ADC_PRESCALER expected, uint32_t pclk2_hz);

/* ---- scan with a trigger and DMA (a sketch: not tested yet) --------------- */

// Scan mode: one trigger converts the whole sequence (adc_sequence), once, and the ADC then waits for
// the next trigger. The end-of-conversion flag is raised after each conversion and not only after
// the last, so a lost result is seen as an overrun. `trigger` says what starts the sequence; the
// ADC does not obey it until adc_trigger_arm. ADC_ERR_CONFIG for a trigger that does not exist.
[[nodiscard]]
Adc_Result_t adc_scan_config(Adc_t *adc, ADC_TRIGGER trigger);

// Lets the trigger chosen in adc_scan_config start the sequence / stops it from doing so. A
// conversion already running finishes. Nothing to do for the software trigger.
void adc_trigger_arm(Adc_t *adc);
void adc_trigger_disarm(Adc_t *adc);

// Has the ADC raise a DMA request after every conversion, and keep raising them for as long as the
// stream is circular (the DDS bit: without it the requests stop after the stream's first lap).
void adc_dma_request(Adc_t *adc, bool on);

// The address of the data register, for the DMA stream.
[[nodiscard]]
uintptr_t adc_data_address(const Adc_t *adc);

// Clears the given flags (a set of ADC_FLAG_*) and leaves the others.
void adc_flags_clear(Adc_t *adc, uint32_t flags);

#endif //BLINK_ADC_H
