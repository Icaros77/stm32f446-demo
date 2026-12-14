add_library(board STATIC
        board_clock.c
        board_led.c
        board_button.c
        board_usart2.c
        board_i2c1.c
        board_pwm.c
        board_dma.c
        board_dma1.c
        board_dma2.c
        board_usart2_dma.c
        board_adc.c
        board_adc1.c
        board_adc2_scan.c
        board_mco1.c
        board_fail.c)
target_include_directories(board PUBLIC include)
target_link_libraries(board PUBLIC rcc i2c uart pwm dma uart_dma adc adc_dma timer_trigger regs PRIVATE mcu gpio systick common)