/*
 * clock.h - 从 HTTP 响应的 Date 头校准本地时间（无 RTC，UTC+8）
 */
#ifndef AI_TERMINAL_CLOCK_H
#define AI_TERMINAL_CLOCK_H

/* 从 DeepSeek 的 HTTP 响应头里解析 date: 字段并校准时间 */
void clock_sync_from_http(const char *resp);

int clock_is_set(void);
void clock_get_local(int *hh, int *mm, int *ss);

#endif
