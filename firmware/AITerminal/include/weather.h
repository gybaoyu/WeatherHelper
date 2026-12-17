/*
 * weather.h - 深圳（深圳大学）实时天气（Open-Meteo）
 */
#ifndef AI_TERMINAL_WEATHER_H
#define AI_TERMINAL_WEATHER_H

typedef struct {
    int valid;
    int code;            /* WMO code */
    char cond[12];       /* 中文天气现象，如 晴/多云/阴/小雨 */
    float temp;          /* 室外温度 ℃ */
    int hum;             /* 室外湿度 % */
    float precip;        /* 当前降水 mm */
    float rain_sum;      /* 今日降水 mm */
    float tmax;          /* 今日最高 ℃ */
    float tmin;          /* 今日最低 ℃ */
    int wind_level;      /* 风力等级 */
    int cloud;           /* 云量 % */
    int is_day;          /* 1 白天 */
} weather_t;

/* 请求 Open-Meteo 并填充结构体；返回 0 成功 */
int weather_fetch(weather_t *w);

/* WMO 天气码 → 中文短词 */
const char *weather_code_name(int code);

#endif
