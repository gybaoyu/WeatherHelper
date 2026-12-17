/*
 * net_wifi.c - Hi3861 Wi-Fi STA 连接
 *
 * 流程：注册事件 -> EnableWifi -> 扫描找目标 SSID -> AddDeviceConfig
 *       -> ConnectTo -> 启动 DHCP -> 拿到 IP
 */
#include "net_wifi.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "cmsis_os2.h"

#include "wifi_device.h"
#include "lwip/netifapi.h"
#include "lwip/api_shell.h"
#include "lwip/dhcp.h"

#define WIFI_TASK_RETRY_SCAN   3
#define SCAN_TIMEOUT_100MS     100     /* 10 s */
#define CONNECT_TIMEOUT_100MS  200     /* 20 s */
#define DHCP_TIMEOUT_100MS     150     /* 15 s */
#define DELAY_100MS            10

static volatile int g_scan_finished = 0;
static volatile int g_scan_num = 0;
static volatile int g_connected = 0;
static struct netif *g_netif = NULL;
static WifiScanInfo g_scan_info[WIFI_SCAN_HOTSPOT_LIMIT];
static char g_ip[32] = {0};
static int g_ready = 0;

static void on_wifi_scan_state(int state, int size)
{
    if (state == WIFI_STATE_AVALIABLE) {
        g_scan_num = size;
        g_scan_finished = 1;
    }
}

static void on_wifi_conn_changed(int state, WifiLinkedInfo *info)
{
    if (info == NULL) {
        return;
    }
    printf("[WiFi] conn state=%d ssid=%s rssi=%d reason=%d\r\n",
           state, info->ssid, info->rssi, info->disconnectedReason);
    g_connected = (state == WIFI_STATE_AVALIABLE) ? 1 : 0;
}

static int wifi_scan_and_print(void)
{
    unsigned int size = WIFI_SCAN_HOTSPOT_LIMIT;
    WifiErrorCode err;
    int i;

    g_scan_finished = 0;
    g_scan_num = 0;
    err = Scan();
    if (err != WIFI_SUCCESS) {
        printf("[WiFi] Scan failed err=%d\r\n", (int)err);
        return -1;
    }
    for (i = 0; i < SCAN_TIMEOUT_100MS && !g_scan_finished; i++) {
        osDelay(DELAY_100MS);
    }
    if (!g_scan_finished) {
        printf("[WiFi] Scan timeout\r\n");
        return -1;
    }
    err = GetScanInfoList(g_scan_info, &size);
    if (err != WIFI_SUCCESS) {
        printf("[WiFi] GetScanInfoList failed err=%d\r\n", (int)err);
        return -1;
    }
    g_scan_num = (int)size;
    printf("[WiFi] scan %u APs:\r\n", size);
    for (i = 0; i < (int)size; i++) {
        printf("  %02d ssid=%-24s rssi=%4d sec=%d\r\n",
               i + 1, g_scan_info[i].ssid, g_scan_info[i].rssi, g_scan_info[i].securityType);
    }
    return 0;
}

static int find_ap(const char *ssid)
{
    int i;
    for (i = 0; i < g_scan_num && i < WIFI_SCAN_HOTSPOT_LIMIT; i++) {
        if (strncmp(g_scan_info[i].ssid, ssid, WIFI_MAX_SSID_LEN - 1) == 0) {
            return i;
        }
    }
    return -1;
}

static int start_dhcp(void)
{
    err_t ret;
    int i;

    g_netif = netifapi_netif_find("wlan0");
    if (g_netif == NULL) {
        printf("[WiFi] netif wlan0 not found\r\n");
        return -1;
    }
    ret = netifapi_dhcp_start(g_netif);
    if (ret != ERR_OK) {
        printf("[WiFi] dhcp start failed %d\r\n", (int)ret);
        return -1;
    }
    for (i = 0; i < DHCP_TIMEOUT_100MS; i++) {
        if (netifapi_dhcp_is_bound(g_netif) == ERR_OK) {
            printf("[WiFi] DHCP bound\r\n");
            netifapi_netif_common(g_netif, dhcp_clients_info_show, NULL);
            return 0;
        }
        osDelay(DELAY_100MS);
    }
    printf("[WiFi] DHCP timeout\r\n");
    return -1;
}

int wifi_connect(const char *ssid, const char *pwd, char *ip_out, int ip_cap)
{
    static const WifiEvent listener = {
        .OnWifiConnectionChanged = on_wifi_conn_changed,
        .OnWifiScanStateChanged = on_wifi_scan_state,
    };
    WifiDeviceConfig config;
    WifiErrorCode err;
    int net_id = -1;
    int idx = -1;
    int retry;
    int i;

    if (ip_out != NULL && ip_cap > 0) {
        ip_out[0] = '\0';
    }

    err = RegisterWifiEvent((WifiEvent *)&listener);
    printf("[WiFi] RegisterWifiEvent=%d\r\n", (int)err);
    if (err != WIFI_SUCCESS) {
        return -1;
    }
    err = EnableWifi();
    printf("[WiFi] EnableWifi=%d\r\n", (int)err);
    if (err != WIFI_SUCCESS) {
        return -2;
    }

    for (retry = 0; retry < WIFI_TASK_RETRY_SCAN; retry++) {
        if (wifi_scan_and_print() != 0) {
            osDelay(DELAY_100MS * 10);
            continue;
        }
        idx = find_ap(ssid);
        if (idx >= 0) {
            printf("[WiFi] target found: %s rssi=%d\r\n", ssid, g_scan_info[idx].rssi);
            break;
        }
        printf("[WiFi] target %s not found, retry %d\r\n", ssid, retry + 1);
        osDelay(DELAY_100MS * 10);
    }
    if (idx < 0) {
        return -3;
    }

    memset(&config, 0, sizeof(config));
    strncpy(config.ssid, ssid, WIFI_MAX_SSID_LEN - 1);
    if (pwd != NULL && pwd[0] != '\0') {
        strncpy(config.preSharedKey, pwd, WIFI_MAX_KEY_LEN - 1);
        config.securityType = WIFI_SEC_TYPE_PSK;
    } else {
        config.securityType = WIFI_SEC_TYPE_OPEN;
    }
    err = AddDeviceConfig(&config, &net_id);
    printf("[WiFi] AddDeviceConfig=%d netId=%d\r\n", (int)err, net_id);
    if (err != WIFI_SUCCESS) {
        return -4;
    }
    g_connected = 0;
    err = ConnectTo(net_id);
    printf("[WiFi] ConnectTo=%d\r\n", (int)err);
    if (err != WIFI_SUCCESS) {
        RemoveDevice(net_id);
        return -5;
    }
    for (i = 0; i < CONNECT_TIMEOUT_100MS && !g_connected; i++) {
        osDelay(DELAY_100MS);
    }
    if (!g_connected) {
        printf("[WiFi] connect timeout\r\n");
        Disconnect();
        RemoveDevice(net_id);
        return -6;
    }
    printf("[WiFi] connected to %s\r\n", ssid);

    if (start_dhcp() != 0) {
        return -7;
    }
    g_ready = 1;
    if (ip_out != NULL && ip_cap > 0) {
        strncpy(ip_out, g_ip, ip_cap - 1);
        ip_out[ip_cap - 1] = '\0';
    }
    return 0;
}

int wifi_is_ready(void)
{
    return g_ready;
}

const char *wifi_get_ip(void)
{
    return g_ip;
}

void wifi_dump_info(void)
{
    if (g_netif == NULL) {
        printf("[WiFi] netif is NULL\r\n");
        return;
    }
    printf("[WiFi] ip=%s mask=%s gw=%s raw=%08x/%08x/%08x\r\n",
           ip4addr_ntoa(netif_ip4_addr(g_netif)),
           ip4addr_ntoa(netif_ip4_netmask(g_netif)),
           ip4addr_ntoa(netif_ip4_gw(g_netif)),
           (unsigned)netif_ip4_addr(g_netif)->addr,
           (unsigned)netif_ip4_netmask(g_netif)->addr,
           (unsigned)netif_ip4_gw(g_netif)->addr);
    netifapi_netif_common(g_netif, dhcp_clients_info_show, NULL);
}
