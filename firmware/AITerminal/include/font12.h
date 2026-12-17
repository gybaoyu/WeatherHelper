#ifndef AI_TERMINAL_FONT12_H
#define AI_TERMINAL_FONT12_H

#define FONT12_W 12
#define FONT12_H 12

/* 按 Unicode 升序排列的码表，下标即点阵下标 */
extern const unsigned short g_font12_code[];
extern const int g_font12_count;
extern const unsigned char g_font12_bits[][24];

/* 查找 12x12 点阵，找不到返回 NULL */
const unsigned char *font12_lookup(unsigned int codepoint);

#endif
