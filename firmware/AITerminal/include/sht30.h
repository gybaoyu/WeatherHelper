/*
 * sht30.h - SHT30 温湿度传感器（E53-2 板，I2C0: GPIO13=SDA / GPIO14=SCL, 地址 0x44）
 */
#ifndef AI_TERMINAL_SHT30_H
#define AI_TERMINAL_SHT30_H

int sht30_init(void);
int sht30_read(float *temp, float *hum);

#endif
