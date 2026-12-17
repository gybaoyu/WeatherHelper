/*
 * clock.c - 用 HTTP Date 头校准时间（Hi3861 无 RTC）
 *
 * HTTP Date 头形如：date: Thu, 17 Dec 2026 09:33:09 GMT
 * 这里只取时分秒，换算成 UTC+8 后用时基 + tick 走时。
 */
#include "clock.h"

#include <stdio.h>
#include <string.h>

#include "cmsis_os2.h"

static int g_hour = 0;
static int g_min = 0;
static int g_sec = 0;
static unsigned long g_base_ms = 0;
static int g_valid = 0;

static unsigned long now_ms(void)
{
    return (unsigned long)(osKernelGetTickCount() * 1000ULL / osKernelGetTickFreq());
}

static char lower(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return (char)(c - 'A' + 'a');
    }
    return c;
}

static int starts_with_date(const char *line)
{
    return lower(line[0]) == 'd' && lower(line[1]) == 'a' && lower(line[2]) == 't' &&
           lower(line[3]) == 'e' && line[4] == ':';
}

void clock_sync_from_http(const char *resp)
{
    const char *p = resp;
    char wday[8];
    char mon[8];
    int day, year, hh, mm, ss;

    if (resp == NULL) {
        return;
    }
    while (*p != 0) {
        const char *eol = strstr(p, "\r\n");
        if (eol == NULL) {
            break;
        }
        if (eol == p) {
            break;                     /* 空行 = 头部结束 */
        }
        if (starts_with_date(p)) {
            const char *s = p + 5;
            while (*s == ' ') {
                s++;
            }
            if (sscanf(s, "%3s, %d %3s %d %d:%d:%d", wday, &day, mon, &year,
                       &hh, &mm, &ss) == 7) {
                hh += 8;               /* UTC+8 */
                if (hh >= 24) {
                    hh -= 24;
                }
                g_hour = hh;
                g_min = mm;
                g_sec = ss;
                g_base_ms = now_ms();
                g_valid = 1;
            }
            return;
        }
        p = eol + 2;
    }
}

int clock_is_set(void)
{
    return g_valid;
}

void clock_get_local(int *hh, int *mm, int *ss)
{
    unsigned long elapsed;
    unsigned long t;

    if (!g_valid) {
        if (hh != NULL) {
            *hh = 0;
        }
        if (mm != NULL) {
            *mm = 0;
        }
        if (ss != NULL) {
            *ss = 0;
        }
        return;
    }
    elapsed = (now_ms() - g_base_ms) / 1000;
    t = (unsigned long)g_hour * 3600UL + (unsigned long)g_min * 60UL + (unsigned long)g_sec + elapsed;
    t %= 86400UL;
    if (hh != NULL) {
        *hh = (int)(t / 3600UL);
    }
    if (mm != NULL) {
        *mm = (int)((t / 60UL) % 60UL);
    }
    if (ss != NULL) {
        *ss = (int)(t % 60UL);
    }
}
