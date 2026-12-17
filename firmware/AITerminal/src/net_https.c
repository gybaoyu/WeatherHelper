/*
 * net_https.c - 基于 SDK 预编译 libmbedtls.a 的 HTTPS 客户端
 *
 * 支持 GET（天气）和带 Bearer 的 POST（DeepSeek）。
 *   - 只用 TLS1.2 + ECDHE-RSA-AES256-GCM-SHA384
 *   - 无 RTC，证书不校验有效期；内嵌 DigiCert Global Root G2 + ISRG Root X1
 *   - 响应为 chunked 时会自动解码 body，返回“头 + 解码后的 body”
 */
#include "net_https.h"

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <stdlib.h>

#include "cmsis_os2.h"
#include "hi_mem.h"

#include "lwip/sockets.h"
#include "lwip/netdb.h"

#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/error.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/net_sockets.h"

#include "config.h"
#include "tls_ca.h"

#define TLS_TIMEOUT_MS   25000
#define RESP_CAP         4096

static mbedtls_ssl_context      s_ssl;
static mbedtls_ssl_config       s_conf;
static mbedtls_ctr_drbg_context s_drbg;
static mbedtls_entropy_context  s_entropy;
static mbedtls_x509_crt         s_ca;
static int                      s_fd = -1;
static int                      s_tls_ready = 0;
static unsigned long            s_deadline = 0;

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

static int net_send_cb(void *ctx, const unsigned char *buf, size_t len)
{
    int fd = *(int *)ctx;
    int ret = send(fd, buf, len, 0);

    if (ret < 0) {
        if (errno == EWOULDBLOCK || errno == EAGAIN) {
            return MBEDTLS_ERR_SSL_WANT_WRITE;
        }
        return MBEDTLS_ERR_NET_SEND_FAILED;
    }
    return ret;
}

static int net_recv_cb(void *ctx, unsigned char *buf, size_t len)
{
    int fd = *(int *)ctx;
    int ret = recv(fd, buf, len, 0);

    if (ret == 0) {
        return MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
    }
    if (ret < 0) {
        if (errno == EWOULDBLOCK || errno == EAGAIN) {
            if (now_ms() > s_deadline) {
                return MBEDTLS_ERR_NET_RECV_FAILED;
            }
            return MBEDTLS_ERR_SSL_WANT_READ;
        }
        return MBEDTLS_ERR_NET_RECV_FAILED;
    }
    return ret;
}

static int tcp_connect(const char *host, int port)
{
    struct hostent *he;
    struct sockaddr_in sa;
    struct timeval tv;
    unsigned char *p;
    int fd;
    int ret;

    he = gethostbyname(host);
    if (he == NULL || he->h_addrtype != AF_INET) {
        printf("[TLS] DNS failed %s\r\n", host);
        return -1;
    }
    p = (unsigned char *)he->h_addr;
    printf("[TLS] %s -> %u.%u.%u.%u\r\n", host, p[0], p[1], p[2], p[3]);

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        printf("[TLS] socket failed\r\n");
        return -2;
    }
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)port);
    memcpy(&sa.sin_addr, he->h_addr, sizeof(sa.sin_addr));

    ret = connect(fd, (struct sockaddr *)&sa, sizeof(sa));
    printf("[TLS] tcp connect ret=%d\r\n", ret);
    if (ret != 0) {
        close(fd);
        return -3;
    }
    return fd;
}

static int tls_prepare(void)
{
    static const char pers[] = "ai-helper-hi3861";
    int ret;

    if (s_tls_ready) {
        return 0;
    }
    mbedtls_ssl_init(&s_ssl);
    mbedtls_ssl_config_init(&s_conf);
    mbedtls_ctr_drbg_init(&s_drbg);
    mbedtls_entropy_init(&s_entropy);
    mbedtls_x509_crt_init(&s_ca);

    ret = mbedtls_ctr_drbg_seed(&s_drbg, mbedtls_entropy_func, &s_entropy,
                                (const unsigned char *)pers, sizeof(pers) - 1);
    if (ret != 0) {
        printf("[TLS] drbg_seed ret=%d\r\n", ret);
        return ret;
    }
    ret = mbedtls_x509_crt_parse(&s_ca, (const unsigned char *)TLS_ROOT_CA_PEM,
                                 sizeof(TLS_ROOT_CA_PEM));
    ret |= mbedtls_x509_crt_parse(&s_ca, (const unsigned char *)TLS_ROOT_CA_PEM_2,
                                  sizeof(TLS_ROOT_CA_PEM_2));
    if (ret != 0) {
        printf("[TLS] ca_parse ret=%d\r\n", ret);
        return ret;
    }
    ret = mbedtls_ssl_config_defaults(&s_conf, MBEDTLS_SSL_IS_CLIENT,
                                      MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) {
        printf("[TLS] config_defaults ret=%d\r\n", ret);
        return ret;
    }
    mbedtls_ssl_conf_authmode(&s_conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&s_conf, &s_ca, NULL);
    mbedtls_ssl_conf_rng(&s_conf, mbedtls_ctr_drbg_random, &s_drbg);
    mbedtls_ssl_conf_min_version(&s_conf, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);
    s_tls_ready = 1;
    return 0;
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

/* 把 HTTP chunked 的 body 原地解码（只在头部之后操作） */
static void dechunk_body(char *resp, int *len)
{
    char *sep = strstr(resp, "\r\n\r\n");
    char *in;
    char *out;
    int remain;

    if (sep == NULL) {
        return;
    }
    if (!contains_nocase(resp, "chunked")) {
        return;
    }
    in = sep + 4;
    out = in;
    remain = *len - (int)(in - resp);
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
        copy = (remain < size) ? remain : size;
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
    *len = (int)(out - resp);
}

void https_close(void)
{
    if (s_tls_ready) {
        (void)mbedtls_ssl_close_notify(&s_ssl);
        mbedtls_ssl_free(&s_ssl);
        mbedtls_ssl_config_free(&s_conf);
        mbedtls_ctr_drbg_free(&s_drbg);
        mbedtls_entropy_free(&s_entropy);
        mbedtls_x509_crt_free(&s_ca);
        s_tls_ready = 0;
    }
    if (s_fd >= 0) {
        close(s_fd);
        s_fd = -1;
    }
}

int https_request(const char *host, const char *path, const char *api_key,
                  const char *body, char *resp, int cap)
{
    char errbuf[96];
    char req[1600];
    int ret;
    int len;
    int off;
    int total;
    int n;

    if (host == NULL || path == NULL || resp == NULL || cap <= 1) {
        return -1;
    }
    ret = tls_prepare();
    if (ret != 0) {
        return -2;
    }
    s_fd = tcp_connect(host, 443);
    if (s_fd < 0) {
        return -3;
    }
    ret = mbedtls_ssl_setup(&s_ssl, &s_conf);
    if (ret != 0) {
        printf("[TLS] ssl_setup failed %d\r\n", ret);
        https_close();
        return -4;
    }
    mbedtls_ssl_set_hostname(&s_ssl, host);
    mbedtls_ssl_set_bio(&s_ssl, &s_fd, net_send_cb, net_recv_cb, NULL);

    s_deadline = now_ms() + TLS_TIMEOUT_MS;
    do {
        ret = mbedtls_ssl_handshake(&s_ssl);
    } while ((ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) &&
             now_ms() < s_deadline);
    if (ret != 0) {
        mbedtls_strerror(ret, errbuf, sizeof(errbuf));
        printf("[TLS] handshake fail -0x%04x %s\r\n", -ret, errbuf);
        https_close();
        return -5;
    }
    printf("[TLS] ok %s %s verify=%08x\r\n", mbedtls_ssl_get_version(&s_ssl),
           mbedtls_ssl_get_ciphersuite(&s_ssl), (unsigned int)mbedtls_ssl_get_verify_result(&s_ssl));

    if (body != NULL && api_key != NULL) {
        len = snprintf(req, sizeof(req),
                       "POST %s HTTP/1.1\r\n"
                       "Host: %s\r\n"
                       "Authorization: Bearer %s\r\n"
                       "Content-Type: application/json\r\n"
                       "Content-Length: %d\r\n"
                       "Connection: close\r\n"
                       "\r\n"
                       "%s",
                       path, host, api_key, (int)strlen(body), body);
    } else {
        len = snprintf(req, sizeof(req),
                       "GET %s HTTP/1.1\r\n"
                       "Host: %s\r\n"
                       "Connection: close\r\n"
                       "\r\n",
                       path, host);
    }
    if (len <= 0 || len >= (int)sizeof(req)) {
        printf("[TLS] request too long %d\r\n", len);
        https_close();
        return -6;
    }

    s_deadline = now_ms() + TLS_TIMEOUT_MS;
    off = 0;
    while (off < len) {
        ret = mbedtls_ssl_write(&s_ssl, (const unsigned char *)req + off, (size_t)(len - off));
        if (ret > 0) {
            off += ret;
            continue;
        }
        if ((ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) &&
            now_ms() < s_deadline) {
            continue;
        }
        mbedtls_strerror(ret, errbuf, sizeof(errbuf));
        printf("[TLS] write fail -0x%04x %s\r\n", -ret, errbuf);
        https_close();
        return -7;
    }

    total = 0;
    while (total < cap - 1) {
        n = mbedtls_ssl_read(&s_ssl, (unsigned char *)resp + total, (size_t)(cap - 1 - total));
        if (n > 0) {
            total += n;
            continue;
        }
        if (n == 0 || n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
            break;
        }
        if ((n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) &&
            now_ms() < s_deadline) {
            continue;
        }
        printf("[TLS] read stop -0x%04x after %d\r\n", -n, total);
        break;
    }
    resp[total] = '\0';
    if (total > 0) {
        dechunk_body(resp, &total);
    }
    https_close();
    return total;
}

int https_post_json(const char *body, char *resp, int cap)
{
    return https_request(DEEPSEEK_HOST, DEEPSEEK_PATH, DEEPSEEK_API_KEY, body, resp, cap);
}

int https_selftest(void)
{
    static char resp[RESP_CAP];
    int n;

    print_heap("tls-before");
    n = https_post_json("{\"model\":\"" DEEPSEEK_MODEL "\","
                        "\"messages\":[{\"role\":\"user\",\"content\":\"用一句话介绍你自己\"}],"
                        "\"max_tokens\":48,\"stream\":false}", resp, sizeof(resp));
    printf("[TLS] response %d bytes\r\n", n);
    if (n > 0) {
        printf("%.300s\r\n", resp);
    }
    print_heap("tls-after");
    return (n > 0) ? 0 : -1;
}
