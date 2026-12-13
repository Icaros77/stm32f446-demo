//
// Created by ateco on 14/12/2026.
//

#include "adc_monitor.h"
#include "common.h"

#define RESULT_OK() ((Adc_Monitor_Result_t){.status = ADC_MONITOR_OK})
#define RESULT_FAILED(failed_status, detail) ((Adc_Monitor_Result_t){ \
    .status = (failed_status), .code = (uint32_t)(detail) \
})

constexpr uint8_t LAST_PIN_CHANNEL = 15u;

// Can the factory values be used: a reference and two temperature points in rising order. An
// erased chip reads 0xFFFF for all three, which is not in rising order.
[[nodiscard]]
static bool factory_usable(const Adc_Factory_t *factory) {
    return factory->vrefint_cal != 0u && factory->ts_cal2 > factory->ts_cal1;
}

Adc_Monitor_Result_t adc_monitor_init(
    Adc_Monitor_t *out, Adc_t *adc, const Adc_Monitor_Config *config, const uint32_t now_ms
) {

    if (out == nullptr || adc == nullptr || config == nullptr) {
        return RESULT_FAILED(ADC_MONITOR_ERR_NULL, 0u);
    }

    const uint8_t channel = config->potentiometer_channel;

    if (channel != ADC_MONITOR_NO_POTENTIOMETER && channel > LAST_PIN_CHANNEL) {
        return RESULT_FAILED(ADC_MONITOR_ERR_CONFIG, channel);
    }

    if (!factory_usable(&config->factory)) {
        return RESULT_FAILED(ADC_MONITOR_ERR_FACTORY, 0u);
    }

    auto const selected = adc_internal_select(adc, ADC_INTERNAL_TEMPERATURE | ADC_INTERNAL_VREFINT);

    if (selected.status != ADC_OK) {
        return RESULT_FAILED(ADC_MONITOR_ERR_ADC, selected.status);
    }

    *out = (Adc_Monitor_t){.adc = adc, .config = *config, .started_ms = now_ms};

    return RESULT_OK();
}

// One conversion, into `out`: the adc driver's failure is this library's ERR_ADC
[[nodiscard]]
static Adc_Monitor_Result_t convert(Adc_t *adc, const uint8_t channel, uint16_t *out, const uint32_t countdown) {
    auto const result = adc_convert(adc, channel, out, countdown);

    if (result.status != ADC_OK) {
        return RESULT_FAILED(ADC_MONITOR_ERR_ADC, result.status);
    }

    return RESULT_OK();
}

[[nodiscard]]
static Adc_Monitor_Result_t convert_all(const Adc_Monitor_t *monitor, Adc_Monitor_Raw_t *raw) {
    Adc_t *const adc = monitor->adc;
    const uint32_t countdown = monitor->config.countdown;

    auto const vrefint = convert(adc, ADC_CHANNEL_VREFINT, &raw->vrefint, countdown);

    if (vrefint.status != ADC_MONITOR_OK) {
        return vrefint;
    }

    auto const temperature = convert(adc, ADC_CHANNEL_TEMPERATURE, &raw->temperature, countdown);

    if (temperature.status != ADC_MONITOR_OK) {
        return temperature;
    }

    if (monitor->config.potentiometer_channel == ADC_MONITOR_NO_POTENTIOMETER) {
        return RESULT_OK();
    }

    return convert(adc, monitor->config.potentiometer_channel, &raw->potentiometer, countdown);
}

Adc_Monitor_Result_t adc_monitor_measure(Adc_Monitor_t *monitor, const uint32_t now_ms, Adc_Reading_t *out) {

    if (monitor == nullptr || monitor->adc == nullptr || out == nullptr) {
        return RESULT_FAILED(ADC_MONITOR_ERR_NULL, 0u);
    }

    if (now_ms - monitor->started_ms < ADC_MONITOR_STARTUP_MS) {
        return RESULT_FAILED(ADC_MONITOR_ERR_NOT_READY, now_ms - monitor->started_ms);
    }

    Adc_Monitor_Raw_t raw = {0};
    auto const converted = convert_all(monitor, &raw);

    if (converted.status != ADC_MONITOR_OK) {
        return converted;
    }

    return adc_monitor_compute(
        &raw,
        monitor->adc->config.resolution,
        &monitor->config.factory,
        monitor->config.potentiometer_channel != ADC_MONITOR_NO_POTENTIOMETER,
        out
    );
}

Adc_Monitor_Result_t adc_monitor_compute(
    const Adc_Monitor_Raw_t *raw,
    const ADC_RESOLUTION resolution,
    const Adc_Factory_t *factory,
    const bool has_potentiometer,
    Adc_Reading_t *out
) {

    if (raw == nullptr || factory == nullptr || out == nullptr) {
        return RESULT_FAILED(ADC_MONITOR_ERR_NULL, 0u);
    }

    if (!factory_usable(factory)) {
        return RESULT_FAILED(ADC_MONITOR_ERR_FACTORY, 0u);
    }

    Adc_Reading_t reading = {.raw = *raw};

    if (!adc_vdda_mv(raw->vrefint, resolution, factory, &reading.vdda_mv)) {
        return RESULT_FAILED(ADC_MONITOR_ERR_REFERENCE, raw->vrefint);
    }

    if (!adc_temperature_mdegc(raw->temperature, resolution, reading.vdda_mv, factory, &reading.temperature_mdegc)) {
        return RESULT_FAILED(ADC_MONITOR_ERR_FACTORY, raw->temperature);
    }

    reading.temperature_datasheet_mdegc =
        adc_temperature_datasheet_mdegc(adc_raw_to_mv(raw->temperature, reading.vdda_mv, resolution));

    if (has_potentiometer) {
        reading.potentiometer_mv = adc_raw_to_mv(raw->potentiometer, reading.vdda_mv, resolution);
    }

    *out = reading;

    return RESULT_OK();
}

// "name=" and the number, then `separator`; false when it does not fit
[[nodiscard]]
static bool append_field(char *buf, const size_t cap, size_t *pos, const char *name, const int32_t value, const char separator) {

    for (; *name != '\0'; name++) {
        if (*pos >= cap) {
            return false;
        }

        buf[(*pos)++] = *name;
    }

    const size_t written = common_format_i32(value, &buf[*pos], cap - *pos);

    if (written == 0u || *pos + written >= cap) {            // the separator has to fit as well
        return false;
    }

    *pos += written;
    buf[(*pos)++] = separator;

    return true;
}

size_t adc_monitor_format_line(const Adc_Reading_t *reading, char *buf, const size_t cap) {

    if (reading == nullptr || buf == nullptr) {
        return 0u;
    }

    size_t pos = 0u;

    if (!append_field(buf, cap, &pos, "vdda=", (int32_t)reading->vdda_mv, ' ')
        || !append_field(buf, cap, &pos, "pot=", (int32_t)reading->potentiometer_mv, ' ')
        || !append_field(buf, cap, &pos, "temp=", reading->temperature_mdegc, ' ')
        || !append_field(buf, cap, &pos, "temp_ds=", reading->temperature_datasheet_mdegc, '\n')) {
        return 0u;
    }

    return pos;
}
