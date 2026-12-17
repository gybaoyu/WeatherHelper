/*
 * net_wifi.h - Wi-Fi STA 连接（2.4G 手机热点 / 路由器）
 */
#ifndef AI_TERMINAL_NET_WIFI_H
#define AI_TERMINAL_NET_WIFI_H

/* 返回值：0 成功，负数失败 */
int wifi_connect(const char *ssid, const char *pwd, char *ip_out, int ip_cap);
int wifi_is_ready(void);
const char *wifi_get_ip(void);
void wifi_dump_info(void);

#endif
