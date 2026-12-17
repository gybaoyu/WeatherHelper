/*
 * main.c - WeatherHelper（v7.0）
 *
 * 硬件：E53-2 板（SHT30 + 按键 + LED + 电机 + 红外）+ OLED(SH1106) + Hi3861
 *
 * 页面：三页轮播（每 5 秒翻一页）
 *   1) 室内：温湿度 + 操作说明
 *   2) 深圳天气：Open-Meteo 实时数据
 *   3) DS 建议：DeepSeek 生成的 3 行建议 + 更新时间
 * 查询：每 30 分钟自动请求一次；单击按键立即请求；双击切换是否允许 AI 开风扇
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "ohos_init.h"
#include "cmsis_os2.h"

#include "iot_watchdog.h"
#include "hi_mem.h"

#include "oled.h"
#include "gui.h"
#include "spi_screen.h"

#include "config.h"
#include "clock.h"
#include "net_wifi.h"
#include "sht30.h"
#include "board_io.h"
#include "llm.h"
#include "weather.h"
#include "ui.h"

#define TASK_STACK          12288
#define TASK_PRIO           24

#define SENSOR_PERIOD_MS    2000
#define PAGE_SWITCH_MS      5000
#define WEATHER_PERIOD_MS   600000      /* 10 分钟刷新天气 */
#define AUTO_QUERY_MS       1800000     /* 30 分钟自动请求建议 */
#define DOUBLE_CLICK_MS     450
#define TOAST_MS            2000

#define PAGE_INDOOR         0
#define PAGE_WEATHER        1
#define PAGE_ANSWER         2
#define PAGE_COUNT          3

static int g_wifi_ok = 0;
static int g_sensor_ok = 0;
static float g_temp = 0.0f;
static float g_hum = 0.0f;

static weather_t g_weather;
static int g_page = PAGE_INDOOR;
static unsigned long g_next_page_ms = 0;
static unsigned long g_next_weather_ms = 0;
static unsigned long g_next_auto_ms = 0;

static llm_result_t g_last_res;
static int g_have_answer = 0;
static int g_answer_hh = 0;
static int g_answer_mm = 0;

static int g_fan_auto = 0;              /* 双击切换：是否允许 AI 自动开风扇（默认关） */
static unsigned long g_toast_until = 0;
static char g_toast[24];
static unsigned long g_last_press_ms = 0;
static int g_single_pending = 0;

static unsigned long now_ms(void)
{
    return (unsigned long)(osKernelGetTickCount() * 1000ULL / osKernelGetTickFreq());
}

static void print_heap(const char *tag)
{
    hi_mdm_mem_info mi;
    if (hi_mem_get_sys_info(&mi) == 0) {
        printf("[MEM] %s free=%u used=%u peak=%u fail=%u\r\n",
               tag, mi.free, mi.used, mi.peek_size, mi.malloc_fail_count);
    }
}

static void oled_bringup(void)
{
    oled_gpio_io_init();
    hi_spi_deinit(HI_SPI_ID_0);
    screen_spi_master_init(0);
    OLED_Init();
}

/* 状态栏：左边产品名，右边时间 */
static void status_bar(void)
{
    char t[8];
    int hh = 0, mm = 0;

    ui_text6(0, 0, "WeatherHelper");
    if (clock_is_set()) {
        clock_get_local(&hh, &mm, NULL);
        snprintf(t, sizeof(t), "%02d:%02d", hh, mm);
    } else {
        snprintf(t, sizeof(t), "--:--");
    }
    ui_text6(86, 0, t);
}

static void show_page(unsigned long now)
{
    char l1[40];
    char l2[32];
    char l3[32];
    char l4[32];
    int i;

    ui_clear();
    status_bar();

    if (g_page == PAGE_INDOOR) {
        if (g_sensor_ok) {
            snprintf(l1, sizeof(l1), "%.1f℃ 湿度%.0f%%", g_temp, g_hum);
            ui_text_utf8_center(8, l1);
        } else {
            ui_text_utf8_center(8, "温湿度未连接");
        }
        ui_text_utf8_center(22, "单击查询AI建议");
        ui_text_utf8_center(36, "双击修改风扇设置");
        if (now < g_toast_until) {
            ui_text_utf8_center(50, g_toast);
        }
    } else if (g_page == PAGE_WEATHER) {
        if (g_weather.valid) {
            snprintf(l1, sizeof(l1), "深圳 %s %.0f℃", g_weather.cond, g_weather.temp);
            snprintf(l2, sizeof(l2), "湿度%d%% 风%d级", g_weather.hum, g_weather.wind_level);
            snprintf(l3, sizeof(l3), "今日 %.0f~%.0f℃", g_weather.tmin, g_weather.tmax);
            snprintf(l4, sizeof(l4), "降雨%.1fmm", g_weather.rain_sum);
            ui_text_utf8_center(8, l1);
            ui_text_utf8_center(22, l2);
            ui_text_utf8_center(36, l3);
            if (now < g_toast_until) {
                ui_text_utf8_center(50, g_toast);
            } else {
                ui_text_utf8_center(50, l4);
            }
        } else {
            ui_text_utf8_center(8, "深圳天气");
            ui_text_utf8_center(22, "获取中...");
            ui_text_utf8_center(36, "室外温度湿度风力");
            if (now < g_toast_until) {
                ui_text_utf8_center(50, g_toast);
            } else {
                ui_text_utf8_center(50, "稍后自动刷新");
            }
        }
    } else {
        if (g_have_answer) {
            for (i = 0; i < g_last_res.line_count && i < 3; i++) {
                ui_text_utf8_center(8 + i * 14, g_last_res.lines[i]);
            }
            if (now < g_toast_until) {
                ui_text_utf8_center(50, g_toast);
            } else {
                snprintf(l4, sizeof(l4), "更新于%02d:%02d", g_answer_hh, g_answer_mm);
                ui_text_utf8_center(50, l4);
            }
        } else {
            ui_text_utf8_center(8, "还没有AI建议");
            ui_text_utf8_center(22, "单击按键查询");
            if (now < g_toast_until) {
                ui_text_utf8_center(50, g_toast);
            } else {
                ui_text_utf8_center(50, "稍后自动查询");
            }
        }
    }
    ui_flush();
}

static void show_thinking(void)
{
    char l1[32];

    ui_clear();
    status_bar();
    ui_text_utf8_center(8, "正在请求DS建议");
    if (g_sensor_ok) {
        snprintf(l1, sizeof(l1), "%.1f℃ 湿度%.0f%%", g_temp, g_hum);
        ui_text_utf8_center(22, l1);
    }
    ui_text_utf8_center(38, "请稍等两秒");
    ui_flush();
}

static void update_sensor(void)
{
    float t = g_temp;
    float h = g_hum;

    if (sht30_read(&t, &h) == 0) {
        g_temp = t;
        g_hum = h;
        g_sensor_ok = 1;
    } else {
        g_sensor_ok = 0;
    }
}

static void weather_refresh(void)
{
    int ret = weather_fetch(&g_weather);

    if (ret == 0 && g_weather.valid) {
        printf("[WEA] 深圳 %s %.1f℃ hum=%d wind=%d cloud=%d rain=%.1f today=%.1f~%.1f\r\n",
               g_weather.cond, g_weather.temp, g_weather.hum, g_weather.wind_level,
               g_weather.cloud, g_weather.rain_sum, g_weather.tmin, g_weather.tmax);
    } else {
        printf("[WEA] fetch failed ret=%d (keep old=%d)\r\n", ret, g_weather.valid);
    }
    g_next_weather_ms = now_ms() + WEATHER_PERIOD_MS;
}

static void toggle_fan_auto(unsigned long now)
{
    g_fan_auto = g_fan_auto ? 0 : 1;
    if (!g_fan_auto) {
        board_motor_set(0);
    }
    snprintf(g_toast, sizeof(g_toast), g_fan_auto ? "风扇自动已开" : "风扇自动已关");
    g_toast_until = now + TOAST_MS;
    printf("[UI] double click: fan auto = %s\r\n", g_fan_auto ? "ON" : "OFF");
    show_page(now);
}

static void do_query(const char *reason, int jump)
{
    int presence;
    int ret;
    int i;

    update_sensor();
    presence = board_ir_detected();
    printf("[AI] %s query at %lums: temp=%.1f hum=%.0f sensor=%d ir=%d\r\n",
           reason, now_ms(), g_temp, g_hum, g_sensor_ok, presence);

    show_thinking();

    ret = llm_ask(g_temp, g_hum, presence, &g_weather, &g_last_res);
    if (clock_is_set()) {
        clock_get_local(&g_answer_hh, &g_answer_mm, NULL);
    }
    g_have_answer = 1;
    printf("[AI] llm ret=%d ok=%d fan=%d led=%s lines=%d time=%02d:%02d\r\n",
           ret, g_last_res.ok, g_last_res.fan, g_last_res.led, g_last_res.line_count,
           g_answer_hh, g_answer_mm);
    for (i = 0; i < g_last_res.line_count; i++) {
        printf("[AI] line%d: %s\r\n", i + 1, g_last_res.lines[i]);
    }
    printf("[AI] say: %s\r\n", g_last_res.say);

    board_motor_set((g_fan_auto && g_last_res.fan) ? 1 : 0);
    board_led_set((strcmp(g_last_res.led, "off") != 0) ? 1 : 0);

    if (jump) {
        g_page = PAGE_ANSWER;
    }
    g_next_page_ms = now_ms() + PAGE_SWITCH_MS;
    g_next_auto_ms = now_ms() + AUTO_QUERY_MS;
    show_page(now_ms());
}

static void station_task(void *arg)
{
    unsigned long now;
    unsigned long last_sensor = 0;
    unsigned long last_print = 0;
    unsigned long last_btn_slot = 0;
    unsigned long last_ui_sec = 0;
    int ret;

    (void)arg;

    printf("\r\n\r\n[BOOT] ===== WeatherHelper v7.0 =====\r\n");
    printf("[BOOT] build %s %s\r\n", __DATE__, __TIME__);
    IoTWatchDogDisable();
    print_heap("boot");

    oled_bringup();
    board_io_init();

    ret = sht30_init();
    printf("[SHT30] init ret=%d\r\n", ret);
    update_sensor();
    printf("[SHT30] temp=%.1f hum=%.0f ok=%d\r\n", g_temp, g_hum, g_sensor_ok);

    printf("[WiFi] connecting %s ...\r\n", WIFI_SSID);
    if (wifi_connect(WIFI_SSID, WIFI_PASSWORD, NULL, 0) == 0) {
        g_wifi_ok = 1;
        printf("[WiFi] READY ip=%s\r\n", wifi_get_ip());
    } else {
        g_wifi_ok = 0;
        printf("[WiFi] FAILED\r\n");
    }
    print_heap("after wifi");

    /* 拉一次深圳天气（顺便用响应头校时） */
    weather_refresh();

    /* 上电先请求一次建议（不跳页，界面从第 1 页“操作说明”开始轮播） */
    g_page = PAGE_INDOOR;
    g_next_page_ms = now_ms() + PAGE_SWITCH_MS;
    do_query("boot", 0);
    g_page = PAGE_INDOOR;
    g_next_page_ms = now_ms() + PAGE_SWITCH_MS;
    show_page(now_ms());

    now = now_ms();
    last_sensor = now;
    last_print = now;
    last_ui_sec = now / 1000;

    for (;;) {
        osDelay(1);
        now = now_ms();

        /* 按键每 20ms 采样（消抖在 board_button_pressed 里） */
        if (now / 20 != last_btn_slot) {
            last_btn_slot = now / 20;
            if (board_button_pressed()) {
                if (g_last_press_ms != 0 && (now - g_last_press_ms) < DOUBLE_CLICK_MS) {
                    g_last_press_ms = 0;
                    g_single_pending = 0;
                    toggle_fan_auto(now);
                } else {
                    g_last_press_ms = now;
                    g_single_pending = 1;
                }
            }
        }
        /* 等待双击窗口结束，没等到第二下就按单击（查询 AI）处理 */
        if (g_single_pending && (now - g_last_press_ms) >= DOUBLE_CLICK_MS) {
            g_single_pending = 0;
            g_last_press_ms = 0;
            do_query("button", 1);
            last_sensor = now_ms();
            now = now_ms();
        }

        /* 每 30 分钟自动请求一次建议 */
        if (now >= g_next_auto_ms) {
            do_query("auto", 1);
            last_sensor = now_ms();
            now = now_ms();
        }

        /* 每 10 分钟刷新天气 */
        if (now >= g_next_weather_ms) {
            weather_refresh();
            now = now_ms();
        }

        /* 传感器 2 秒一采 */
        if (now - last_sensor >= SENSOR_PERIOD_MS) {
            last_sensor = now;
            update_sensor();
        }

        /* 界面每秒刷新；到点翻页 */
        if (now / 1000 != last_ui_sec) {
            last_ui_sec = now / 1000;
            if (now >= g_next_page_ms) {
                if (g_page == PAGE_ANSWER) {
                    board_motor_set(0);
                    board_led_set(0);
                }
                g_page = (g_page + 1) % PAGE_COUNT;
                g_next_page_ms = now + PAGE_SWITCH_MS;
            }
            show_page(now);
        }

        if (now - last_print >= 10000) {
            last_print = now;
            printf("[HB] t=%lums temp=%.1f hum=%.0f ok=%d ir=%d wifi=%d page=%d\r\n",
                   now, g_temp, g_hum, g_sensor_ok, board_ir_detected(), g_wifi_ok, g_page);
            print_heap("hb");
        }
    }
}

static void station_entry(void)
{
    osThreadAttr_t attr;

    attr.name = "station";
    attr.attr_bits = 0U;
    attr.cb_mem = NULL;
    attr.cb_size = 0U;
    attr.stack_mem = NULL;
    attr.stack_size = TASK_STACK;
    attr.priority = TASK_PRIO;

    if (osThreadNew((osThreadFunc_t)station_task, NULL, &attr) == NULL) {
        printf("[BOOT] create station task failed\r\n");
    }
}

APP_FEATURE_INIT(station_entry);
