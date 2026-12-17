/*
 * ui.c - OLED 文本界面（中文 12x12 + ASCII）
 */
#include "ui.h"

#include "oled.h"
#include "gui.h"
#include "font12.h"

void ui_clear(void)
{
    OLED_Clear(0);
}

void ui_flush(void)
{
    OLED_Display();
}

void ui_text(int x, int y, const char *s)
{
    if (s == NULL) {
        return;
    }
    GUI_ShowString((u8)x, (u8)y, (u8 *)s, 16, 1);
}

void ui_text6(int x, int y, const char *s)
{
    if (s == NULL) {
        return;
    }
    GUI_ShowString((u8)x, (u8)y, (u8 *)s, 8, 1);
}

const unsigned char *font12_lookup(unsigned int cp)
{
    int lo = 0;
    int hi = g_font12_count - 1;

    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        unsigned int code = g_font12_code[mid];
        if (code == cp) {
            return g_font12_bits[mid];
        }
        if (code < cp) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return NULL;
}

static void draw_cn(int x, int y, unsigned int cp)
{
    const unsigned char *bits = font12_lookup(cp);
    int r, c;

    if (bits == NULL) {
        /* 字库里没有：画一个 ? */
        GUI_ShowChar((u8)(x + 3), (u8)(y + 3), '?', 8, 1);
        return;
    }
    for (r = 0; r < 12; r++) {
        unsigned int row = (unsigned int)bits[r * 2] | ((unsigned int)bits[r * 2 + 1] << 8);
        for (c = 0; c < 12; c++) {
            if ((row >> c) & 1) {
                OLED_Set_Pixel((u8)(x + c), (u8)(y + r), 1);
            }
        }
    }
}

/* 取一个 UTF-8 码点，推进指针；非法字节返回 '?' */
static unsigned int utf8_next(const char **ps)
{
    const unsigned char *s = (const unsigned char *)(*ps);
    unsigned int cp;

    if (s[0] < 0x80) {
        cp = s[0];
        *ps = (const char *)(s + 1);
    } else if ((s[0] & 0xE0) == 0xC0 && s[1] != 0) {
        cp = ((unsigned int)(s[0] & 0x1F) << 6) | (unsigned int)(s[1] & 0x3F);
        *ps = (const char *)(s + 2);
    } else if ((s[0] & 0xF0) == 0xE0 && s[1] != 0 && s[2] != 0) {
        cp = ((unsigned int)(s[0] & 0x0F) << 12) | ((unsigned int)(s[1] & 0x3F) << 6) |
             (unsigned int)(s[2] & 0x3F);
        *ps = (const char *)(s + 3);
    } else if ((s[0] & 0xF8) == 0xF0 && s[1] != 0 && s[2] != 0 && s[3] != 0) {
        cp = '?';
        *ps = (const char *)(s + 4);
    } else {
        cp = '?';
        *ps = (const char *)(s + 1);
    }
    return cp;
}

int ui_utf8_width(const char *s)
{
    int w = 0;
    const char *p = s;

    if (s == NULL) {
        return 0;
    }
    while (*p != '\0') {
        unsigned int cp = utf8_next(&p);
        if (cp == '\n' || cp == '\r') {
            continue;
        }
        w += (cp < 0x80) ? 6 : 12;
    }
    return w;
}

void ui_text_utf8(int x, int y, const char *s)
{
    const char *p = s;

    if (s == NULL) {
        return;
    }
    while (*p != '\0' && x < 128) {
        unsigned int cp = utf8_next(&p);
        if (cp == '\n' || cp == '\r') {
            continue;
        }
        if (cp < 0x80) {
            if (x + 6 > 128) {
                break;
            }
            GUI_ShowChar((u8)x, (u8)(y + 3), (u8)cp, 8, 1);
            x += 6;
        } else {
            if (x + 12 > 128) {
                break;
            }
            draw_cn(x, y, cp);
            x += 12;
        }
    }
}

void ui_text_utf8_center(int y, const char *s)
{
    int w = ui_utf8_width(s);
    int x = (w >= 128) ? 0 : (128 - w) / 2;

    ui_text_utf8(x, y, s);
}
