#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "stm32f4xx.h"
#include "board_button.h"
#include "board_adc1.h"
#include "board_adc2_scan.h"
#include "board_clock.h"
#include "board_dma1.h"
#include "board_dma2.h"
#include "board_fail.h"
#include "board_i2c1.h"
#include "board_led.h"
#include "board_mco1.h"
#include "board_pwm.h"
#include "board_usart2.h"
#include "board_usart2_dma.h"
#include "gpio.h"
#include "systick.h"

// Board only passes the peripherals on: which pin, which alternate function, which clock to
// switch on, in which order. So the drivers underneath are replaced by recorders (--wrap) and
// these tests read the calls of what board asked them to do. The peripheral pointers (RCC, GPIOA,
// ...) are only compared, never touched.
//
// What cannot be tested here: whether PA2 really is the ST-Link's TX line. The upload test
// over the Pi 5 is what proves that.

typedef enum {
    EV_RCC_GPIOA, EV_RCC_GPIOB, EV_RCC_GPIOC, EV_RCC_USART2, EV_RCC_I2C1, EV_RCC_TIM2, EV_RCC_DMA1, EV_RCC_DMA2,
    EV_MCO1, EV_CLOCK_INIT, EV_SYSTICK_INIT,
    EV_GPIO_OUTPUT, EV_GPIO_WRITE, EV_GPIO_ALT, EV_GPIO_SPEED, EV_GPIO_PULL, EV_GPIO_OTYPE,
    EV_UART_INIT, EV_I2C_INIT, EV_PWM_INIT, EV_DMA_INIT, EV_UART_DMA_INIT,
    EV_RCC_ADC1, EV_GPIO_ANALOG, EV_ADC_COMMON_INIT, EV_ADC_INIT, EV_ADC_SAMPLE_TIME,
    EV_RCC_ADC2, EV_RCC_TIM8, EV_ADC_VERIFY, EV_ADC_SEQUENCE, EV_ADC_SCAN, EV_TIMER_INIT, EV_ADC_DMA_INIT,
    EV_NVIC_ENABLE,
} EV;

typedef struct {
    EV kind;
    uintptr_t where;        // the port, the peripheral, or the first argument
    uint32_t a;
    uint32_t b;
} Event;

static Event calls[64];
static size_t count;

static void record(const EV kind, const void *where, const uint32_t a, const uint32_t b) {
    TEST_ASSERT_TRUE(count < sizeof calls / sizeof calls[0]);
    calls[count++] = (Event){kind, (uintptr_t)where, a, b};
}

static void expect(const size_t i, const EV kind, const void *where, const uint32_t a, const uint32_t b) {
    TEST_ASSERT_TRUE_MESSAGE(i < count, "fewer calls than expected");
    TEST_ASSERT_EQUAL_INT_MESSAGE(kind, calls[i].kind, "kind of call");
    TEST_ASSERT_EQUAL_UINT_MESSAGE((uintptr_t)where, calls[i].where, "which port or peripheral");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(a, calls[i].a, "first argument");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(b, calls[i].b, "second argument");
}

// ---- what the recorders answer, and what they saw ----

static RCC_INIT_STATUS_CODE rcc_clock_result;
static SYSTICK_STATUS systick_result;
static Uart_Result_t uart_result;
static I2C_STATUS i2c_result;
static PWM_STATUS pwm_result;
static Dma_Result_t dma_result;
static Uart_Dma_Result_t uart_dma_result;
static Adc_Result_t adc_common_result;
static Adc_Result_t adc_init_result;
static Adc_Result_t adc_sample_result;
static uint32_t adc_sample_calls_before_failing;     // the Nth adc_sample_time answers adc_sample_result
static uint32_t adc_sample_calls;
static Adc_Result_t adc_verify_result;
static Adc_Result_t adc_sequence_result;
static Adc_Result_t adc_scan_result;
static TIMER_TRIGGER_STATUS timer_result;
static Adc_Dma_Result_t adc_dma_result;
static uint8_t seen_sequence[16];
static ADC_TRIGGER seen_trigger;
static const void *seen_pair_adc;
static const void *seen_pair_stream;
static Dma_Config seen_stream_config[8];     // what dma_init was given, by stream
static const void *seen_pair_uart;
static const void *seen_pair_rx;
static const void *seen_pair_tx;
static bool pin_is_low;
static RCC_Config seen_rcc_config;
static const void *seen_out;
static const void *seen_controller;
static const void *seen_config;
static uint8_t seen_channel;

static size_t writes_before_leaving;        // board_fail never returns: leave through longjmp
static jmp_buf leave;

void __wrap_rcc_enable_gpioa(RCC_TypeDef *rcc) { record(EV_RCC_GPIOA, rcc, 0u, 0u); }
void __wrap_rcc_enable_gpiob(RCC_TypeDef *rcc) { record(EV_RCC_GPIOB, rcc, 0u, 0u); }
void __wrap_rcc_enable_gpioc(RCC_TypeDef *rcc) { record(EV_RCC_GPIOC, rcc, 0u, 0u); }
void __wrap_rcc_enable_usart2(RCC_TypeDef *rcc) { record(EV_RCC_USART2, rcc, 0u, 0u); }
void __wrap_rcc_enable_i2c1(RCC_TypeDef *rcc) { record(EV_RCC_I2C1, rcc, 0u, 0u); }
void __wrap_rcc_enable_tim2(RCC_TypeDef *rcc) { record(EV_RCC_TIM2, rcc, 0u, 0u); }
void __wrap_rcc_enable_dma1(RCC_TypeDef *rcc) { record(EV_RCC_DMA1, rcc, 0u, 0u); }
void __wrap_rcc_enable_dma2(RCC_TypeDef *rcc) { record(EV_RCC_DMA2, rcc, 0u, 0u); }

void __wrap_rcc_mco1_enable(RCC_TypeDef *rcc, const RCC_MCO1_SOURCE source, const RCC_MCO1_PRESCALER psc) {
    record(EV_MCO1, rcc, (uint32_t)source, (uint32_t)psc);
}

RCC_INIT_STATUS_CODE __wrap_rcc_clock_init(
    RCC_TypeDef *rcc, FLASH_TypeDef *flash, PWR_TypeDef *pwr, const RCC_Config *config, RCC_Clocks *out
) {
    (void)flash; (void)pwr;
    record(EV_CLOCK_INIT, rcc, 0u, 0u);
    seen_rcc_config = *config;
    if (rcc_clock_result == RCC_OK) {
        *out = (RCC_Clocks){.sysclk_hz = 180000000u, .hclk_hz = 180000000u, .apb1_hz = 45000000u, .apb2_hz = 90000000u};
    }
    return rcc_clock_result;
}

SYSTICK_STATUS __wrap_systick_init(SysTick_Type *sys, const uint32_t clock) {
    record(EV_SYSTICK_INIT, sys, clock, 0u);
    return systick_result;
}

void __wrap_gpio_set_output(GPIO_TypeDef *port, const uint32_t pin) { record(EV_GPIO_OUTPUT, port, pin, 0u); }

void __wrap_gpio_write(GPIO_TypeDef *port, const uint32_t pin, const bool on) {
    record(EV_GPIO_WRITE, port, pin, on ? 1u : 0u);

    if (writes_before_leaving != 0u && --writes_before_leaving == 0u) {
        longjmp(leave, 1);
    }
}

void __wrap_gpio_set_alternate(GPIO_TypeDef *port, const uint32_t pin, const uint32_t af) { record(EV_GPIO_ALT, port, pin, af); }
void __wrap_gpio_set_speed(GPIO_TypeDef *port, const uint32_t pin, const GPIO_SPEED speed) { record(EV_GPIO_SPEED, port, pin, (uint32_t)speed); }
void __wrap_gpio_set_pull(GPIO_TypeDef *port, const uint32_t pin, const GPIO_PULL pull) { record(EV_GPIO_PULL, port, pin, (uint32_t)pull); }
void __wrap_gpio_set_output_type(GPIO_TypeDef *port, const uint32_t pin, const GPIO_OTYPE type) { record(EV_GPIO_OTYPE, port, pin, (uint32_t)type); }

bool __wrap_gpio_is_set_low(const GPIO_TypeDef *port, const uint32_t pin) {
    (void)port; (void)pin;
    return pin_is_low;
}

Uart_Result_t __wrap_uart_init(Uart_t *out, USART_TypeDef *regs, const UART_CONFIG *config, const uint32_t pclk_hz) {
    record(EV_UART_INIT, regs, config->baud_rate, pclk_hz);
    seen_out = out;
    return uart_result;
}

I2C_STATUS __wrap_i2c_init(I2c_t *bus, I2C_TypeDef *i2c, const I2C_Config *config, const uint32_t pclk_hz) {
    record(EV_I2C_INIT, i2c, pclk_hz, 0u);
    seen_out = bus;
    seen_config = config;
    return i2c_result;
}

PWM_STATUS __wrap_pwm_init(Pwm_t *out, TIM_TypeDef *timer, const uint8_t channel, const PWM_Config *config, const uint32_t timer_clock_hz) {
    record(EV_PWM_INIT, timer, timer_clock_hz, 0u);
    seen_out = out;
    seen_channel = channel;
    seen_config = config;
    return pwm_result;
}

Dma_Result_t __wrap_dma_init(
    Dma_t *out, DMA_TypeDef *controller, DMA_Stream_TypeDef *stream, const uint8_t index, const Dma_Config *config
) {
    record(EV_DMA_INIT, stream, index, config->irq);
    seen_stream_config[index & 7u] = *config;
    seen_out = out;
    seen_controller = controller;
    seen_config = config;
    return dma_result;
}

Uart_Dma_Result_t __wrap_uart_dma_init(Uart_Dma_t *out, Uart_t *uart, Dma_t *rx, Dma_t *tx) {
    record(EV_UART_DMA_INIT, out, rx != nullptr ? 1u : 0u, tx != nullptr ? 1u : 0u);
    seen_pair_uart = uart;
    seen_pair_rx = rx;
    seen_pair_tx = tx;
    return uart_dma_result;
}

void __wrap_rcc_enable_adc1(RCC_TypeDef *rcc) { record(EV_RCC_ADC1, rcc, 0u, 0u); }
void __wrap_gpio_set_analog(GPIO_TypeDef *port, const uint32_t pin) { record(EV_GPIO_ANALOG, port, pin, 0u); }

Adc_Result_t __wrap_adc_common_init(ADC_Common_TypeDef *common, const ADC_PRESCALER prescaler, const uint32_t pclk2_hz) {
    record(EV_ADC_COMMON_INIT, common, (uint32_t)prescaler, pclk2_hz);
    return adc_common_result;
}

// acts like the real one on success, so what board copies out can be looked at
Adc_Result_t __wrap_adc_init(
    Adc_t *out, ADC_TypeDef *regs, ADC_Common_TypeDef *common, const Adc_Config *config, const uint32_t pclk2_hz
) {
    record(EV_ADC_INIT, regs, (uint32_t)config->resolution, pclk2_hz);

    if (adc_init_result.status == ADC_OK) {
        *out = (Adc_t){.regs = regs, .common = common, .pclk2_hz = pclk2_hz, .config = *config};
    }

    return adc_init_result;
}

Adc_Result_t __wrap_adc_sample_time(Adc_t *adc, const uint8_t channel, const ADC_SAMPLE_TIME time) {
    record(EV_ADC_SAMPLE_TIME, adc->regs, channel, (uint32_t)time);

    if (adc_sample_calls++ == adc_sample_calls_before_failing) {
        return adc_sample_result;
    }

    return (Adc_Result_t){.status = ADC_OK};
}

void __wrap_rcc_enable_adc2(RCC_TypeDef *rcc) { record(EV_RCC_ADC2, rcc, 0u, 0u); }
void __wrap_rcc_enable_tim8(RCC_TypeDef *rcc) { record(EV_RCC_TIM8, rcc, 0u, 0u); }

Adc_Result_t __wrap_adc_common_verify(const ADC_Common_TypeDef *common, const ADC_PRESCALER expected, const uint32_t pclk2_hz) {
    record(EV_ADC_VERIFY, common, (uint32_t)expected, pclk2_hz);
    return adc_verify_result;
}

Adc_Result_t __wrap_adc_sequence(Adc_t *adc, const uint8_t *channels, const uint8_t channel_count) {
    record(EV_ADC_SEQUENCE, adc->regs, channel_count, 0u);
    memcpy(seen_sequence, channels, channel_count);
    return adc_sequence_result;
}

Adc_Result_t __wrap_adc_scan_config(Adc_t *adc, const ADC_TRIGGER trigger) {
    record(EV_ADC_SCAN, adc->regs, (uint32_t)trigger, 0u);
    seen_trigger = trigger;
    return adc_scan_result;
}

TIMER_TRIGGER_STATUS __wrap_timer_trigger_init(Timer_Trigger_t *out, TIM_TypeDef *timer, const uint32_t timer_clock_hz, const uint32_t rate_hz) {
    record(EV_TIMER_INIT, timer, timer_clock_hz, rate_hz);

    if (timer_result == TIMER_TRIGGER_OK) {
        *out = (Timer_Trigger_t){.timer = timer, .rate_hz = rate_hz};
    }

    return timer_result;
}

Adc_Dma_Result_t __wrap_adc_dma_init(Adc_Dma_t *out, Adc_t *adc, Dma_t *stream) {
    record(EV_ADC_DMA_INIT, out, 0u, 0u);
    seen_pair_adc = adc;
    seen_pair_stream = stream;

    if (adc_dma_result.status == ADC_DMA_OK) {
        *out = (Adc_Dma_t){.adc = adc, .stream = stream};
    }

    return adc_dma_result;
}

void NVIC_EnableIRQ(const IRQn_Type irq) { record(EV_NVIC_ENABLE, nullptr, (uint32_t)irq, 0u); }
void NVIC_DisableIRQ(const IRQn_Type irq) { (void)irq; }
void NVIC_ClearPendingIRQ(const IRQn_Type irq) { (void)irq; }

static RCC_Clocks clocks;

void setUp(void) {
    memset(calls, 0, sizeof calls);
    count = 0u;
    rcc_clock_result = RCC_OK;
    systick_result = SYSTICK_OK;
    uart_result = (Uart_Result_t){.status = UART_OK};
    i2c_result = I2C_OK;
    pwm_result = PWM_OK;
    dma_result = (Dma_Result_t){.status = DMA_OK};
    uart_dma_result = (Uart_Dma_Result_t){.status = UART_DMA_OK};
    adc_common_result = (Adc_Result_t){.status = ADC_OK};
    adc_init_result = (Adc_Result_t){.status = ADC_OK};
    adc_sample_result = (Adc_Result_t){.status = ADC_OK};
    adc_sample_calls_before_failing = 0xFFFFFFFFu;
    adc_sample_calls = 0u;
    adc_verify_result = (Adc_Result_t){.status = ADC_OK};
    adc_sequence_result = (Adc_Result_t){.status = ADC_OK};
    adc_scan_result = (Adc_Result_t){.status = ADC_OK};
    timer_result = TIMER_TRIGGER_OK;
    adc_dma_result = (Adc_Dma_Result_t){.status = ADC_DMA_OK};
    memset(seen_sequence, 0xFF, sizeof seen_sequence);
    seen_trigger = ADC_TRIGGER_SOFTWARE;
    seen_pair_adc = seen_pair_stream = nullptr;
    memset(seen_stream_config, 0, sizeof seen_stream_config);
    seen_pair_uart = seen_pair_rx = seen_pair_tx = nullptr;
    seen_controller = nullptr;
    pin_is_low = false;
    seen_out = nullptr;
    seen_config = nullptr;
    seen_channel = 0u;
    writes_before_leaving = 0u;
    clocks = (RCC_Clocks){.sysclk_hz = 180000000u, .hclk_hz = 180000000u, .apb1_hz = 45000000u, .apb2_hz = 90000000u};
}

// The peripherals are given away once, so each test hands them back for the next one.
void tearDown(void) {
    board_usart2_release();
    board_i2c1_release();
    board_pwm_release();
    board_adc1_release();
    board_adc2_scan_release();
    for (uint8_t stream = 0u; stream < 8u; stream++) {
        board_dma1_stream_release(stream);
        board_dma2_stream_release(stream);
    }
}

/* ---- clock ---- */

void test_clock_init_starts_the_180_mhz_clock_and_then_systick_at_hclk(void) {
    RCC_Clocks out = {0};

    const Board_Result_t result = board_clock_init(&out);

    TEST_ASSERT_EQUAL(BOARD_OK, result.status);
    TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)count);
    expect(0, EV_CLOCK_INIT, RCC, 0u, 0u);
    expect(1, EV_SYSTICK_INIT, SysTick, 180000000u, 0u);
    TEST_ASSERT_EQUAL_UINT32(180000000u, out.hclk_hz);
}

void test_clock_init_uses_the_nucleos_8_mhz_hse_for_180_mhz(void) {
    RCC_Clocks out = {0};

    (void)board_clock_init(&out);

    TEST_ASSERT_EQUAL_UINT32(BOARD_HSE_HZ, seen_rcc_config.hse_hz);
    TEST_ASSERT_EQUAL_UINT32(180u, seen_rcc_config.plln);
}

void test_clock_init_failure_is_reported_with_the_drivers_code_and_skips_systick(void) {
    RCC_Clocks out = {0};
    rcc_clock_result = RCC_CR_HSERDY_NOT_READY;

    const Board_Result_t result = board_clock_init(&out);

    TEST_ASSERT_EQUAL(BOARD_ERR_CLOCK, result.status);
    TEST_ASSERT_EQUAL_UINT32(RCC_CR_HSERDY_NOT_READY, result.code);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_EQUAL_UINT32(1u, (uint32_t)count);
}

void test_clock_init_systick_failure_is_its_own_status(void) {
    RCC_Clocks out = {0};
    systick_result = SYSTICK_ERR_ARG;

    const Board_Result_t result = board_clock_init(&out);

    TEST_ASSERT_EQUAL(BOARD_ERR_SYSTICK, result.status);
    TEST_ASSERT_EQUAL_UINT32(SYSTICK_ERR_ARG, result.code);
}

void test_clock_init_without_an_output_touches_nothing(void) {
    TEST_ASSERT_EQUAL(BOARD_ERR_CLOCK, board_clock_init(nullptr).status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);
}

/* ---- led and button ---- */

void test_led_init_is_pa5_as_a_slow_output(void) {
    TEST_ASSERT_EQUAL(BOARD_OK, board_led_init().status);

    TEST_ASSERT_EQUAL_UINT32(3u, (uint32_t)count);
    expect(0, EV_RCC_GPIOA, RCC, 0u, 0u);
    expect(1, EV_GPIO_OUTPUT, GPIOA, 5u, 0u);
    expect(2, EV_GPIO_SPEED, GPIOA, 5u, GPIO_SPEED_LOW);
}

void test_led_set_writes_pa5(void) {
    board_led_set(true);
    board_led_set(false);

    expect(0, EV_GPIO_WRITE, GPIOA, 5u, 1u);
    expect(1, EV_GPIO_WRITE, GPIOA, 5u, 0u);
}

void test_button_init_only_enables_the_gpioc_clock(void) {
    TEST_ASSERT_EQUAL(BOARD_OK, board_button_init().status);

    TEST_ASSERT_EQUAL_UINT32(1u, (uint32_t)count);
    expect(0, EV_RCC_GPIOC, RCC, 0u, 0u);
}

void test_button_is_pressed_when_pc13_is_low(void) {
    pin_is_low = true;
    TEST_ASSERT_TRUE(board_button_pressed());

    pin_is_low = false;
    TEST_ASSERT_FALSE(board_button_pressed());
}

/* ---- usart2 ---- */

void test_usart2_init_is_pa2_pa3_af7_then_the_uart_on_apb1_then_the_interrupt_line(void) {
    Uart_t uart;

    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_init(&uart, &clocks, 115200u).status);

    TEST_ASSERT_EQUAL_UINT32(7u, (uint32_t)count);
    expect(0, EV_RCC_USART2, RCC, 0u, 0u);
    expect(1, EV_RCC_GPIOA, RCC, 0u, 0u);
    expect(2, EV_GPIO_ALT, GPIOA, 2u, 7u);
    expect(3, EV_GPIO_ALT, GPIOA, 3u, 7u);
    expect(4, EV_GPIO_SPEED, GPIOA, 2u, GPIO_SPEED_LOW);
    expect(5, EV_UART_INIT, USART2, 115200u, 45000000u);
    expect(6, EV_NVIC_ENABLE, nullptr, (uint32_t)USART2_IRQn, 0u);
    TEST_ASSERT_EQUAL_PTR(&uart, seen_out);
}

void test_usart2_init_failure_carries_the_uart_status_and_leaves_the_interrupt_off(void) {
    Uart_t uart;
    uart_result = (Uart_Result_t){.status = UART_ERR_BRR};

    const Board_Result_t result = board_usart2_init(&uart, &clocks, 115200u);

    TEST_ASSERT_EQUAL(BOARD_ERR_USART2, result.status);
    TEST_ASSERT_EQUAL_UINT32(UART_ERR_BRR, result.code);
    TEST_ASSERT_NOT_EQUAL(EV_NVIC_ENABLE, calls[count - 1u].kind);
}

void test_usart2_init_with_null_arguments_touches_nothing(void) {
    Uart_t uart;

    TEST_ASSERT_EQUAL(BOARD_ERR_USART2, board_usart2_init(nullptr, &clocks, 115200u).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_USART2, board_usart2_init(&uart, nullptr, 115200u).status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);
}

/* ---- i2c1 ---- */

void test_i2c1_init_is_pb8_pb9_af4_open_drain_pulled_up_and_fast(void) {
    I2c_t bus;
    const I2C_Config config = I2C1_CONFIG_400Kz_FAST_MODE;

    TEST_ASSERT_EQUAL(BOARD_OK, board_i2c1_init(&bus, &clocks, &config).status);

    TEST_ASSERT_EQUAL_UINT32(11u, (uint32_t)count);
    expect(0, EV_RCC_GPIOB, RCC, 0u, 0u);
    expect(1, EV_GPIO_ALT, GPIOB, 8u, 4u);
    expect(2, EV_GPIO_ALT, GPIOB, 9u, 4u);
    expect(3, EV_GPIO_OTYPE, GPIOB, 8u, GPIO_OTYPE_OPEN_DRAIN);
    expect(4, EV_GPIO_OTYPE, GPIOB, 9u, GPIO_OTYPE_OPEN_DRAIN);
    expect(5, EV_GPIO_PULL, GPIOB, 8u, GPIO_PULL_UP);
    expect(6, EV_GPIO_PULL, GPIOB, 9u, GPIO_PULL_UP);
    expect(7, EV_GPIO_SPEED, GPIOB, 8u, GPIO_SPEED_HIGH);
    expect(8, EV_GPIO_SPEED, GPIOB, 9u, GPIO_SPEED_HIGH);
    expect(9, EV_RCC_I2C1, RCC, 0u, 0u);
    expect(10, EV_I2C_INIT, I2C1, 45000000u, 0u);
    TEST_ASSERT_EQUAL_PTR(&bus, seen_out);
    TEST_ASSERT_EQUAL_PTR(&config, seen_config);
}

void test_i2c1_init_switches_the_peripheral_clock_on_after_the_pins_are_set(void) {
    I2c_t bus;
    const I2C_Config config = I2C1_CONFIG_400Kz_FAST_MODE;

    (void)board_i2c1_init(&bus, &clocks, &config);

    size_t last_pin = 0u;
    size_t clock_on = 0u;
    for (size_t i = 0u; i < count; i++) {
        if (calls[i].kind == EV_GPIO_SPEED) { last_pin = i; }
        if (calls[i].kind == EV_RCC_I2C1) { clock_on = i; }
    }
    TEST_ASSERT_TRUE(clock_on > last_pin);
}

void test_i2c1_init_failure_carries_the_i2c_status(void) {
    I2c_t bus;
    const I2C_Config config = I2C1_CONFIG_400Kz_FAST_MODE;
    i2c_result = I2C_ERR_CONFIG;

    const Board_Result_t result = board_i2c1_init(&bus, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_I2C1, result.status);
    TEST_ASSERT_EQUAL_UINT32(I2C_ERR_CONFIG, result.code);
}

void test_i2c1_init_with_null_arguments_touches_nothing(void) {
    I2c_t bus;
    const I2C_Config config = I2C1_CONFIG_400Kz_FAST_MODE;

    TEST_ASSERT_EQUAL(BOARD_ERR_I2C1, board_i2c1_init(nullptr, &clocks, &config).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_I2C1, board_i2c1_init(&bus, nullptr, &config).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_I2C1, board_i2c1_init(&bus, &clocks, nullptr).status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);
}

/* ---- pwm (the servo) ---- */

void test_pwm_init_is_pa0_af1_on_tim2_channel_1_with_the_timer_clock(void) {
    Pwm_t pwm;
    const PWM_Config config = PWM_CONFIG_SERVO_50_HZ;

    TEST_ASSERT_EQUAL(BOARD_OK, board_pwm_init(&pwm, &clocks, &config).status);

    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)count);
    expect(0, EV_RCC_GPIOA, RCC, 0u, 0u);
    expect(1, EV_RCC_TIM2, RCC, 0u, 0u);
    expect(2, EV_GPIO_ALT, GPIOA, 0u, 1u);
    expect(3, EV_PWM_INIT, TIM2, 90000000u, 0u);            // APB1 is divided by 4, so its timers run at twice 45 MHz
    TEST_ASSERT_EQUAL_UINT8(1u, seen_channel);
    TEST_ASSERT_EQUAL_PTR(&pwm, seen_out);
    TEST_ASSERT_EQUAL_PTR(&config, seen_config);
}

void test_pwm_init_sets_the_clocks_and_the_pin_before_the_timer(void) {
    Pwm_t pwm;
    const PWM_Config config = PWM_CONFIG_SERVO_50_HZ;

    (void)board_pwm_init(&pwm, &clocks, &config);

    TEST_ASSERT_EQUAL_INT(EV_PWM_INIT, calls[count - 1u].kind);
}

void test_pwm_init_failure_carries_the_pwm_status(void) {
    Pwm_t pwm;
    const PWM_Config config = PWM_CONFIG_SERVO_50_HZ;
    pwm_result = PWM_ERR_NULL;

    const Board_Result_t result = board_pwm_init(&pwm, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_PWM, result.status);
    TEST_ASSERT_EQUAL_UINT32(PWM_ERR_NULL, result.code);
}

void test_pwm_init_with_a_clock_that_gives_no_timer_clock_touches_nothing(void) {
    Pwm_t pwm;
    const PWM_Config config = PWM_CONFIG_SERVO_50_HZ;
    clocks.hclk_hz = 0u;

    TEST_ASSERT_EQUAL(BOARD_ERR_PWM, board_pwm_init(&pwm, &clocks, &config).status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);
}

void test_pwm_init_with_null_arguments_touches_nothing(void) {
    Pwm_t pwm;
    const PWM_Config config = PWM_CONFIG_SERVO_50_HZ;

    TEST_ASSERT_EQUAL(BOARD_ERR_PWM, board_pwm_init(nullptr, &clocks, &config).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_PWM, board_pwm_init(&pwm, nullptr, &config).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_PWM, board_pwm_init(&pwm, &clocks, nullptr).status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);
}

/* ---- mco1 ---- */

void test_mco1_is_the_pll_divided_by_5_on_pa8(void) {
    board_mco1_enable();

    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)count);
    expect(0, EV_MCO1, RCC, RCC_MCO1_SRC_PLL, RCC_MCO1_DIV_5);
    expect(1, EV_RCC_GPIOA, RCC, 0u, 0u);
    expect(2, EV_GPIO_ALT, GPIOA, 8u, 0u);
    expect(3, EV_GPIO_SPEED, GPIOA, 8u, GPIO_SPEED_HIGH);
}

/* ---- a peripheral is given away once ---- */

#define HANDLE_SENTINEL 0xA5u

void test_usart2_second_init_is_taken_and_touches_nothing(void) {
    Uart_t first;
    Uart_t second;
    memset(&second, HANDLE_SENTINEL, sizeof second);
    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_init(&first, &clocks, 115200u).status);
    const size_t calls_after_first = count;

    const Board_Result_t result = board_usart2_init(&second, &clocks, 115200u);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, result.status);
    TEST_ASSERT_EQUAL_UINT32(BOARD_USART2, result.code);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)calls_after_first, (uint32_t)count);
    TEST_ASSERT_EQUAL_UINT8(HANDLE_SENTINEL, ((const uint8_t *)&second)[0]);
}

void test_usart2_can_be_taken_again_after_release(void) {
    Uart_t uart;
    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_init(&uart, &clocks, 115200u).status);

    board_usart2_release();

    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_init(&uart, &clocks, 115200u).status);
}

void test_usart2_failed_init_gives_the_claim_back(void) {
    Uart_t uart;
    uart_result = (Uart_Result_t){.status = UART_ERR_BRR};
    TEST_ASSERT_EQUAL(BOARD_ERR_USART2, board_usart2_init(&uart, &clocks, 115200u).status);

    uart_result = (Uart_Result_t){.status = UART_OK};

    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_init(&uart, &clocks, 115200u).status);
}

void test_usart2_bad_arguments_do_not_take_the_claim(void) {
    Uart_t uart;
    TEST_ASSERT_EQUAL(BOARD_ERR_USART2, board_usart2_init(nullptr, &clocks, 115200u).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_USART2, board_usart2_init(&uart, nullptr, 115200u).status);

    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_init(&uart, &clocks, 115200u).status);
}

void test_i2c1_second_init_is_taken_and_touches_nothing(void) {
    I2c_t first;
    I2c_t second;
    const I2C_Config config = I2C1_CONFIG_400Kz_FAST_MODE;
    memset(&second, HANDLE_SENTINEL, sizeof second);
    TEST_ASSERT_EQUAL(BOARD_OK, board_i2c1_init(&first, &clocks, &config).status);
    const size_t calls_after_first = count;

    const Board_Result_t result = board_i2c1_init(&second, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, result.status);
    TEST_ASSERT_EQUAL_UINT32(BOARD_I2C1, result.code);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)calls_after_first, (uint32_t)count);
    TEST_ASSERT_EQUAL_UINT8(HANDLE_SENTINEL, ((const uint8_t *)&second)[0]);
}

void test_i2c1_can_be_taken_again_after_release(void) {
    I2c_t bus;
    const I2C_Config config = I2C1_CONFIG_400Kz_FAST_MODE;
    TEST_ASSERT_EQUAL(BOARD_OK, board_i2c1_init(&bus, &clocks, &config).status);

    board_i2c1_release();

    TEST_ASSERT_EQUAL(BOARD_OK, board_i2c1_init(&bus, &clocks, &config).status);
}

void test_i2c1_failed_init_gives_the_claim_back(void) {
    I2c_t bus;
    const I2C_Config config = I2C1_CONFIG_400Kz_FAST_MODE;
    i2c_result = I2C_ERR_CONFIG;
    TEST_ASSERT_EQUAL(BOARD_ERR_I2C1, board_i2c1_init(&bus, &clocks, &config).status);

    i2c_result = I2C_OK;

    TEST_ASSERT_EQUAL(BOARD_OK, board_i2c1_init(&bus, &clocks, &config).status);
}

void test_i2c1_bad_arguments_do_not_take_the_claim(void) {
    I2c_t bus;
    const I2C_Config config = I2C1_CONFIG_400Kz_FAST_MODE;
    TEST_ASSERT_EQUAL(BOARD_ERR_I2C1, board_i2c1_init(nullptr, &clocks, &config).status);

    TEST_ASSERT_EQUAL(BOARD_OK, board_i2c1_init(&bus, &clocks, &config).status);
}

void test_pwm_second_init_is_taken_and_touches_nothing(void) {
    Pwm_t first;
    Pwm_t second;
    const PWM_Config config = PWM_CONFIG_SERVO_50_HZ;
    memset(&second, HANDLE_SENTINEL, sizeof second);
    TEST_ASSERT_EQUAL(BOARD_OK, board_pwm_init(&first, &clocks, &config).status);
    const size_t calls_after_first = count;

    const Board_Result_t result = board_pwm_init(&second, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, result.status);
    TEST_ASSERT_EQUAL_UINT32(BOARD_TIM2, result.code);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)calls_after_first, (uint32_t)count);
    TEST_ASSERT_EQUAL_UINT8(HANDLE_SENTINEL, ((const uint8_t *)&second)[0]);
}

void test_pwm_can_be_taken_again_after_release(void) {
    Pwm_t pwm;
    const PWM_Config config = PWM_CONFIG_SERVO_50_HZ;
    TEST_ASSERT_EQUAL(BOARD_OK, board_pwm_init(&pwm, &clocks, &config).status);

    board_pwm_release();

    TEST_ASSERT_EQUAL(BOARD_OK, board_pwm_init(&pwm, &clocks, &config).status);
}

void test_pwm_failed_init_gives_the_claim_back(void) {
    Pwm_t pwm;
    const PWM_Config config = PWM_CONFIG_SERVO_50_HZ;
    pwm_result = PWM_ERR_NULL;
    TEST_ASSERT_EQUAL(BOARD_ERR_PWM, board_pwm_init(&pwm, &clocks, &config).status);

    pwm_result = PWM_OK;

    TEST_ASSERT_EQUAL(BOARD_OK, board_pwm_init(&pwm, &clocks, &config).status);
}

void test_pwm_a_clock_with_no_timer_clock_does_not_take_the_claim(void) {
    Pwm_t pwm;
    const PWM_Config config = PWM_CONFIG_SERVO_50_HZ;
    clocks.hclk_hz = 0u;
    TEST_ASSERT_EQUAL(BOARD_ERR_PWM, board_pwm_init(&pwm, &clocks, &config).status);

    clocks.hclk_hz = 180000000u;

    TEST_ASSERT_EQUAL(BOARD_OK, board_pwm_init(&pwm, &clocks, &config).status);
}

void test_the_peripherals_are_taken_independently(void) {
    Uart_t uart;
    I2c_t bus;
    Pwm_t pwm;
    const I2C_Config i2c_config = I2C1_CONFIG_400Kz_FAST_MODE;
    const PWM_Config pwm_config = PWM_CONFIG_SERVO_50_HZ;

    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_init(&uart, &clocks, 115200u).status);
    TEST_ASSERT_EQUAL(BOARD_OK, board_i2c1_init(&bus, &clocks, &i2c_config).status);
    TEST_ASSERT_EQUAL(BOARD_OK, board_pwm_init(&pwm, &clocks, &pwm_config).status);
}

/* ---- dma1 streams ---- */

// Where each stream of DMA1 is and which NVIC line it has, from the reference manual: the streams
// are 0x18 apart from DMA1 + 0x10, the lines are 11..17 and then 47 for stream 7.
static const uintptr_t dma1_stream_address[8] = {
    0x40026010u, 0x40026028u, 0x40026040u, 0x40026058u, 0x40026070u, 0x40026088u, 0x400260A0u, 0x400260B8u,
};
static const uint32_t dma1_stream_irq[8] = {11u, 12u, 13u, 14u, 15u, 16u, 17u, 47u};

#define DMA1_ADDRESS 0x40026000u
#define TAKEN_STREAM_5 0x15u        // BOARD_DMA1_STREAM0 is 0x10

static Dma_Config dma_config(const uint32_t irq) {
    return (Dma_Config){
        .channel = 4u,
        .direction = DMA_DIR_PERIPHERAL_TO_MEMORY,
        .circular = true,
        .priority = DMA_PRIORITY_HIGH,
        .irq = irq,
    };
}

void test_dma1_stream_init_enables_the_clock_then_configures_the_stream_then_the_nvic_line(void) {
    Dma_t dma;
    const Dma_Config config = dma_config(DMA_IRQ_TRANSFER_COMPLETE);

    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&dma, 5u, &config).status);

    TEST_ASSERT_EQUAL_UINT32(3u, (uint32_t)count);
    expect(0, EV_RCC_DMA1, RCC, 0u, 0u);
    expect(1, EV_DMA_INIT, (const void *)0x40026088u, 5u, DMA_IRQ_TRANSFER_COMPLETE);
    expect(2, EV_NVIC_ENABLE, nullptr, 16u, 0u);
    TEST_ASSERT_EQUAL_UINT(DMA1_ADDRESS, (uintptr_t)seen_controller);
    TEST_ASSERT_EQUAL_PTR(&dma, seen_out);
    TEST_ASSERT_EQUAL_PTR(&config, seen_config);
}

void test_dma1_stream_init_maps_every_stream_to_its_registers_and_its_nvic_line(void) {
    const Dma_Config config = dma_config(DMA_IRQ_TRANSFER_COMPLETE);

    for (uint8_t stream = 0u; stream < 8u; stream++) {
        Dma_t dma;
        count = 0u;

        TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&dma, stream, &config).status);

        expect(1, EV_DMA_INIT, (const void *)dma1_stream_address[stream], stream, DMA_IRQ_TRANSFER_COMPLETE);
        expect(2, EV_NVIC_ENABLE, nullptr, dma1_stream_irq[stream], 0u);
    }
}

void test_dma1_stream_init_without_interrupts_leaves_the_nvic_line_alone(void) {
    Dma_t dma;
    const Dma_Config config = dma_config(0u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&dma, 5u, &config).status);

    TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)count);
    TEST_ASSERT_EQUAL_INT(EV_DMA_INIT, calls[1].kind);
}

void test_dma1_stream_init_failure_carries_the_dma_status_and_leaves_the_nvic_line_alone(void) {
    Dma_t dma;
    const Dma_Config config = dma_config(DMA_IRQ_TRANSFER_COMPLETE);
    dma_result = (Dma_Result_t){.status = DMA_ERR_CONFIG};

    const Board_Result_t result = board_dma1_stream_init(&dma, 5u, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_DMA, result.status);
    TEST_ASSERT_EQUAL_UINT32(DMA_ERR_CONFIG, result.code);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_EQUAL_INT(EV_DMA_INIT, calls[count - 1u].kind);
}

void test_dma1_stream_init_failure_gives_the_stream_back(void) {
    Dma_t dma;
    const Dma_Config config = dma_config(DMA_IRQ_TRANSFER_COMPLETE);
    dma_result = (Dma_Result_t){.status = DMA_ERR_BUSY};
    TEST_ASSERT_EQUAL(BOARD_ERR_DMA, board_dma1_stream_init(&dma, 5u, &config).status);

    dma_result = (Dma_Result_t){.status = DMA_OK};

    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&dma, 5u, &config).status);
}

void test_dma1_second_init_of_a_stream_is_taken_and_touches_nothing(void) {
    Dma_t first;
    Dma_t second;
    const Dma_Config config = dma_config(DMA_IRQ_TRANSFER_COMPLETE);
    memset(&second, HANDLE_SENTINEL, sizeof second);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&first, 5u, &config).status);
    const size_t calls_after_first = count;

    const Board_Result_t result = board_dma1_stream_init(&second, 5u, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, result.status);
    TEST_ASSERT_EQUAL_UINT32(TAKEN_STREAM_5, result.code);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)calls_after_first, (uint32_t)count);
    TEST_ASSERT_EQUAL_UINT8(HANDLE_SENTINEL, ((const uint8_t *)&second)[0]);
}

void test_dma1_streams_are_taken_independently(void) {
    Dma_t rx;
    Dma_t tx;
    Dma_t again;
    const Dma_Config config = dma_config(DMA_IRQ_TRANSFER_COMPLETE);

    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&rx, 5u, &config).status);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&tx, 6u, &config).status);

    const Board_Result_t taken_5 = board_dma1_stream_init(&again, 5u, &config);
    const Board_Result_t taken_6 = board_dma1_stream_init(&again, 6u, &config);
    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, taken_5.status);
    TEST_ASSERT_EQUAL_UINT32(0x15u, taken_5.code);
    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, taken_6.status);
    TEST_ASSERT_EQUAL_UINT32(0x16u, taken_6.code);
}

void test_dma1_stream_can_be_taken_again_after_release(void) {
    Dma_t dma;
    const Dma_Config config = dma_config(DMA_IRQ_TRANSFER_COMPLETE);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&dma, 5u, &config).status);

    board_dma1_stream_release(5u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&dma, 5u, &config).status);
}

void test_dma1_release_of_one_stream_leaves_the_others_taken(void) {
    Dma_t dma;
    const Dma_Config config = dma_config(DMA_IRQ_TRANSFER_COMPLETE);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&dma, 2u, &config).status);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&dma, 3u, &config).status);

    board_dma1_stream_release(2u);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, board_dma1_stream_init(&dma, 3u, &config).status);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&dma, 2u, &config).status);
}

void test_dma1_stream_init_with_bad_arguments_touches_nothing_and_takes_nothing(void) {
    Dma_t dma;
    const Dma_Config config = dma_config(DMA_IRQ_TRANSFER_COMPLETE);

    const Board_Result_t no_out = board_dma1_stream_init(nullptr, 5u, &config);
    TEST_ASSERT_EQUAL(BOARD_ERR_DMA, no_out.status);
    TEST_ASSERT_EQUAL_UINT32(0u, no_out.code);
    TEST_ASSERT_EQUAL(BOARD_ERR_DMA, board_dma1_stream_init(&dma, 5u, nullptr).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_DMA, board_dma1_stream_init(&dma, 8u, &config).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_DMA, board_dma1_stream_init(&dma, 255u, &config).status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);

    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&dma, 5u, &config).status);
}

void test_dma1_release_of_a_stream_out_of_range_changes_nothing(void) {
    Dma_t dma;
    const Dma_Config config = dma_config(DMA_IRQ_TRANSFER_COMPLETE);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&dma, 0u, &config).status);

    board_dma1_stream_release(8u);
    board_dma1_stream_release(255u);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, board_dma1_stream_init(&dma, 0u, &config).status);
}

/* ---- dma2 streams ---- */

// DMA2 is at 0x40026400 and its streams are 0x18 apart from there + 0x10; its lines are 56..60 and
// then 68..70 for streams 5..7 (RM0390)
static const uintptr_t dma2_stream_address[8] = {
    0x40026410u, 0x40026428u, 0x40026440u, 0x40026458u, 0x40026470u, 0x40026488u, 0x400264A0u, 0x400264B8u,
};
static const uint32_t dma2_stream_irq[8] = {56u, 57u, 58u, 59u, 60u, 68u, 69u, 70u};

#define DMA2_ADDRESS 0x40026400u

// the shape of what ADC1 asks for: stream 0, channel 0, 16-bit items
static Dma_Config adc_dma_config(const uint32_t irq) {
    return (Dma_Config){
        .channel = 0u,
        .direction = DMA_DIR_PERIPHERAL_TO_MEMORY,
        .circular = true,
        .priority = DMA_PRIORITY_HIGH,
        .irq = irq,
        .data_size = DMA_SIZE_16BIT,
    };
}

void test_dma2_stream_init_enables_the_dma2_clock_then_configures_the_stream_then_the_nvic_line(void) {
    Dma_t dma;
    const Dma_Config config = adc_dma_config(DMA_IRQ_HALF_TRANSFER | DMA_IRQ_TRANSFER_COMPLETE);

    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&dma, 0u, &config).status);

    TEST_ASSERT_EQUAL_UINT32(3u, (uint32_t)count);
    expect(0, EV_RCC_DMA2, RCC, 0u, 0u);
    expect(1, EV_DMA_INIT, (const void *)0x40026410u, 0u, DMA_IRQ_HALF_TRANSFER | DMA_IRQ_TRANSFER_COMPLETE);
    expect(2, EV_NVIC_ENABLE, nullptr, 56u, 0u);
    TEST_ASSERT_EQUAL_UINT(DMA2_ADDRESS, (uintptr_t)seen_controller);
    TEST_ASSERT_EQUAL_PTR(&dma, seen_out);
    TEST_ASSERT_EQUAL_PTR(&config, seen_config);
}

void test_dma2_stream_init_maps_every_stream_to_its_registers_and_its_nvic_line(void) {
    const Dma_Config config = adc_dma_config(DMA_IRQ_TRANSFER_COMPLETE);

    for (uint8_t stream = 0u; stream < 8u; stream++) {
        Dma_t dma;
        count = 0u;

        TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&dma, stream, &config).status);

        expect(1, EV_DMA_INIT, (const void *)dma2_stream_address[stream], stream, DMA_IRQ_TRANSFER_COMPLETE);
        expect(2, EV_NVIC_ENABLE, nullptr, dma2_stream_irq[stream], 0u);
    }
}

void test_dma2_stream_init_without_interrupts_leaves_the_nvic_line_alone(void) {
    Dma_t dma;
    const Dma_Config config = adc_dma_config(0u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&dma, 4u, &config).status);

    TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)count);
}

void test_dma2_stream_init_passes_the_item_size_on(void) {
    Dma_t dma;
    const Dma_Config config = adc_dma_config(0u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&dma, 0u, &config).status);

    TEST_ASSERT_EQUAL(DMA_SIZE_16BIT, ((const Dma_Config *)seen_config)->data_size);
}

void test_dma2_stream_init_failure_carries_the_dma_status_and_gives_the_stream_back(void) {
    Dma_t dma;
    const Dma_Config config = adc_dma_config(DMA_IRQ_TRANSFER_COMPLETE);
    dma_result = (Dma_Result_t){.status = DMA_ERR_CONFIG};

    const Board_Result_t result = board_dma2_stream_init(&dma, 0u, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_DMA, result.status);
    TEST_ASSERT_EQUAL_UINT32(DMA_ERR_CONFIG, result.code);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_EQUAL_INT(EV_DMA_INIT, calls[count - 1u].kind);         // no NVIC line

    dma_result = (Dma_Result_t){.status = DMA_OK};
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&dma, 0u, &config).status);
}

void test_dma2_second_init_of_a_stream_is_taken_with_a_dma2_code_and_touches_nothing(void) {
    Dma_t first;
    Dma_t second;
    const Dma_Config config = adc_dma_config(DMA_IRQ_TRANSFER_COMPLETE);
    memset(&second, HANDLE_SENTINEL, sizeof second);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&first, 4u, &config).status);
    const size_t calls_after_first = count;

    const Board_Result_t result = board_dma2_stream_init(&second, 4u, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, result.status);
    TEST_ASSERT_EQUAL_UINT32(0x24u, result.code);                       // BOARD_DMA2_STREAM0 is 0x20
    TEST_ASSERT_EQUAL_UINT32((uint32_t)calls_after_first, (uint32_t)count);
    TEST_ASSERT_EQUAL_UINT8(HANDLE_SENTINEL, ((const uint8_t *)&second)[0]);
}

void test_dma2_streams_are_taken_independently_of_each_other_and_of_dma1(void) {
    Dma_t a;
    Dma_t b;
    Dma_t c;
    const Dma_Config config = adc_dma_config(DMA_IRQ_TRANSFER_COMPLETE);

    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&a, 5u, &config).status);

    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&b, 5u, &config).status);    // same number, other controller
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&c, 0u, &config).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, board_dma2_stream_init(&c, 5u, &config).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, board_dma1_stream_init(&c, 5u, &config).status);
}

void test_dma2_releasing_a_stream_does_not_free_the_same_one_on_dma1(void) {
    Dma_t dma;
    const Dma_Config config = adc_dma_config(DMA_IRQ_TRANSFER_COMPLETE);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&dma, 5u, &config).status);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&dma, 5u, &config).status);

    board_dma2_stream_release(5u);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, board_dma1_stream_init(&dma, 5u, &config).status);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&dma, 5u, &config).status);
}

void test_dma2_stream_can_be_taken_again_after_release_and_the_others_stay_taken(void) {
    Dma_t dma;
    const Dma_Config config = adc_dma_config(DMA_IRQ_TRANSFER_COMPLETE);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&dma, 0u, &config).status);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&dma, 4u, &config).status);

    board_dma2_stream_release(0u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&dma, 0u, &config).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, board_dma2_stream_init(&dma, 4u, &config).status);
}

void test_dma2_stream_init_with_bad_arguments_touches_nothing_and_takes_nothing(void) {
    Dma_t dma;
    const Dma_Config config = adc_dma_config(DMA_IRQ_TRANSFER_COMPLETE);

    const Board_Result_t no_out = board_dma2_stream_init(nullptr, 0u, &config);
    TEST_ASSERT_EQUAL(BOARD_ERR_DMA, no_out.status);
    TEST_ASSERT_EQUAL_UINT32(0u, no_out.code);
    TEST_ASSERT_EQUAL(BOARD_ERR_DMA, board_dma2_stream_init(&dma, 0u, nullptr).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_DMA, board_dma2_stream_init(&dma, 8u, &config).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_DMA, board_dma2_stream_init(&dma, 255u, &config).status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);

    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&dma, 0u, &config).status);
}

void test_dma2_release_of_a_stream_out_of_range_changes_nothing(void) {
    Dma_t dma;
    const Dma_Config config = adc_dma_config(DMA_IRQ_TRANSFER_COMPLETE);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&dma, 0u, &config).status);

    board_dma2_stream_release(8u);
    board_dma2_stream_release(255u);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, board_dma2_stream_init(&dma, 0u, &config).status);
}

// the dma2 tests, run from main: keeps main under the size rule
static void run_dma2_tests(void) {
    RUN_TEST(test_dma2_stream_init_enables_the_dma2_clock_then_configures_the_stream_then_the_nvic_line);
    RUN_TEST(test_dma2_stream_init_maps_every_stream_to_its_registers_and_its_nvic_line);
    RUN_TEST(test_dma2_stream_init_without_interrupts_leaves_the_nvic_line_alone);
    RUN_TEST(test_dma2_stream_init_passes_the_item_size_on);
    RUN_TEST(test_dma2_stream_init_failure_carries_the_dma_status_and_gives_the_stream_back);
    RUN_TEST(test_dma2_second_init_of_a_stream_is_taken_with_a_dma2_code_and_touches_nothing);
    RUN_TEST(test_dma2_streams_are_taken_independently_of_each_other_and_of_dma1);
    RUN_TEST(test_dma2_releasing_a_stream_does_not_free_the_same_one_on_dma1);
    RUN_TEST(test_dma2_stream_can_be_taken_again_after_release_and_the_others_stay_taken);
    RUN_TEST(test_dma2_stream_init_with_bad_arguments_touches_nothing_and_takes_nothing);
    RUN_TEST(test_dma2_release_of_a_stream_out_of_range_changes_nothing);
}

/* ---- fail ---- */

void test_fail_enables_the_led_itself_and_blinks_the_code_on_pa5(void) {
    writes_before_leaving = 5u;                       // leave at the first write of the second round

    if (setjmp(leave) == 0) {
        board_fail(2u);
        TEST_FAIL_MESSAGE("board_fail returned");
    }

    expect(0, EV_RCC_GPIOA, RCC, 0u, 0u);
    expect(1, EV_GPIO_OUTPUT, GPIOA, 5u, 0u);
    expect(2, EV_GPIO_WRITE, GPIOA, 5u, 1u);
    expect(3, EV_GPIO_WRITE, GPIOA, 5u, 0u);
    expect(4, EV_GPIO_WRITE, GPIOA, 5u, 1u);
    expect(5, EV_GPIO_WRITE, GPIOA, 5u, 0u);
    expect(6, EV_GPIO_WRITE, GPIOA, 5u, 1u);          // the pause is over, the code starts again
    TEST_ASSERT_EQUAL_UINT32(7u, (uint32_t)count);
}

/* ---- usart2 on dma1: stream 5 is RX and stream 6 is TX, channel 4 (RM0390) ---- */

// bit 2 TEIE 0x4, bit 3 HTIE 0x8, bit 4 TCIE 0x10; stream 5 at 0x40026088, stream 6 at 0x400260A0
#define RX_IRQS_LITERAL 0x1Cu
#define TX_IRQS_LITERAL 0x14u

static Uart_t usart_handle;
static Uart_Dma_t pair;
static Dma_t rx_handle;
static Dma_t tx_handle;

static bool stream_is_free(const uint8_t stream) {
    Dma_t probe;
    const Dma_Config config = dma_config(0u);
    const Board_Result_t result = board_dma1_stream_init(&probe, stream, &config);

    if (result.status == BOARD_OK) {
        board_dma1_stream_release(stream);
        return true;
    }

    return false;
}

void test_usart2_dma_init_takes_stream_5_then_stream_6_then_pairs_them_with_the_uart(void) {
    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_dma_init(&pair, &usart_handle, &rx_handle, &tx_handle).status);

    TEST_ASSERT_EQUAL_UINT32(7u, (uint32_t)count);
    expect(0, EV_RCC_DMA1, RCC, 0u, 0u);
    expect(1, EV_DMA_INIT, (const void *)0x40026088u, 5u, RX_IRQS_LITERAL);
    expect(2, EV_NVIC_ENABLE, nullptr, 16u, 0u);
    expect(3, EV_RCC_DMA1, RCC, 0u, 0u);
    expect(4, EV_DMA_INIT, (const void *)0x400260A0u, 6u, TX_IRQS_LITERAL);
    expect(5, EV_NVIC_ENABLE, nullptr, 17u, 0u);
    expect(6, EV_UART_DMA_INIT, &pair, 1u, 1u);
    TEST_ASSERT_EQUAL_PTR(&usart_handle, seen_pair_uart);
    TEST_ASSERT_EQUAL_PTR(&rx_handle, seen_pair_rx);
    TEST_ASSERT_EQUAL_PTR(&tx_handle, seen_pair_tx);
}

void test_usart2_dma_init_sets_rx_up_as_circular_peripheral_to_memory_on_channel_4(void) {
    (void)board_usart2_dma_init(&pair, &usart_handle, &rx_handle, &tx_handle);

    const Dma_Config rx = seen_stream_config[5];
    TEST_ASSERT_EQUAL_UINT8(4u, rx.channel);
    TEST_ASSERT_EQUAL(DMA_DIR_PERIPHERAL_TO_MEMORY, rx.direction);
    TEST_ASSERT_TRUE(rx.circular);
    TEST_ASSERT_EQUAL(DMA_PRIORITY_HIGH, rx.priority);
}

void test_usart2_dma_init_sets_tx_up_as_normal_memory_to_peripheral_on_channel_4(void) {
    (void)board_usart2_dma_init(&pair, &usart_handle, &rx_handle, &tx_handle);

    const Dma_Config tx = seen_stream_config[6];
    TEST_ASSERT_EQUAL_UINT8(4u, tx.channel);
    TEST_ASSERT_EQUAL(DMA_DIR_MEMORY_TO_PERIPHERAL, tx.direction);
    TEST_ASSERT_FALSE(tx.circular);
    TEST_ASSERT_EQUAL(DMA_PRIORITY_MEDIUM, tx.priority);
}

void test_usart2_dma_init_with_only_rx_takes_only_stream_5(void) {
    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_dma_init(&pair, &usart_handle, &rx_handle, nullptr).status);

    expect(1, EV_DMA_INIT, (const void *)0x40026088u, 5u, RX_IRQS_LITERAL);
    expect(3, EV_UART_DMA_INIT, &pair, 1u, 0u);
    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)count);
    TEST_ASSERT_TRUE(stream_is_free(6u));
}

void test_usart2_dma_init_with_only_tx_takes_only_stream_6(void) {
    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_dma_init(&pair, &usart_handle, nullptr, &tx_handle).status);

    expect(1, EV_DMA_INIT, (const void *)0x400260A0u, 6u, TX_IRQS_LITERAL);
    expect(3, EV_UART_DMA_INIT, &pair, 0u, 1u);
    TEST_ASSERT_TRUE(stream_is_free(5u));
}

void test_usart2_dma_init_with_bad_arguments_touches_nothing_and_takes_nothing(void) {
    const Board_Result_t no_streams = board_usart2_dma_init(&pair, &usart_handle, nullptr, nullptr);

    TEST_ASSERT_EQUAL(BOARD_ERR_USART2_DMA, no_streams.status);
    TEST_ASSERT_EQUAL_UINT32(0u, no_streams.code);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, no_streams.line);
    TEST_ASSERT_EQUAL(BOARD_ERR_USART2_DMA, board_usart2_dma_init(nullptr, &usart_handle, &rx_handle, &tx_handle).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_USART2_DMA, board_usart2_dma_init(&pair, nullptr, &rx_handle, &tx_handle).status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);
    TEST_ASSERT_TRUE(stream_is_free(5u));
    TEST_ASSERT_TRUE(stream_is_free(6u));
}

void test_usart2_dma_init_when_stream_5_is_taken_says_which_and_goes_no_further(void) {
    Dma_t other;
    const Dma_Config config = dma_config(0u);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&other, 5u, &config).status);
    count = 0u;

    const Board_Result_t result = board_usart2_dma_init(&pair, &usart_handle, &rx_handle, &tx_handle);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, result.status);
    TEST_ASSERT_EQUAL_UINT32(BOARD_DMA1_STREAM5, result.code);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);
    TEST_ASSERT_TRUE(stream_is_free(6u));
}

void test_usart2_dma_init_when_stream_6_is_taken_gives_stream_5_back(void) {
    Dma_t other;
    const Dma_Config config = dma_config(0u);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&other, 6u, &config).status);

    const Board_Result_t result = board_usart2_dma_init(&pair, &usart_handle, &rx_handle, &tx_handle);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, result.status);
    TEST_ASSERT_EQUAL_UINT32(BOARD_DMA1_STREAM6, result.code);
    TEST_ASSERT_TRUE(stream_is_free(5u));
    TEST_ASSERT_FALSE(stream_is_free(6u));          // still the other owner's
}

void test_usart2_dma_init_failing_on_tx_does_not_give_back_a_stream_5_it_did_not_take(void) {
    Dma_t holder_5;
    Dma_t holder_6;
    const Dma_Config config = dma_config(0u);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&holder_5, 5u, &config).status);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&holder_6, 6u, &config).status);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, board_usart2_dma_init(&pair, &usart_handle, nullptr, &tx_handle).status);

    TEST_ASSERT_FALSE(stream_is_free(5u));
}

void test_usart2_dma_init_when_the_dma_refuses_carries_its_status_and_takes_nothing(void) {
    dma_result = (Dma_Result_t){.status = DMA_ERR_CONFIG};

    const Board_Result_t result = board_usart2_dma_init(&pair, &usart_handle, &rx_handle, &tx_handle);

    TEST_ASSERT_EQUAL(BOARD_ERR_DMA, result.status);
    TEST_ASSERT_EQUAL_UINT32(DMA_ERR_CONFIG, result.code);
    dma_result = (Dma_Result_t){.status = DMA_OK};          // the probe below goes through the same fake
    TEST_ASSERT_TRUE(stream_is_free(5u));
    TEST_ASSERT_TRUE(stream_is_free(6u));
}

void test_usart2_dma_init_when_the_pairing_fails_carries_its_status_and_gives_both_back(void) {
    uart_dma_result = (Uart_Dma_Result_t){.status = UART_DMA_ERR_CONFIG};

    const Board_Result_t result = board_usart2_dma_init(&pair, &usart_handle, &rx_handle, &tx_handle);

    TEST_ASSERT_EQUAL(BOARD_ERR_USART2_DMA, result.status);
    TEST_ASSERT_EQUAL_UINT32(UART_DMA_ERR_CONFIG, result.code);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_TRUE(stream_is_free(5u));
    TEST_ASSERT_TRUE(stream_is_free(6u));
}

void test_usart2_dma_init_twice_is_taken(void) {
    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_dma_init(&pair, &usart_handle, &rx_handle, &tx_handle).status);

    const Board_Result_t again = board_usart2_dma_init(&pair, &usart_handle, &rx_handle, &tx_handle);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, again.status);
    TEST_ASSERT_EQUAL_UINT32(BOARD_DMA1_STREAM5, again.code);
}

void test_usart2_dma_release_gives_back_the_streams_the_pair_holds(void) {
    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_dma_init(&pair, &usart_handle, &rx_handle, &tx_handle).status);
    pair = (Uart_Dma_t){.uart = &usart_handle, .rx = &rx_handle, .tx = &tx_handle};

    board_usart2_dma_release(&pair);

    TEST_ASSERT_TRUE(stream_is_free(5u));
    TEST_ASSERT_TRUE(stream_is_free(6u));
    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_dma_init(&pair, &usart_handle, &rx_handle, &tx_handle).status);
}

void test_usart2_dma_release_of_a_receive_only_pair_leaves_stream_6_alone(void) {
    Dma_t holder_6;
    const Dma_Config config = dma_config(0u);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma1_stream_init(&holder_6, 6u, &config).status);
    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_dma_init(&pair, &usart_handle, &rx_handle, nullptr).status);
    pair = (Uart_Dma_t){.uart = &usart_handle, .rx = &rx_handle};

    board_usart2_dma_release(&pair);

    TEST_ASSERT_TRUE(stream_is_free(5u));
    TEST_ASSERT_FALSE(stream_is_free(6u));
}

void test_usart2_dma_release_of_null_changes_nothing(void) {
    TEST_ASSERT_EQUAL(BOARD_OK, board_usart2_dma_init(&pair, &usart_handle, &rx_handle, &tx_handle).status);

    board_usart2_dma_release(nullptr);

    TEST_ASSERT_FALSE(stream_is_free(5u));
    TEST_ASSERT_FALSE(stream_is_free(6u));
}

// the usart2 on dma1 tests, run from main: keeps main under the size rule
static void run_usart2_dma_tests(void) {
    RUN_TEST(test_usart2_dma_init_takes_stream_5_then_stream_6_then_pairs_them_with_the_uart);
    RUN_TEST(test_usart2_dma_init_sets_rx_up_as_circular_peripheral_to_memory_on_channel_4);
    RUN_TEST(test_usart2_dma_init_sets_tx_up_as_normal_memory_to_peripheral_on_channel_4);
    RUN_TEST(test_usart2_dma_init_with_only_rx_takes_only_stream_5);
    RUN_TEST(test_usart2_dma_init_with_only_tx_takes_only_stream_6);
    RUN_TEST(test_usart2_dma_init_with_bad_arguments_touches_nothing_and_takes_nothing);
    RUN_TEST(test_usart2_dma_init_when_stream_5_is_taken_says_which_and_goes_no_further);
    RUN_TEST(test_usart2_dma_init_when_stream_6_is_taken_gives_stream_5_back);
    RUN_TEST(test_usart2_dma_init_failing_on_tx_does_not_give_back_a_stream_5_it_did_not_take);
    RUN_TEST(test_usart2_dma_init_when_the_dma_refuses_carries_its_status_and_takes_nothing);
    RUN_TEST(test_usart2_dma_init_when_the_pairing_fails_carries_its_status_and_gives_both_back);
    RUN_TEST(test_usart2_dma_init_twice_is_taken);
    RUN_TEST(test_usart2_dma_release_gives_back_the_streams_the_pair_holds);
    RUN_TEST(test_usart2_dma_release_of_a_receive_only_pair_leaves_stream_6_alone);
    RUN_TEST(test_usart2_dma_release_of_null_changes_nothing);
}

/* ---- adc1: the pins of the channels it is given, the divider, the sampling times ---- */

// the potentiometer of this Nucleo, as an application would ask for it: PA1, a high impedance source
static const Board_Adc_Channel pot_channel[] = {{.channel = 1u, .sample_time = ADC_SAMPLE_144_CYCLES}};

static Board_Adc1_Config adc1_config(const Board_Adc_Channel *channels, const uint8_t channel_count) {
    return (Board_Adc1_Config){
        .adc = {.resolution = ADC_RES_12BIT},
        .prescaler = ADC_PRESCALER_DIV4,
        .channels = channels,
        .channel_count = channel_count,
    };
}

void test_adc1_init_is_the_adc_clock_then_the_pin_then_the_divider_then_the_adc_then_the_sampling_times(void) {
    Adc_t adc;
    const Board_Adc1_Config config = adc1_config(pot_channel, 1u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc, &clocks, &config).status);

    TEST_ASSERT_EQUAL_UINT32(6u, (uint32_t)count);
    expect(0, EV_RCC_ADC1, RCC, 0u, 0u);
    expect(1, EV_RCC_GPIOA, RCC, 0u, 0u);
    expect(2, EV_GPIO_ANALOG, GPIOA, 1u, 0u);
    expect(3, EV_ADC_COMMON_INIT, ADC, ADC_PRESCALER_DIV4, 90000000u);
    expect(4, EV_ADC_INIT, ADC1, ADC_RES_12BIT, 90000000u);
    expect(5, EV_ADC_SAMPLE_TIME, ADC1, 1u, ADC_SAMPLE_144_CYCLES);
}

void test_adc1_init_passes_the_callers_resolution_divider_and_apb2_clock_on(void) {
    Adc_t adc;
    Board_Adc1_Config config = adc1_config(pot_channel, 1u);
    config.adc.resolution = ADC_RES_8BIT;
    config.prescaler = ADC_PRESCALER_DIV6;
    clocks.apb2_hz = 72000000u;

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc, &clocks, &config).status);

    expect(3, EV_ADC_COMMON_INIT, ADC, ADC_PRESCALER_DIV6, 72000000u);
    expect(4, EV_ADC_INIT, ADC1, ADC_RES_8BIT, 72000000u);
}

void test_adc1_init_hands_back_the_handle_for_adc1_and_the_shared_block(void) {
    Adc_t adc = {0};
    Board_Adc1_Config config = adc1_config(pot_channel, 1u);
    config.adc.resolution = ADC_RES_10BIT;

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc, &clocks, &config).status);

    TEST_ASSERT_EQUAL_PTR(ADC1, adc.regs);
    TEST_ASSERT_EQUAL_PTR(ADC, adc.common);
    TEST_ASSERT_EQUAL(ADC_RES_10BIT, adc.config.resolution);
}

// where each of the 16 pin channels is: IN0..IN7 PA0..PA7, IN8 and IN9 PB0 and PB1, IN10..IN15 PC0..PC5
void test_adc1_every_pin_channel_goes_to_its_port_and_pin(void) {
    GPIO_TypeDef *const port[16] = {GPIOA, GPIOA, GPIOA, GPIOA, GPIOA, GPIOA, GPIOA, GPIOA,
                                    GPIOB, GPIOB, GPIOC, GPIOC, GPIOC, GPIOC, GPIOC, GPIOC};
    const uint32_t pin[16] = {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 0u, 1u, 0u, 1u, 2u, 3u, 4u, 5u};
    const EV clock[16] = {EV_RCC_GPIOA, EV_RCC_GPIOA, EV_RCC_GPIOA, EV_RCC_GPIOA, EV_RCC_GPIOA, EV_RCC_GPIOA,
                          EV_RCC_GPIOA, EV_RCC_GPIOA, EV_RCC_GPIOB, EV_RCC_GPIOB, EV_RCC_GPIOC, EV_RCC_GPIOC,
                          EV_RCC_GPIOC, EV_RCC_GPIOC, EV_RCC_GPIOC, EV_RCC_GPIOC};

    for (uint8_t channel = 0u; channel < 16u; channel++) {
        Adc_t adc;
        const Board_Adc_Channel one[] = {{.channel = channel, .sample_time = ADC_SAMPLE_15_CYCLES}};
        const Board_Adc1_Config config = adc1_config(one, 1u);
        count = 0u;

        TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc, &clocks, &config).status);

        expect(1, clock[channel], RCC, 0u, 0u);
        expect(2, EV_GPIO_ANALOG, port[channel], pin[channel], 0u);
        expect(5, EV_ADC_SAMPLE_TIME, ADC1, channel, ADC_SAMPLE_15_CYCLES);
        board_adc1_release();
    }
}

void test_adc1_several_channels_get_their_pins_first_then_the_divider_then_their_own_sampling_times(void) {
    Adc_t adc;
    const Board_Adc_Channel channels[] = {
        {.channel = 1u, .sample_time = ADC_SAMPLE_144_CYCLES},
        {.channel = 8u, .sample_time = ADC_SAMPLE_15_CYCLES},
    };
    const Board_Adc1_Config config = adc1_config(channels, 2u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc, &clocks, &config).status);

    TEST_ASSERT_EQUAL_UINT32(9u, (uint32_t)count);
    expect(1, EV_RCC_GPIOA, RCC, 0u, 0u);
    expect(2, EV_GPIO_ANALOG, GPIOA, 1u, 0u);
    expect(3, EV_RCC_GPIOB, RCC, 0u, 0u);
    expect(4, EV_GPIO_ANALOG, GPIOB, 0u, 0u);
    expect(5, EV_ADC_COMMON_INIT, ADC, ADC_PRESCALER_DIV4, 90000000u);
    expect(6, EV_ADC_INIT, ADC1, ADC_RES_12BIT, 90000000u);
    expect(7, EV_ADC_SAMPLE_TIME, ADC1, 1u, ADC_SAMPLE_144_CYCLES);
    expect(8, EV_ADC_SAMPLE_TIME, ADC1, 8u, ADC_SAMPLE_15_CYCLES);
}

void test_adc1_internal_channels_have_no_pin_and_only_a_sampling_time(void) {
    Adc_t adc;
    const Board_Adc_Channel channels[] = {
        {.channel = 17u, .sample_time = ADC_SAMPLE_480_CYCLES},
        {.channel = 18u, .sample_time = ADC_SAMPLE_480_CYCLES},
    };
    const Board_Adc1_Config config = adc1_config(channels, 2u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc, &clocks, &config).status);

    TEST_ASSERT_EQUAL_UINT32(5u, (uint32_t)count);
    expect(0, EV_RCC_ADC1, RCC, 0u, 0u);
    expect(1, EV_ADC_COMMON_INIT, ADC, ADC_PRESCALER_DIV4, 90000000u);
    expect(2, EV_ADC_INIT, ADC1, ADC_RES_12BIT, 90000000u);
    expect(3, EV_ADC_SAMPLE_TIME, ADC1, 17u, ADC_SAMPLE_480_CYCLES);
    expect(4, EV_ADC_SAMPLE_TIME, ADC1, 18u, ADC_SAMPLE_480_CYCLES);
}

void test_adc1_with_no_channels_still_brings_the_adc_up(void) {
    Adc_t adc;
    const Board_Adc1_Config config = adc1_config(nullptr, 0u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc, &clocks, &config).status);

    TEST_ASSERT_EQUAL_UINT32(3u, (uint32_t)count);
    expect(0, EV_RCC_ADC1, RCC, 0u, 0u);
    expect(1, EV_ADC_COMMON_INIT, ADC, ADC_PRESCALER_DIV4, 90000000u);
    expect(2, EV_ADC_INIT, ADC1, ADC_RES_12BIT, 90000000u);
}

void test_adc1_init_with_a_channel_this_chip_does_not_have_touches_nothing_and_takes_nothing(void) {
    const uint8_t missing[] = {16u, 19u, 255u};

    for (size_t i = 0u; i < sizeof missing; i++) {
        Adc_t adc;
        const Board_Adc_Channel channels[] = {
            {.channel = 1u, .sample_time = ADC_SAMPLE_144_CYCLES},      // a good one first: not even its pin
            {.channel = missing[i], .sample_time = ADC_SAMPLE_3_CYCLES},
        };
        const Board_Adc1_Config config = adc1_config(channels, 2u);
        count = 0u;

        const Board_Result_t result = board_adc1_init(&adc, &clocks, &config);

        TEST_ASSERT_EQUAL(BOARD_ERR_ADC1, result.status);
        TEST_ASSERT_EQUAL_UINT32(ADC_ERR_CONFIG, result.code);
        TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
        TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);
    }

    Adc_t adc;
    const Board_Adc1_Config good = adc1_config(pot_channel, 1u);
    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc, &clocks, &good).status);
}

void test_adc1_init_with_a_count_but_no_channels_fails_with_code_0(void) {
    Adc_t adc;
    const Board_Adc1_Config config = adc1_config(nullptr, 2u);

    const Board_Result_t result = board_adc1_init(&adc, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_ADC1, result.status);
    TEST_ASSERT_EQUAL_UINT32(0u, result.code);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);
}

void test_adc1_init_with_null_arguments_touches_nothing_and_takes_nothing(void) {
    Adc_t adc;
    const Board_Adc1_Config config = adc1_config(pot_channel, 1u);

    const Board_Result_t no_out = board_adc1_init(nullptr, &clocks, &config);
    TEST_ASSERT_EQUAL(BOARD_ERR_ADC1, no_out.status);
    TEST_ASSERT_EQUAL_UINT32(0u, no_out.code);
    TEST_ASSERT_EQUAL(BOARD_ERR_ADC1, board_adc1_init(&adc, nullptr, &config).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_ADC1, board_adc1_init(&adc, &clocks, nullptr).status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc, &clocks, &config).status);
}

void test_adc1_init_when_the_divider_is_refused_carries_the_adc_status_and_goes_no_further(void) {
    Adc_t adc;
    const Board_Adc1_Config config = adc1_config(pot_channel, 1u);
    adc_common_result = (Adc_Result_t){.status = ADC_ERR_CONFIG, .code = 45000000u};

    const Board_Result_t result = board_adc1_init(&adc, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_ADC1, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC_ERR_CONFIG, result.code);
    TEST_ASSERT_EQUAL_INT(EV_ADC_COMMON_INIT, calls[count - 1u].kind);      // no adc_init after it
    adc_common_result = (Adc_Result_t){.status = ADC_OK};
    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc, &clocks, &config).status);
}

void test_adc1_init_when_the_adc_is_refused_carries_the_adc_status_and_sets_no_sampling_time(void) {
    Adc_t adc;
    memset(&adc, 0xA5, sizeof adc);
    Adc_t before = adc;
    const Board_Adc1_Config config = adc1_config(pot_channel, 1u);
    adc_init_result = (Adc_Result_t){.status = ADC_ERR_CONFIG};

    const Board_Result_t result = board_adc1_init(&adc, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_ADC1, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC_ERR_CONFIG, result.code);
    TEST_ASSERT_EQUAL_INT(EV_ADC_INIT, calls[count - 1u].kind);
    TEST_ASSERT_EQUAL_MEMORY(&before, &adc, sizeof adc);
    adc_init_result = (Adc_Result_t){.status = ADC_OK};
    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc, &clocks, &config).status);
}

// the driver refuses an internal channel's time under the datasheet minimum: board passes that on
void test_adc1_init_when_a_sampling_time_is_refused_fails_stops_there_leaves_the_output_alone_and_gives_adc1_back(void) {
    const Board_Adc_Channel channels[] = {
        {.channel = 1u, .sample_time = ADC_SAMPLE_144_CYCLES},
        {.channel = 17u, .sample_time = ADC_SAMPLE_144_CYCLES},     // 6.4 us at 22.5 MHz: too short
        {.channel = 18u, .sample_time = ADC_SAMPLE_480_CYCLES},
    };
    const Board_Adc1_Config config = adc1_config(channels, 3u);
    adc_sample_result = (Adc_Result_t){.status = ADC_ERR_CONFIG, .code = 225u};
    adc_sample_calls_before_failing = 1u;

    for (uint32_t failing = 0u; failing < 3u; failing++) {
        Adc_t adc;
        memset(&adc, 0xA5, sizeof adc);
        Adc_t before = adc;
        adc_sample_calls_before_failing = failing;
        adc_sample_calls = 0u;

        const Board_Result_t result = board_adc1_init(&adc, &clocks, &config);

        TEST_ASSERT_EQUAL(BOARD_ERR_ADC1, result.status);
        TEST_ASSERT_EQUAL_UINT32(ADC_ERR_CONFIG, result.code);
        TEST_ASSERT_EQUAL_UINT32(failing + 1u, adc_sample_calls);       // the ones after it were not tried
        TEST_ASSERT_EQUAL_MEMORY(&before, &adc, sizeof adc);
    }

    adc_sample_calls_before_failing = 0xFFFFFFFFu;
    Adc_t adc;
    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc, &clocks, &config).status);
}

void test_adc1_second_init_is_taken_and_touches_nothing(void) {
    Adc_t first;
    Adc_t second;
    const Board_Adc1_Config config = adc1_config(pot_channel, 1u);
    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&first, &clocks, &config).status);
    count = 0u;

    const Board_Result_t result = board_adc1_init(&second, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, result.status);
    TEST_ASSERT_EQUAL_UINT32(BOARD_ADC1, result.code);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);
}

void test_adc1_can_be_taken_again_after_release(void) {
    Adc_t adc;
    const Board_Adc1_Config config = adc1_config(pot_channel, 1u);
    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc, &clocks, &config).status);

    board_adc1_release();

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc, &clocks, &config).status);
}

// the adc1 tests, run from main: keeps main under the size rule
static void run_adc1_tests(void) {
    RUN_TEST(test_adc1_init_is_the_adc_clock_then_the_pin_then_the_divider_then_the_adc_then_the_sampling_times);
    RUN_TEST(test_adc1_init_passes_the_callers_resolution_divider_and_apb2_clock_on);
    RUN_TEST(test_adc1_init_hands_back_the_handle_for_adc1_and_the_shared_block);
    RUN_TEST(test_adc1_every_pin_channel_goes_to_its_port_and_pin);
    RUN_TEST(test_adc1_several_channels_get_their_pins_first_then_the_divider_then_their_own_sampling_times);
    RUN_TEST(test_adc1_internal_channels_have_no_pin_and_only_a_sampling_time);
    RUN_TEST(test_adc1_with_no_channels_still_brings_the_adc_up);
    RUN_TEST(test_adc1_init_with_a_channel_this_chip_does_not_have_touches_nothing_and_takes_nothing);
    RUN_TEST(test_adc1_init_with_a_count_but_no_channels_fails_with_code_0);
    RUN_TEST(test_adc1_init_with_null_arguments_touches_nothing_and_takes_nothing);
    RUN_TEST(test_adc1_init_when_the_divider_is_refused_carries_the_adc_status_and_goes_no_further);
    RUN_TEST(test_adc1_init_when_the_adc_is_refused_carries_the_adc_status_and_sets_no_sampling_time);
    RUN_TEST(test_adc1_init_when_a_sampling_time_is_refused_fails_stops_there_leaves_the_output_alone_and_gives_adc1_back);
    RUN_TEST(test_adc1_second_init_is_taken_and_touches_nothing);
    RUN_TEST(test_adc1_can_be_taken_again_after_release);
}



static bool stream_is_free_on_dma2(const uint8_t stream) {
    Dma_t probe;
    const Dma_Config config = dma_config(0u);

    if (board_dma2_stream_init(&probe, stream, &config).status == BOARD_OK) {
        board_dma2_stream_release(stream);
        return true;
    }

    return false;
}

/* ---- the adc2 scan: the mic path, ADC2 -> DMA2 stream 2, triggered by TIM8 ----
 * From the reference manual and the memory map: ADC2 is at 0x40012100 and the shared block at
 * 0x40012300, TIM8 at 0x40010400. DMA2 stream 2 is the third stream of the controller at 0x40026400:
 * 0x40026410 + 2 * 0x18 = 0x40026440, and its NVIC line is 58 (streams 0..4 are 56..60). The
 * stream interrupts are TEIE 0x4, HTIE 0x8 and TCIE 0x10: 0x1C. */

#define STREAM2_ADDRESS 0x40026440u
#define STREAM2_IRQ     58u
#define SCAN_IRQS       0x1Cu

static const Board_Adc_Channel mic_channel[] = {{.channel = 4u, .sample_time = ADC_SAMPLE_144_CYCLES}};
static Board_Adc2_Scan_t scan;

static Board_Adc2_Scan_Config adc2_config(const Board_Adc_Channel *channels, const uint8_t channel_count) {
    return (Board_Adc2_Scan_Config){
        .adc = {.resolution = ADC_RES_12BIT},
        .prescaler = ADC_PRESCALER_DIV4,
        .channels = channels,
        .channel_count = channel_count,
        .sample_rate_hz = 16000u,
    };
}

static bool happened(const EV kind) {

    for (size_t i = 0u; i < count; i++) {
        if (calls[i].kind == kind) {
            return true;
        }
    }

    return false;
}

// ADC2 and DMA2 stream 2 are both free again: a good init takes them, and answers OK only if it can
static void expect_the_scan_is_free_again(void) {
    Board_Adc2_Scan_t probe;
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);

    adc_verify_result = adc_sequence_result = adc_scan_result = (Adc_Result_t){.status = ADC_OK};
    adc_init_result = adc_sample_result = (Adc_Result_t){.status = ADC_OK};
    dma_result = (Dma_Result_t){.status = DMA_OK};
    timer_result = TIMER_TRIGGER_OK;
    adc_dma_result = (Adc_Dma_Result_t){.status = ADC_DMA_OK};

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&probe, &clocks, &config).status);
    board_adc2_scan_release();
}

void test_adc2_scan_init_is_the_clock_the_pin_the_divider_check_the_adc_the_sequence_the_stream_the_timer_then_the_pairing(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&scan, &clocks, &config).status);

    TEST_ASSERT_EQUAL_UINT32(14u, (uint32_t)count);
    expect(0, EV_RCC_ADC2, RCC, 0u, 0u);
    expect(1, EV_RCC_GPIOA, RCC, 0u, 0u);
    expect(2, EV_GPIO_ANALOG, GPIOA, 4u, 0u);
    expect(3, EV_ADC_VERIFY, ADC, ADC_PRESCALER_DIV4, 90000000u);
    expect(4, EV_ADC_INIT, ADC2, ADC_RES_12BIT, 90000000u);
    expect(5, EV_ADC_SAMPLE_TIME, ADC2, 4u, ADC_SAMPLE_144_CYCLES);
    expect(6, EV_ADC_SEQUENCE, ADC2, 1u, 0u);
    expect(7, EV_ADC_SCAN, ADC2, ADC_TRIGGER_TIM8_TRGO, 0u);
    expect(8, EV_RCC_DMA2, RCC, 0u, 0u);
    expect(9, EV_DMA_INIT, (const void *)STREAM2_ADDRESS, 2u, SCAN_IRQS);
    expect(10, EV_NVIC_ENABLE, nullptr, STREAM2_IRQ, 0u);
    expect(11, EV_RCC_TIM8, RCC, 0u, 0u);
    expect(12, EV_TIMER_INIT, TIM8, 180000000u, 16000u);
    expect(13, EV_ADC_DMA_INIT, &scan.pair, 0u, 0u);
}

void test_adc2_scan_init_addresses_are_the_ones_of_the_memory_map(void) {
    TEST_ASSERT_EQUAL_HEX32(0x40012100u, (uint32_t)(uintptr_t)ADC2);
    TEST_ASSERT_EQUAL_HEX32(0x40012300u, (uint32_t)(uintptr_t)ADC);
    TEST_ASSERT_EQUAL_HEX32(0x40010400u, (uint32_t)(uintptr_t)TIM8);
}

void test_adc2_scan_the_stream_is_circular_16_bit_peripheral_to_memory_on_channel_1(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&scan, &clocks, &config).status);

    const Dma_Config seen = seen_stream_config[2];
    TEST_ASSERT_EQUAL_UINT8(1u, seen.channel);
    TEST_ASSERT_EQUAL(DMA_DIR_PERIPHERAL_TO_MEMORY, seen.direction);
    TEST_ASSERT_TRUE(seen.circular);
    TEST_ASSERT_EQUAL(DMA_PRIORITY_HIGH, seen.priority);
    TEST_ASSERT_EQUAL(DMA_SIZE_16BIT, seen.data_size);
    TEST_ASSERT_EQUAL_HEX32(SCAN_IRQS, seen.irq);
}

void test_adc2_scan_several_channels_get_their_pins_in_order_and_the_sequence_is_in_that_order(void) {
    const Board_Adc_Channel channels[] = {
        {.channel = 4u, .sample_time = ADC_SAMPLE_56_CYCLES},
        {.channel = 8u, .sample_time = ADC_SAMPLE_144_CYCLES},
        {.channel = 10u, .sample_time = ADC_SAMPLE_480_CYCLES},
    };
    const Board_Adc2_Scan_Config config = adc2_config(channels, 3u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&scan, &clocks, &config).status);

    expect(1, EV_RCC_GPIOA, RCC, 0u, 0u);
    expect(2, EV_GPIO_ANALOG, GPIOA, 4u, 0u);
    expect(3, EV_RCC_GPIOB, RCC, 0u, 0u);
    expect(4, EV_GPIO_ANALOG, GPIOB, 0u, 0u);
    expect(5, EV_RCC_GPIOC, RCC, 0u, 0u);
    expect(6, EV_GPIO_ANALOG, GPIOC, 0u, 0u);
    expect(7, EV_ADC_VERIFY, ADC, ADC_PRESCALER_DIV4, 90000000u);
    expect(9, EV_ADC_SAMPLE_TIME, ADC2, 4u, ADC_SAMPLE_56_CYCLES);
    expect(10, EV_ADC_SAMPLE_TIME, ADC2, 8u, ADC_SAMPLE_144_CYCLES);
    expect(11, EV_ADC_SAMPLE_TIME, ADC2, 10u, ADC_SAMPLE_480_CYCLES);
    expect(12, EV_ADC_SEQUENCE, ADC2, 3u, 0u);
    TEST_ASSERT_EQUAL_UINT8(4u, seen_sequence[0]);
    TEST_ASSERT_EQUAL_UINT8(8u, seen_sequence[1]);
    TEST_ASSERT_EQUAL_UINT8(10u, seen_sequence[2]);
}

void test_adc2_scan_the_same_channel_may_repeat_in_the_sequence(void) {
    const Board_Adc_Channel channels[] = {
        {.channel = 4u, .sample_time = ADC_SAMPLE_56_CYCLES},
        {.channel = 1u, .sample_time = ADC_SAMPLE_144_CYCLES},
        {.channel = 4u, .sample_time = ADC_SAMPLE_56_CYCLES},
        {.channel = 1u, .sample_time = ADC_SAMPLE_144_CYCLES},
    };
    const Board_Adc2_Scan_Config config = adc2_config(channels, 4u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&scan, &clocks, &config).status);

    TEST_ASSERT_TRUE(happened(EV_ADC_SEQUENCE));
    TEST_ASSERT_EQUAL_UINT8(4u, seen_sequence[0]);
    TEST_ASSERT_EQUAL_UINT8(1u, seen_sequence[1]);
    TEST_ASSERT_EQUAL_UINT8(4u, seen_sequence[2]);
    TEST_ASSERT_EQUAL_UINT8(1u, seen_sequence[3]);
}

void test_adc2_scan_the_timer_gets_the_rate_asked_for(void) {
    Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    config.sample_rate_hz = 8000u;

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&scan, &clocks, &config).status);

    expect(12, EV_TIMER_INIT, TIM8, 180000000u, 8000u);
}

void test_adc2_scan_the_timer_clock_is_the_bus_clock_when_the_bus_is_not_divided(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    clocks.hclk_hz = 90000000u;                     // APB2 = HCLK: not divided, so the timers run at it

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&scan, &clocks, &config).status);

    expect(12, EV_TIMER_INIT, TIM8, 90000000u, 16000u);
}

void test_adc2_scan_init_hands_back_the_parts_and_a_pair_that_points_at_them(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&scan, &clocks, &config).status);

    TEST_ASSERT_EQUAL_PTR(ADC2, scan.adc.regs);
    TEST_ASSERT_EQUAL_PTR(ADC, scan.adc.common);
    TEST_ASSERT_EQUAL_PTR(TIM8, scan.timer.timer);
    TEST_ASSERT_EQUAL_UINT32(16000u, scan.timer.rate_hz);
    TEST_ASSERT_EQUAL_PTR(&scan.adc, scan.pair.adc);
    TEST_ASSERT_EQUAL_PTR(&scan.stream, scan.pair.stream);
    TEST_ASSERT_EQUAL_PTR(&scan.adc, seen_pair_adc);
    TEST_ASSERT_EQUAL_PTR(&scan.stream, seen_pair_stream);
    TEST_ASSERT_EQUAL(ADC_TRIGGER_TIM8_TRGO, seen_trigger);
}

void test_adc2_scan_init_does_not_set_the_shared_divider_and_does_not_touch_adc1(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&scan, &clocks, &config).status);

    TEST_ASSERT_FALSE(happened(EV_ADC_COMMON_INIT));
    TEST_ASSERT_FALSE(happened(EV_RCC_ADC1));
}

void test_adc2_scan_init_with_a_channel_that_is_not_a_pin_touches_nothing_and_takes_nothing(void) {
    const uint8_t bad[] = {16u, 17u, 18u, 19u};

    for (size_t i = 0u; i < sizeof bad; i++) {
        const Board_Adc_Channel channels[] = {
            {.channel = 4u, .sample_time = ADC_SAMPLE_144_CYCLES},
            {.channel = bad[i], .sample_time = ADC_SAMPLE_480_CYCLES},
        };
        const Board_Adc2_Scan_Config config = adc2_config(channels, 2u);
        count = 0u;

        const Board_Result_t result = board_adc2_scan_init(&scan, &clocks, &config);

        TEST_ASSERT_EQUAL(BOARD_ERR_ADC2, result.status);
        TEST_ASSERT_EQUAL_UINT32(ADC_ERR_CONFIG, result.code);
        TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);
    }

    expect_the_scan_is_free_again();
}

void test_adc2_scan_init_with_no_channels_or_more_than_16_touches_nothing_and_takes_nothing(void) {
    Board_Adc_Channel many[17];

    for (size_t i = 0u; i < 17u; i++) {
        many[i] = (Board_Adc_Channel){.channel = 4u, .sample_time = ADC_SAMPLE_144_CYCLES};
    }

    const Board_Adc2_Scan_Config none = adc2_config(mic_channel, 0u);
    const Board_Adc2_Scan_Config too_many = adc2_config(many, 17u);

    TEST_ASSERT_EQUAL(BOARD_ERR_ADC2, board_adc2_scan_init(&scan, &clocks, &none).status);
    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, board_adc2_scan_init(&scan, &clocks, &none).code);
    const Board_Result_t result = board_adc2_scan_init(&scan, &clocks, &too_many);
    TEST_ASSERT_EQUAL(BOARD_ERR_ADC2, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC_ERR_CONFIG, result.code);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);

    expect_the_scan_is_free_again();
}

void test_adc2_scan_init_with_sixteen_channels_is_fine(void) {
    Board_Adc_Channel sixteen[16];

    for (size_t i = 0u; i < 16u; i++) {
        sixteen[i] = (Board_Adc_Channel){.channel = (uint8_t)i, .sample_time = ADC_SAMPLE_144_CYCLES};
    }

    const Board_Adc2_Scan_Config config = adc2_config(sixteen, 16u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&scan, &clocks, &config).status);
    TEST_ASSERT_EQUAL_UINT8(15u, seen_sequence[15]);
}

void test_adc2_scan_init_with_null_arguments_touches_nothing_and_takes_nothing(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    const Board_Adc2_Scan_Config no_channels = adc2_config(nullptr, 1u);

    TEST_ASSERT_EQUAL(BOARD_ERR_ADC2, board_adc2_scan_init(nullptr, &clocks, &config).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_ADC2, board_adc2_scan_init(&scan, nullptr, &config).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_ADC2, board_adc2_scan_init(&scan, &clocks, nullptr).status);
    const Board_Result_t result = board_adc2_scan_init(&scan, &clocks, &no_channels);
    TEST_ASSERT_EQUAL(BOARD_ERR_ADC2, result.status);
    TEST_ASSERT_EQUAL_UINT32(0u, result.code);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);

    expect_the_scan_is_free_again();
}

void test_adc2_scan_second_init_is_taken_and_touches_nothing(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&scan, &clocks, &config).status);
    count = 0u;

    const Board_Result_t result = board_adc2_scan_init(&scan, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, result.status);
    TEST_ASSERT_EQUAL_UINT32(BOARD_ADC2, result.code);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)count);
}

void test_adc2_scan_can_be_taken_again_after_release_and_gives_the_stream_back_too(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&scan, &clocks, &config).status);

    board_adc2_scan_release();

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&scan, &clocks, &config).status);
}

void test_adc2_scan_while_the_stream_is_held_by_someone_else_is_taken_with_the_stream_as_code(void) {
    Dma_t other;
    const Dma_Config other_config = dma_config(0u);
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&other, 2u, &other_config).status);
    count = 0u;

    const Board_Result_t result = board_adc2_scan_init(&scan, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, result.status);
    TEST_ASSERT_EQUAL_UINT32(BOARD_DMA2_STREAM2, result.code);
    TEST_ASSERT_FALSE(happened(EV_RCC_TIM8));
    TEST_ASSERT_FALSE(happened(EV_TIMER_INIT));
    TEST_ASSERT_FALSE(happened(EV_ADC_DMA_INIT));

    board_dma2_stream_release(2u);                  // ADC2 itself was given back by the failed init
    expect_the_scan_is_free_again();
}

void test_adc2_scan_when_the_divider_is_not_what_was_asked_carries_the_adc_status_and_goes_no_further(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    adc_verify_result = (Adc_Result_t){.status = ADC_ERR_CONFIG};

    const Board_Result_t result = board_adc2_scan_init(&scan, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_ADC2, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC_ERR_CONFIG, result.code);
    TEST_ASSERT_FALSE(happened(EV_ADC_INIT));
    TEST_ASSERT_FALSE(happened(EV_DMA_INIT));
    expect_the_scan_is_free_again();
}

void test_adc2_scan_when_the_adc_is_refused_carries_the_adc_status_and_sets_no_sampling_time(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    adc_init_result = (Adc_Result_t){.status = ADC_ERR_CONFIG};

    const Board_Result_t result = board_adc2_scan_init(&scan, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_ADC2, result.status);
    TEST_ASSERT_FALSE(happened(EV_ADC_SAMPLE_TIME));
    TEST_ASSERT_FALSE(happened(EV_DMA_INIT));
    expect_the_scan_is_free_again();
}

void test_adc2_scan_when_a_sampling_time_is_refused_stops_there(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    adc_sample_result = (Adc_Result_t){.status = ADC_ERR_CONFIG};
    adc_sample_calls_before_failing = 0u;

    const Board_Result_t result = board_adc2_scan_init(&scan, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_ADC2, result.status);
    TEST_ASSERT_FALSE(happened(EV_ADC_SEQUENCE));
    expect_the_scan_is_free_again();
}

void test_adc2_scan_when_the_sequence_is_refused_goes_no_further(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    adc_sequence_result = (Adc_Result_t){.status = ADC_ERR_CONFIG};

    const Board_Result_t result = board_adc2_scan_init(&scan, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_ADC2, result.status);
    TEST_ASSERT_FALSE(happened(EV_ADC_SCAN));
    expect_the_scan_is_free_again();
}

void test_adc2_scan_when_the_scan_mode_is_refused_takes_no_stream(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    adc_scan_result = (Adc_Result_t){.status = ADC_ERR_CONFIG};

    const Board_Result_t result = board_adc2_scan_init(&scan, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_ADC2, result.status);
    TEST_ASSERT_FALSE(happened(EV_DMA_INIT));
    TEST_ASSERT_FALSE(happened(EV_RCC_DMA2));
    expect_the_scan_is_free_again();
}

void test_adc2_scan_when_the_dma_refuses_carries_its_status_and_takes_no_timer(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    dma_result = (Dma_Result_t){.status = DMA_ERR_CONFIG};

    const Board_Result_t result = board_adc2_scan_init(&scan, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_DMA, result.status);
    TEST_ASSERT_EQUAL_UINT32(DMA_ERR_CONFIG, result.code);
    TEST_ASSERT_FALSE(happened(EV_RCC_TIM8));
    TEST_ASSERT_FALSE(happened(EV_TIMER_INIT));
    expect_the_scan_is_free_again();
}

void test_adc2_scan_when_the_timer_refuses_the_rate_gives_back_adc2_and_the_stream(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    timer_result = TIMER_TRIGGER_ERR_RATE;

    const Board_Result_t result = board_adc2_scan_init(&scan, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_TIMER, result.status);
    TEST_ASSERT_EQUAL_UINT32(TIMER_TRIGGER_ERR_RATE, result.code);
    TEST_ASSERT_FALSE(happened(EV_ADC_DMA_INIT));
    TEST_ASSERT_TRUE(stream_is_free_on_dma2(2u));
    expect_the_scan_is_free_again();
}

void test_adc2_scan_when_the_pairing_is_refused_gives_back_adc2_and_the_stream(void) {
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    adc_dma_result = (Adc_Dma_Result_t){.status = ADC_DMA_ERR_CONFIG};

    const Board_Result_t result = board_adc2_scan_init(&scan, &clocks, &config);

    TEST_ASSERT_EQUAL(BOARD_ERR_ADC_DMA, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC_DMA_ERR_CONFIG, result.code);
    TEST_ASSERT_TRUE(stream_is_free_on_dma2(2u));
    expect_the_scan_is_free_again();
}

void test_adc2_scan_is_taken_independently_of_adc1_and_of_the_other_dma2_streams(void) {
    Adc_t adc1;
    Dma_t stream0;
    const Board_Adc1_Config adc1_cfg = adc1_config(pot_channel, 1u);
    const Dma_Config dma_cfg = dma_config(0u);
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc1, &clocks, &adc1_cfg).status);
    TEST_ASSERT_EQUAL(BOARD_OK, board_dma2_stream_init(&stream0, 0u, &dma_cfg).status);

    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&scan, &clocks, &config).status);
    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, board_adc1_init(&adc1, &clocks, &adc1_cfg).status);   // still held
    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, board_dma2_stream_init(&stream0, 0u, &dma_cfg).status);
}

void test_adc2_scan_release_leaves_adc1_alone(void) {
    Adc_t adc1;
    const Board_Adc1_Config adc1_cfg = adc1_config(pot_channel, 1u);
    const Board_Adc2_Scan_Config config = adc2_config(mic_channel, 1u);
    TEST_ASSERT_EQUAL(BOARD_OK, board_adc1_init(&adc1, &clocks, &adc1_cfg).status);
    TEST_ASSERT_EQUAL(BOARD_OK, board_adc2_scan_init(&scan, &clocks, &config).status);

    board_adc2_scan_release();

    TEST_ASSERT_EQUAL(BOARD_ERR_TAKEN, board_adc1_init(&adc1, &clocks, &adc1_cfg).status);
}

// the adc2 scan tests, run from main: keeps main under the size rule
static void run_adc2_scan_tests(void) {
    RUN_TEST(test_adc2_scan_init_is_the_clock_the_pin_the_divider_check_the_adc_the_sequence_the_stream_the_timer_then_the_pairing);
    RUN_TEST(test_adc2_scan_init_addresses_are_the_ones_of_the_memory_map);
    RUN_TEST(test_adc2_scan_the_stream_is_circular_16_bit_peripheral_to_memory_on_channel_1);
    RUN_TEST(test_adc2_scan_several_channels_get_their_pins_in_order_and_the_sequence_is_in_that_order);
    RUN_TEST(test_adc2_scan_the_same_channel_may_repeat_in_the_sequence);
    RUN_TEST(test_adc2_scan_the_timer_gets_the_rate_asked_for);
    RUN_TEST(test_adc2_scan_the_timer_clock_is_the_bus_clock_when_the_bus_is_not_divided);
    RUN_TEST(test_adc2_scan_init_hands_back_the_parts_and_a_pair_that_points_at_them);
    RUN_TEST(test_adc2_scan_init_does_not_set_the_shared_divider_and_does_not_touch_adc1);
    RUN_TEST(test_adc2_scan_init_with_a_channel_that_is_not_a_pin_touches_nothing_and_takes_nothing);
    RUN_TEST(test_adc2_scan_init_with_no_channels_or_more_than_16_touches_nothing_and_takes_nothing);
    RUN_TEST(test_adc2_scan_init_with_sixteen_channels_is_fine);
    RUN_TEST(test_adc2_scan_init_with_null_arguments_touches_nothing_and_takes_nothing);
    RUN_TEST(test_adc2_scan_second_init_is_taken_and_touches_nothing);
    RUN_TEST(test_adc2_scan_can_be_taken_again_after_release_and_gives_the_stream_back_too);
    RUN_TEST(test_adc2_scan_while_the_stream_is_held_by_someone_else_is_taken_with_the_stream_as_code);
    RUN_TEST(test_adc2_scan_when_the_divider_is_not_what_was_asked_carries_the_adc_status_and_goes_no_further);
    RUN_TEST(test_adc2_scan_when_the_adc_is_refused_carries_the_adc_status_and_sets_no_sampling_time);
    RUN_TEST(test_adc2_scan_when_a_sampling_time_is_refused_stops_there);
    RUN_TEST(test_adc2_scan_when_the_sequence_is_refused_goes_no_further);
    RUN_TEST(test_adc2_scan_when_the_scan_mode_is_refused_takes_no_stream);
    RUN_TEST(test_adc2_scan_when_the_dma_refuses_carries_its_status_and_takes_no_timer);
    RUN_TEST(test_adc2_scan_when_the_timer_refuses_the_rate_gives_back_adc2_and_the_stream);
    RUN_TEST(test_adc2_scan_when_the_pairing_is_refused_gives_back_adc2_and_the_stream);
    RUN_TEST(test_adc2_scan_is_taken_independently_of_adc1_and_of_the_other_dma2_streams);
    RUN_TEST(test_adc2_scan_release_leaves_adc1_alone);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_clock_init_starts_the_180_mhz_clock_and_then_systick_at_hclk);
    RUN_TEST(test_clock_init_uses_the_nucleos_8_mhz_hse_for_180_mhz);
    RUN_TEST(test_clock_init_failure_is_reported_with_the_drivers_code_and_skips_systick);
    RUN_TEST(test_clock_init_systick_failure_is_its_own_status);
    RUN_TEST(test_clock_init_without_an_output_touches_nothing);
    RUN_TEST(test_led_init_is_pa5_as_a_slow_output);
    RUN_TEST(test_led_set_writes_pa5);
    RUN_TEST(test_button_init_only_enables_the_gpioc_clock);
    RUN_TEST(test_button_is_pressed_when_pc13_is_low);
    RUN_TEST(test_usart2_init_is_pa2_pa3_af7_then_the_uart_on_apb1_then_the_interrupt_line);
    RUN_TEST(test_usart2_init_failure_carries_the_uart_status_and_leaves_the_interrupt_off);
    RUN_TEST(test_usart2_init_with_null_arguments_touches_nothing);
    RUN_TEST(test_i2c1_init_is_pb8_pb9_af4_open_drain_pulled_up_and_fast);
    RUN_TEST(test_i2c1_init_switches_the_peripheral_clock_on_after_the_pins_are_set);
    RUN_TEST(test_i2c1_init_failure_carries_the_i2c_status);
    RUN_TEST(test_i2c1_init_with_null_arguments_touches_nothing);
    RUN_TEST(test_pwm_init_is_pa0_af1_on_tim2_channel_1_with_the_timer_clock);
    RUN_TEST(test_pwm_init_sets_the_clocks_and_the_pin_before_the_timer);
    RUN_TEST(test_pwm_init_failure_carries_the_pwm_status);
    RUN_TEST(test_pwm_init_with_a_clock_that_gives_no_timer_clock_touches_nothing);
    RUN_TEST(test_pwm_init_with_null_arguments_touches_nothing);
    RUN_TEST(test_mco1_is_the_pll_divided_by_5_on_pa8);
    RUN_TEST(test_usart2_second_init_is_taken_and_touches_nothing);
    RUN_TEST(test_usart2_can_be_taken_again_after_release);
    RUN_TEST(test_usart2_failed_init_gives_the_claim_back);
    RUN_TEST(test_usart2_bad_arguments_do_not_take_the_claim);
    RUN_TEST(test_i2c1_second_init_is_taken_and_touches_nothing);
    RUN_TEST(test_i2c1_can_be_taken_again_after_release);
    RUN_TEST(test_i2c1_failed_init_gives_the_claim_back);
    RUN_TEST(test_i2c1_bad_arguments_do_not_take_the_claim);
    RUN_TEST(test_pwm_second_init_is_taken_and_touches_nothing);
    RUN_TEST(test_pwm_can_be_taken_again_after_release);
    RUN_TEST(test_pwm_failed_init_gives_the_claim_back);
    RUN_TEST(test_pwm_a_clock_with_no_timer_clock_does_not_take_the_claim);
    RUN_TEST(test_the_peripherals_are_taken_independently);
    RUN_TEST(test_dma1_stream_init_enables_the_clock_then_configures_the_stream_then_the_nvic_line);
    RUN_TEST(test_dma1_stream_init_maps_every_stream_to_its_registers_and_its_nvic_line);
    RUN_TEST(test_dma1_stream_init_without_interrupts_leaves_the_nvic_line_alone);
    RUN_TEST(test_dma1_stream_init_failure_carries_the_dma_status_and_leaves_the_nvic_line_alone);
    RUN_TEST(test_dma1_stream_init_failure_gives_the_stream_back);
    RUN_TEST(test_dma1_second_init_of_a_stream_is_taken_and_touches_nothing);
    RUN_TEST(test_dma1_streams_are_taken_independently);
    RUN_TEST(test_dma1_stream_can_be_taken_again_after_release);
    RUN_TEST(test_dma1_release_of_one_stream_leaves_the_others_taken);
    RUN_TEST(test_dma1_stream_init_with_bad_arguments_touches_nothing_and_takes_nothing);
    RUN_TEST(test_dma1_release_of_a_stream_out_of_range_changes_nothing);
    RUN_TEST(test_fail_enables_the_led_itself_and_blinks_the_code_on_pa5);
    run_usart2_dma_tests();
    run_adc1_tests();
    run_dma2_tests();
    run_adc2_scan_tests();

    return UNITY_END();
}
