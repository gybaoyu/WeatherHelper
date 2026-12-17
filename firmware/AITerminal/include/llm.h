/*
 * llm.h - 组装提示词、调用 DeepSeek、解析 JSON
 */
#ifndef AI_TERMINAL_LLM_H
#define AI_TERMINAL_LLM_H

#include "weather.h"

typedef struct {
    int ok;                 /* 1 = 云端解析成功，0 = 失败（已填本地兜底） */
    char say[80];           /* 播报短句（<=20 汉字） */
    char lines[4][32];      /* OLED 四行，每行 <=8 汉字 */
    int line_count;
    int fan;                /* 0 关 / 1 开 */
    char led[8];            /* red / green / blue / off */
} llm_result_t;

/* 采集上下文：温度、湿度、红外是否有人 */
int llm_ask(float temp, float hum, int presence, const weather_t *weather, llm_result_t *out);

/* 本地兜底建议（网络失败时用） */
void llm_fallback(float temp, float hum, llm_result_t *out);

#endif
