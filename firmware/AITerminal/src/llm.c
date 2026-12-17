/*
 * llm.c - 提示词 + DeepSeek 调用 + JSON 校验
 *
 * 响应是 HTTP/1.1 chunked，需要先拆 chunk；然后外层 JSON 的
 * choices[0].message.content 里才是我们要的内层 JSON。
 */
#include "llm.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "cJSON.h"
#include "net_https.h"
#include "config.h"
#include "clock.h"
#include "font12.h"

#define LLM_BODY_MAX    1200
#define LLM_RESP_MAX    4096

static const char k_sys_prompt[] =
    "你是WeatherHelper，桌面上的AI天气小站。根据室内温湿度、是否有人和深圳实时天气给出简短建议。"
    "只输出json，不要markdown、解释或表情符号。"
    "字段：say一句口语播报不超过20个汉字；"
    "lines为1到4行建议，每行不超过8个汉字，可以连成一段通顺的话，不要强行四字词语，只写建议，不要写室内温湿度；"
    "fan为0或1是否建议开小风扇；led只能是red、green、blue、off。"
    "可结合室外天气（下雨带伞、温差添衣），不要编造数据。";

/* 取 UTF-8 字符串的字符数 */
static int utf8_chars(const char *s)
{
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;

    while (*p != 0) {
        if ((*p & 0xC0) != 0x80) {
            n++;
        }
        p++;
    }
    return n;
}

/* 把 src 截断到最多 max_chars 个字符，写入 dst */
static void take_chars(char *dst, int dst_size, const char *src, int max_chars)
{
    const unsigned char *p = (const unsigned char *)src;
    int chars = 0;
    int out = 0;

    if (src == NULL) {
        dst[0] = 0;
        return;
    }
    while (*p != 0 && chars < max_chars && out + 5 < dst_size) {
        int clen = 1;
        unsigned int cp = *p;

        if ((*p & 0xE0) == 0xC0 && p[1] != 0) {
            clen = 2;
        } else if ((*p & 0xF0) == 0xE0 && p[1] != 0 && p[2] != 0) {
            clen = 3;
        } else if ((*p & 0xF8) == 0xF0 && p[1] != 0 && p[2] != 0 && p[3] != 0) {
            clen = 4;
        }
        if (clen == 2) {
            cp = ((unsigned int)(p[0] & 0x1F) << 6) | (unsigned int)(p[1] & 0x3F);
        } else if (clen == 3) {
            cp = ((unsigned int)(p[0] & 0x0F) << 12) | ((unsigned int)(p[1] & 0x3F) << 6) |
                 (unsigned int)(p[2] & 0x3F);
        } else if (clen == 4) {
            cp = 0x1F000;   /* emoji/非 BMP：字库里没有，跳过 */
        }
        if (cp == '\n' || cp == '\r' || cp == ' ') {
            p += clen;
            continue;
        }
        if (cp < 0x80) {
            if (cp >= 0x20) {
                dst[out++] = (char)cp;
                chars++;
            }
        } else if (font12_lookup(cp) != NULL) {
            memcpy(dst + out, p, (size_t)clen);
            out += clen;
            chars++;
        }
        /* 字库里没有的字符（emoji、生僻字）直接跳过，避免显示成 ? */
        p += clen;
    }
    dst[out] = 0;
}

static int contains_nocase(const char *hay, const char *needle)
{
    size_t nl = strlen(needle);
    const char *p = hay;

    while (*p != 0) {
        size_t i = 0;
        while (i < nl && p[i] != 0) {
            char a = p[i];
            char b = needle[i];
            if (a >= 'A' && a <= 'Z') {
                a = (char)(a - 'A' + 'a');
            }
            if (b >= 'A' && b <= 'Z') {
                b = (char)(b - 'A' + 'a');
            }
            if (a != b) {
                break;
            }
            i++;
        }
        if (i == nl) {
            return 1;
        }
        p++;
    }
    return 0;
}

/* 把 HTTP chunked 的 body 原地解码；返回解码后长度 */
static int dechunk(char *body, int len)
{
    char *in = body;
    char *out = body;
    int remain = len;

    while (remain > 0) {
        char *eol = strstr(in, "\r\n");
        long size;
        int line_len;
        long copy;

        if (eol == NULL) {
            break;
        }
        size = strtol(in, NULL, 16);
        if (size <= 0) {
            break;
        }
        line_len = (int)(eol - in) + 2;
        in += line_len;
        remain -= line_len;
        if (remain < size) {
            copy = remain;
        } else {
            copy = size;
        }
        if (copy > 0) {
            memmove(out, in, (size_t)copy);
            out += copy;
            in += copy;
            remain -= (int)copy;
        }
        if (remain >= 2 && in[0] == '\r' && in[1] == '\n') {
            in += 2;
            remain -= 2;
        }
    }
    *out = 0;
    return (int)(out - body);
}

void llm_fallback(float temp, float hum, llm_result_t *out)
{
    out->ok = 0;
    out->fan = 0;
    out->line_count = 0;
    snprintf(out->say, sizeof(out->say), "云端暂时连不上，先给你本地建议。");
    snprintf(out->lines[0], sizeof(out->lines[0]), "%.1f摄氏度 湿度%.0f%%", temp, hum);
    if (temp < 10.0f) {
        out->line_count = 3;
        snprintf(out->lines[1], sizeof(out->lines[1]), "现在有点冷");
        snprintf(out->lines[2], sizeof(out->lines[2]), "记得穿厚外套");
        snprintf(out->led, sizeof(out->led), "blue");
    } else if (temp < 20.0f) {
        out->line_count = 3;
        snprintf(out->lines[1], sizeof(out->lines[1]), "温度有点凉");
        snprintf(out->lines[2], sizeof(out->lines[2]), "加件外套吧");
        snprintf(out->led, sizeof(out->led), "blue");
    } else if (temp < 28.0f) {
        out->line_count = 3;
        snprintf(out->lines[1], sizeof(out->lines[1]), "温度很舒适");
        snprintf(out->lines[2], sizeof(out->lines[2]), "适合学习休息");
        snprintf(out->led, sizeof(out->led), "green");
    } else {
        out->line_count = 3;
        snprintf(out->lines[1], sizeof(out->lines[1]), "屋里有点热");
        snprintf(out->lines[2], sizeof(out->lines[2]), "开个小风扇吧");
        out->fan = 1;
        snprintf(out->led, sizeof(out->led), "red");
    }
    if (hum > 75.0f && out->line_count < 3) {
        snprintf(out->lines[out->line_count++], sizeof(out->lines[0]), "注意除湿通风");
    } else if (hum < 30.0f && out->line_count < 3) {
        snprintf(out->lines[out->line_count++], sizeof(out->lines[0]), "空气有点干");
    }
}

static int parse_inner(const char *json_text, llm_result_t *out)
{
    cJSON *root;
    cJSON *lines;
    cJSON *say;
    cJSON *fan;
    cJSON *led;
    int i;
    int n = 0;

    root = cJSON_Parse(json_text);
    if (root == NULL) {
        return -1;
    }
    lines = cJSON_GetObjectItem(root, "lines");
    if (lines == NULL || !cJSON_IsArray(lines)) {
        cJSON_Delete(root);
        return -2;
    }
    for (i = 0; i < cJSON_GetArraySize(lines) && n < 4; i++) {
        cJSON *item = cJSON_GetArrayItem(lines, i);
        if (item != NULL && cJSON_IsString(item) && item->valuestring != NULL &&
            item->valuestring[0] != 0) {
            take_chars(out->lines[n], (int)sizeof(out->lines[0]), item->valuestring, 8);
            if (out->lines[n][0] != 0) {
                n++;
            }
        }
    }
    if (n == 0) {
        cJSON_Delete(root);
        return -3;
    }
    out->line_count = n;

    say = cJSON_GetObjectItem(root, "say");
    if (say != NULL && cJSON_IsString(say) && say->valuestring != NULL) {
        take_chars(out->say, (int)sizeof(out->say), say->valuestring, 20);
    } else {
        out->say[0] = 0;
    }

    fan = cJSON_GetObjectItem(root, "fan");
    if (fan != NULL) {
        if (cJSON_IsNumber(fan)) {
            out->fan = (fan->valueint != 0) ? 1 : 0;
        } else if (cJSON_IsBool(fan)) {
            out->fan = cJSON_IsTrue(fan) ? 1 : 0;
        }
    }

    snprintf(out->led, sizeof(out->led), "green");
    led = cJSON_GetObjectItem(root, "led");
    if (led != NULL && cJSON_IsString(led) && led->valuestring != NULL) {
        if (strcmp(led->valuestring, "red") == 0 || strcmp(led->valuestring, "green") == 0 ||
            strcmp(led->valuestring, "blue") == 0 || strcmp(led->valuestring, "off") == 0) {
            snprintf(out->led, sizeof(out->led), "%s", led->valuestring);
        }
    }

    cJSON_Delete(root);
    return 0;
}

int llm_ask(float temp, float hum, int presence, const weather_t *weather, llm_result_t *out)
{
    static char body[LLM_BODY_MAX];
    static char resp[LLM_RESP_MAX];
    char user[320];
    char when[20];
    char *sep;
    char *json;
    cJSON *outer;
    cJSON *choices;
    cJSON *c0;
    cJSON *msg;
    cJSON *content;
    int len;
    int ret;

    memset(out, 0, sizeof(*out));
    snprintf(out->led, sizeof(out->led), "green");

    when[0] = 0;
    {
        int hh = 0, mm = 0;
        if (clock_is_set()) {
            clock_get_local(&hh, &mm, NULL);
            snprintf(when, sizeof(when), "当前%02d:%02d；", hh, mm);
        }
    }
    if (weather != NULL && weather->valid) {
        snprintf(user, sizeof(user),
                 "%s室内%.1f℃，湿度%.0f%%，红外：%s；"
                 "深圳：%s，室外%.1f℃，湿度%d%%，风%d级，"
                 "今日降雨%.1fmm，%.1f~%.1f℃。请给建议。",
                 when, temp, hum, presence ? "有人" : "无人",
                 weather->cond, weather->temp, weather->hum, weather->wind_level,
                 weather->rain_sum, weather->tmin, weather->tmax);
    } else {
        snprintf(user, sizeof(user),
                 "%s室内%.1f℃，湿度%.0f%%，红外：%s。请给建议。",
                 when, temp, hum, presence ? "有人" : "无人");
    }
    len = snprintf(body, sizeof(body),
                   "{\"model\":\"%s\",\"messages\":["
                   "{\"role\":\"system\",\"content\":\"%s\"},"
                   "{\"role\":\"user\",\"content\":\"%s\"}],"
                   "\"max_tokens\":200,\"temperature\":0.7,\"stream\":false,"
                   "\"response_format\":{\"type\":\"json_object\"}}",
                   DEEPSEEK_MODEL, k_sys_prompt, user);
    if (len <= 0 || len >= (int)sizeof(body)) {
        printf("[LLM] body too long %d\r\n", len);
        llm_fallback(temp, hum, out);
        return -1;
    }

    ret = https_post_json(body, resp, (int)sizeof(resp));
    printf("[LLM] http ret=%d\r\n", ret);
    if (ret > 0) {
        clock_sync_from_http(resp);   /* 顺便用响应头 date: 校准时间 */
    }
    if (ret <= 0) {
        llm_fallback(temp, hum, out);
        return -2;
    }
    if (strstr(resp, "HTTP/1.1 200") == NULL) {
        printf("[LLM] non-200: %.80s\r\n", resp);
        llm_fallback(temp, hum, out);
        return -3;
    }

    sep = strstr(resp, "\r\n\r\n");
    if (sep == NULL) {
        llm_fallback(temp, hum, out);
        return -4;
    }
    json = sep + 4;
    printf("[LLM] body: %.500s\r\n", json);

    outer = cJSON_Parse(json);
    if (outer == NULL) {
        printf("[LLM] outer json parse failed\r\n");
        llm_fallback(temp, hum, out);
        return -5;
    }
    choices = cJSON_GetObjectItem(outer, "choices");
    c0 = cJSON_GetArrayItem(choices, 0);
    msg = cJSON_GetObjectItem(c0, "message");
    content = cJSON_GetObjectItem(msg, "content");
    if (content == NULL || !cJSON_IsString(content) || content->valuestring == NULL) {
        printf("[LLM] no content field\r\n");
        cJSON_Delete(outer);
        llm_fallback(temp, hum, out);
        return -6;
    }
    printf("[LLM] content(%d chars): %s\r\n", utf8_chars(content->valuestring), content->valuestring);
    ret = parse_inner(content->valuestring, out);
    cJSON_Delete(outer);
    if (ret != 0) {
        printf("[LLM] inner parse failed %d\r\n", ret);
        llm_fallback(temp, hum, out);
        return -7;
    }
    out->ok = 1;
    return 0;
}
