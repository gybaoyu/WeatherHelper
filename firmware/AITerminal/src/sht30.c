/*
 * sht30.c - SHT30 温湿度采集（带诊断与兜底）
 *
 * 参考 temp_humi_demo：I2C0、GPIO13=SDA、GPIO14=SCL、0x44、
 * 0x2236 周期测量、0xE000 取数、读 6 字节。
 *   - CRC 校验通过才采信（参考代码里判断写反了）
 *   - 周期模式读失败时自动尝试单次测量 0x240B
 */
#include "sht30.h"

#include <stdio.h>
#include <string.h>

#include "cmsis_os2.h"
#include "iot_gpio.h"
#include "iot_i2c.h"
#include "iot_i2c_ex.h"
#include "hi_io.h"
#include "hi_i2c.h"

#define SHT30_ADDR      0x44
#define I2C_PORT        0
#define WRITE_ADDR      ((SHT30_ADDR << 1) | 0x00)
#define READ_ADDR       ((SHT30_ADDR << 1) | 0x01)

static int g_mode = 0;          /* 0 未知, 1 周期模式, 2 单次测量 */
static int g_dbg = 0;

static unsigned char sht3x_crc(const unsigned char *data, int len)
{
    unsigned char crc = 0xFF;
    int i, b;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (b = 0; b < 8; b++) {
            if (crc & 0x80) {
                crc = (unsigned char)((crc << 1) ^ 0x31);
            } else {
                crc = (unsigned char)(crc << 1);
            }
        }
    }
    return crc;
}

static int parse_measurement(const unsigned char *buf, float *temp, float *hum)
{
    unsigned short raw_t, raw_h;

    if (sht3x_crc(buf, 2) != buf[2] || sht3x_crc(buf + 3, 2) != buf[5]) {
        if (g_dbg < 6) {
            g_dbg++;
            printf("[SHT30] crc fail raw=%02x %02x %02x %02x %02x %02x (calc %02x,%02x)\r\n",
                   buf[0], buf[1], buf[2], buf[3], buf[4], buf[5],
                   sht3x_crc(buf, 2), sht3x_crc(buf + 3, 2));
        }
        return -1;
    }
    raw_t = (unsigned short)((buf[0] << 8) | buf[1]);
    raw_h = (unsigned short)((buf[3] << 8) | buf[4]);
    if (temp != NULL) {
        *temp = 175.0f * (float)raw_t / 65535.0f - 45.0f;
    }
    if (hum != NULL) {
        *hum = 100.0f * (float)raw_h / 65535.0f;
    }
    return 0;
}

static int probe_line(hi_io_name io, unsigned char gpio_func)
{
    IotGpioValue v = IOT_GPIO_VALUE0;
    int down, up;

    IoTGpioInit((unsigned int)io);
    hi_io_set_func(io, gpio_func);
    hi_io_set_pull(io, HI_IO_PULL_DOWN);
    IoTGpioSetDir((unsigned int)io, IOT_GPIO_DIR_IN);
    osDelay(2);
    IoTGpioGetInputVal((unsigned int)io, &v);
    down = (int)v;
    hi_io_set_pull(io, HI_IO_PULL_UP);
    osDelay(2);
    IoTGpioGetInputVal((unsigned int)io, &v);
    up = (int)v;
    hi_io_set_pull(io, HI_IO_PULL_NONE);
    printf("[SHT30] pin %d probe pd=%d pu=%d\r\n", (int)io, down, up);
    return 0;
}

int sht30_init(void)
{
    unsigned char cmd[2] = {0x22, 0x36};
    int ret;

    /* 诊断：I2C 线是否被板载 4.7k 上拉（pd=1 说明线接上了） */
    probe_line(HI_IO_NAME_GPIO_13, HI_IO_FUNC_GPIO_13_GPIO);
    probe_line(HI_IO_NAME_GPIO_14, HI_IO_FUNC_GPIO_14_GPIO);

    IoTGpioInit(HI_IO_NAME_GPIO_13);
    hi_io_set_func(HI_IO_NAME_GPIO_13, HI_IO_FUNC_GPIO_13_I2C0_SDA);
    IoTGpioInit(HI_IO_NAME_GPIO_14);
    hi_io_set_func(HI_IO_NAME_GPIO_14, HI_IO_FUNC_GPIO_14_I2C0_SCL);

    ret = (int)IoTI2cInit(I2C_PORT, 400000);
    printf("[SHT30] i2c_init ret=0x%x\r\n", ret);

    ret = (int)IoTI2cWrite(I2C_PORT, WRITE_ADDR, cmd, 2);
    printf("[SHT30] periodic(0x2236) write ret=0x%x\r\n", ret);
    if (ret != 0) {
        return ret;
    }
    g_mode = 0;
    g_dbg = 0;
    return 0;
}

static int read_periodic(float *temp, float *hum)
{
    IotI2cData i2c;
    unsigned char cmd[2] = {0xE0, 0x00};
    unsigned char buf[6];
    int ret;

    memset(&i2c, 0, sizeof(i2c));
    i2c.sendBuf = cmd;
    i2c.sendLen = 2;
    i2c.receiveBuf = buf;
    i2c.receiveLen = 6;

    ret = (int)IoTI2cWriteread(I2C_PORT, WRITE_ADDR, &i2c);
    if (ret != 0) {
        if (g_dbg < 6) {
            g_dbg++;
            printf("[SHT30] periodic read ret=0x%x\r\n", ret);
        }
        return -1;
    }
    return parse_measurement(buf, temp, hum);
}

static int read_single(float *temp, float *hum)
{
    unsigned char cmd[2] = {0x24, 0x0B};  /* 单次测量，高重复性，不拉时钟 */
    unsigned char buf[6];
    int ret;

    ret = (int)IoTI2cWrite(I2C_PORT, WRITE_ADDR, cmd, 2);
    if (ret != 0) {
        if (g_dbg < 6) {
            g_dbg++;
            printf("[SHT30] single cmd ret=0x%x\r\n", ret);
        }
        return -1;
    }
    osDelay(2);   /* 20ms */
    memset(buf, 0, sizeof(buf));
    ret = (int)IoTI2cRead(I2C_PORT, READ_ADDR, buf, 6);
    if (ret != 0) {
        if (g_dbg < 6) {
            g_dbg++;
            printf("[SHT30] single read ret=0x%x\r\n", ret);
        }
        return -1;
    }
    return parse_measurement(buf, temp, hum);
}

int sht30_read(float *temp, float *hum)
{
    float t = 0.0f;
    float h = 0.0f;

    if (g_mode == 0 || g_mode == 1) {
        if (read_periodic(&t, &h) == 0) {
            g_mode = 1;
            if (temp != NULL) {
                *temp = t;
            }
            if (hum != NULL) {
                *hum = h;
            }
            return 0;
        }
    }
    if (g_mode == 0 || g_mode == 2) {
        if (read_single(&t, &h) == 0) {
            g_mode = 2;
            if (temp != NULL) {
                *temp = t;
            }
            if (hum != NULL) {
                *hum = h;
            }
            return 0;
        }
    }
    return -1;
}
