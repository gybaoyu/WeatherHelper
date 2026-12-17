/*
 * ui.h - OLED 文本界面：ASCII 8x16 / 6x8 + 中文 12x12
 */
#ifndef AI_TERMINAL_UI_H
#define AI_TERMINAL_UI_H

void ui_clear(void);
void ui_flush(void);

/* 8x16 ASCII 字符串，返回占用的像素宽度 */
void ui_text(int x, int y, const char *s);
/* 6x8 ASCII 字符串（状态栏用） */
void ui_text6(int x, int y, const char *s);
/* UTF-8 字符串：中文 12x12、ASCII 6x8，混排 */
void ui_text_utf8(int x, int y, const char *s);
/* 计算 UTF-8 字符串像素宽度（中文 12、ASCII 6） */
int ui_utf8_width(const char *s);
/* 水平居中绘制 UTF-8 字符串 */
void ui_text_utf8_center(int y, const char *s);

#endif
