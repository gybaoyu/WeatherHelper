/*
 * board_io.c - E53-2 板 IO：按键 / LED / 电机 / 红外
 */
#include "board_io.h"

#include "iot_gpio.h"
#include "iot_pwm.h"
#include "hi_io.h"

#define PIN_KEY      HI_IO_NAME_GPIO_5
#define PIN_LED      HI_IO_NAME_GPIO_6
#define PIN_MOTOR    HI_IO_NAME_GPIO_2
#define PIN_IR       HI_IO_NAME_GPIO_7

/* 电机 PWM：GPIO02 = PWM2；占空比越小越慢（1~99），频率需 >= 2442Hz */
#define MOTOR_PWM_PORT   2
#define MOTOR_PWM_FREQ   5000
#define MOTOR_PWM_DUTY   25

void board_io_init(void)
{
    /* 按键：输入 + 上拉（板载 1k 上拉，内部上拉冗余） */
    IoTGpioInit(PIN_KEY);
    hi_io_set_func(PIN_KEY, HI_IO_FUNC_GPIO_5_GPIO);
    hi_io_set_pull(PIN_KEY, HI_IO_PULL_UP);
    IoTGpioSetDir(PIN_KEY, IOT_GPIO_DIR_IN);

    /* LED：输出，默认灭 */
    IoTGpioInit(PIN_LED);
    hi_io_set_func(PIN_LED, HI_IO_FUNC_GPIO_6_GPIO);
    IoTGpioSetDir(PIN_LED, IOT_GPIO_DIR_OUT);
    IoTGpioSetOutputVal(PIN_LED, 0);

    /* 电机：GPIO02 复用为 PWM2，默认停 */
    IoTGpioInit(PIN_MOTOR);
    hi_io_set_func(PIN_MOTOR, HI_IO_FUNC_GPIO_2_PWM2_OUT);
    IoTGpioSetDir(PIN_MOTOR, IOT_GPIO_DIR_OUT);
    IoTGpioSetOutputVal(PIN_MOTOR, 0);
    (void)IoTPwmInit(MOTOR_PWM_PORT);

    /* 红外：输入（模块自己驱动电平） */
    IoTGpioInit(PIN_IR);
    hi_io_set_func(PIN_IR, HI_IO_FUNC_GPIO_7_GPIO);
    hi_io_set_pull(PIN_IR, HI_IO_PULL_NONE);
    IoTGpioSetDir(PIN_IR, IOT_GPIO_DIR_IN);
}

int board_button_down(void)
{
    IotGpioValue v = IOT_GPIO_VALUE1;

    IoTGpioGetInputVal(PIN_KEY, &v);
    return (v == IOT_GPIO_VALUE0) ? 1 : 0;
}

int board_button_pressed(void)
{
    static int low_count = 0;
    static int armed = 1;
    int down = board_button_down();

    if (down) {
        if (low_count < 3) {
            low_count++;
        }
        if (low_count >= 3 && armed) {
            armed = 0;
            return 1;
        }
    } else {
        low_count = 0;
        armed = 1;
    }
    return 0;
}

int board_ir_detected(void)
{
    IotGpioValue v = IOT_GPIO_VALUE0;

    IoTGpioGetInputVal(PIN_IR, &v);
    return (v == IOT_GPIO_VALUE1) ? 1 : 0;
}

void board_led_set(int on)
{
    IoTGpioSetOutputVal(PIN_LED, on ? 1 : 0);
}

void board_motor_set(int on)
{
    if (on) {
        (void)IoTPwmStart(MOTOR_PWM_PORT, MOTOR_PWM_DUTY, MOTOR_PWM_FREQ);
    } else {
        (void)IoTPwmStop(MOTOR_PWM_PORT);
    }
}
