/*
 * weather.c - 深圳大学实时天气（Open-Meteo，免 key）
 *
 * 坐标：22.5333, 113.9304（深圳大学粤海校区）
 * 取：当前温度/湿度/降水/天气码/云量/风速/白天黑夜 + 今日最高最低/降水
 */
#include "weather.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "net_https.h"
#include "clock.h"

#define WEA_RESP_MAX 4096
#define WEATHER_HOST "api.open-meteo.com"
#define WEATHER_PATH "/v1/forecast?latitude=22.5333&longitude=113.9304" \
    "&current=temperature_2m,relative_humidity_2m,precipitation,rain,weather_code," \
    "cloud_cover,wind_speed_10m,is_day" \
    "&daily=temperature_2m_max,temperature_2m_min,precipitation_sum" \
    "&timezone=Asia%2FShanghai&forecast_days=1"

const char *weather_code_name(int code)
{
    switch (code) {
        case 0: return "晴";
        case 1: return "少云";
        case 2: return "多云";
        case 3: return "阴";
        case 45: return "雾";
        case 48: return "雾";
        case 51: case 53: case 55: return "毛毛雨";
        case 56: case 57: return "冻雨";
        case 61: return "小雨";
        case 63: return "中雨";
        case 65: return "大雨";
        case 66: case 67: return "冻雨";
        case 71: return "小雪";
        case 73: return "中雪";
        case 75: return "大雪";
        case 77: return "雪粒";
        case 80: return "阵雨";
        case 81: return "阵雨";
        case 82: return "暴雨";
        case 85: case 86: return "阵雪";
        case 95: return "雷雨";
        case 96: case 99: return "雷雨";
        default: return "多云";
    }
}

static int beaufort(float kmh)
{
    static const float lim[] = {1, 5, 11, 19, 28, 38, 49, 61, 74, 88, 102, 117};
    int i;

    for (i = 0; i < 12; i++) {
        if (kmh < lim[i]) {
            return i;
        }
    }
    return 12;
}

static int get_num(const cJSON *obj, const char *name, float *out)
{
    cJSON *it;

    if (obj == NULL) {
        return -1;
    }
    it = cJSON_GetObjectItem((cJSON *)obj, name);
    if (it == NULL || !cJSON_IsNumber(it)) {
        return -1;
    }
    *out = (float)it->valuedouble;
    return 0;
}

static int get_daily0(const cJSON *daily, const char *name, float *out)
{
    cJSON *arr;
    cJSON *it;

    if (daily == NULL) {
        return -1;
    }
    arr = cJSON_GetObjectItem((cJSON *)daily, name);
    if (arr == NULL || !cJSON_IsArray(arr)) {
        return -1;
    }
    it = cJSON_GetArrayItem(arr, 0);
    if (it == NULL || !cJSON_IsNumber(it)) {
        return -1;
    }
    *out = (float)it->valuedouble;
    return 0;
}

int weather_fetch(weather_t *w)
{
    static char resp[WEA_RESP_MAX];
    char *sep;
    char *body;
    cJSON *root;
    cJSON *cur;
    cJSON *daily;
    float v;
    int n;
    int ret = 0;

    if (w == NULL) {
        return -1;
    }
    memset(w, 0, sizeof(*w));

    n = https_request(WEATHER_HOST, WEATHER_PATH, NULL, NULL, resp, (int)sizeof(resp));
    printf("[WEA] http ret=%d\r\n", n);
    if (n <= 0) {
        return -2;
    }
    clock_sync_from_http(resp);   /* 顺便校时 */
    if (strstr(resp, "HTTP/1.1 200") == NULL) {
        printf("[WEA] non-200: %.80s\r\n", resp);
        return -3;
    }
    sep = strstr(resp, "\r\n\r\n");
    if (sep == NULL) {
        return -4;
    }
    body = sep + 4;
    printf("[WEA] body: %.300s\r\n", body);

    root = cJSON_Parse(body);
    if (root == NULL) {
        printf("[WEA] json parse failed\r\n");
        return -5;
    }
    cur = cJSON_GetObjectItem(root, "current");
    daily = cJSON_GetObjectItem(root, "daily");

    if (get_num(cur, "temperature_2m", &v) == 0) {
        w->temp = v;
    } else {
        ret = -6;
    }
    if (get_num(cur, "relative_humidity_2m", &v) == 0) {
        w->hum = (int)(v + 0.5f);
    }
    if (get_num(cur, "precipitation", &v) == 0) {
        w->precip = v;
    }
    if (get_num(cur, "weather_code", &v) == 0) {
        w->code = (int)v;
        snprintf(w->cond, sizeof(w->cond), "%s", weather_code_name(w->code));
    } else {
        snprintf(w->cond, sizeof(w->cond), "%s", "多云");
    }
    if (get_num(cur, "cloud_cover", &v) == 0) {
        w->cloud = (int)(v + 0.5f);
    }
    if (get_num(cur, "wind_speed_10m", &v) == 0) {
        w->wind_level = beaufort(v);
    }
    if (get_num(cur, "is_day", &v) == 0) {
        w->is_day = (int)v;
    }
    get_daily0(daily, "temperature_2m_max", &w->tmax);
    get_daily0(daily, "temperature_2m_min", &w->tmin);
    get_daily0(daily, "precipitation_sum", &w->rain_sum);

    cJSON_Delete(root);
    w->valid = (ret == 0) ? 1 : 0;
    return ret;
}
