/*
 * net_https.h - mbedTLS HTTPS 客户端（DeepSeek / Open-Meteo）
 */
#ifndef AI_TERMINAL_NET_HTTPS_H
#define AI_TERMINAL_NET_HTTPS_H

/* 通用 HTTPS 请求：
 *   body 为空时发 GET；body 非空且 api_key 非空时发带 Bearer 的 POST。
 *   chunked 响应会自动解码 body。
 *   返回响应字节数（头部+body），>0 成功；<=0 失败。 */
int https_request(const char *host, const char *path, const char *api_key,
                  const char *body, char *resp, int cap);

/* DeepSeek /chat/completions POST 的封装 */
int https_post_json(const char *body, char *resp, int cap);

/* 自检：一次固定请求（保留给诊断用） */
int https_selftest(void);

void https_close(void);

#endif
