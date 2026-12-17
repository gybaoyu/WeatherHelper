#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把 TTF 里 GB2312 一级汉字 + 常用符号 渲染成 12x12 点阵，生成 C 数组。"""
import sys
from PIL import Image, ImageDraw, ImageFont

FONT_PATH = "/usr/share/fonts/wps-office/simsun.ttc"
SIZE = 12
W = H = 12
OFF_X, OFF_Y = 0, -1          # 微调基线
THRESH = 96

def gb2312_level1():
    out = []
    for hi in range(0xB0, 0xD8):
        for lo in range(0xA1, 0xFF):
            try:
                ch = bytes([hi, lo]).decode('gb2312')
            except UnicodeDecodeError:
                continue
            out.append(ch)
    return out

def symbols():
    out = []
    for hi in range(0xA1, 0xAA):
        for lo in range(0xA1, 0xFF):
            try:
                ch = bytes([hi, lo]).decode('gb2312')
            except UnicodeDecodeError:
                continue
            if ch in ',.、。！？；：“”‘’《》〈〉（）【】—…·\u3000':
                out.append(ch)
    for ch in "，。！？；：、“”‘’《》（）【】…—·℃×÷←→↑↓★☆✓✔✘圳霾粤莞荔":
        out.append(ch)
    return out

def render(ch, font):
    img = Image.new("1", (W, H), 0)
    d = ImageDraw.Draw(img)
    d.text((OFF_X, OFF_Y), ch, font=font, fill=1)
    rows = []
    for y in range(H):
        bits = 0
        for x in range(W):
            if img.getpixel((x, y)):
                bits |= (1 << x)
        rows.append(bits)
    return rows

def main():
    font = ImageFont.truetype(FONT_PATH, SIZE, index=0)
    chars = sorted(set(gb2312_level1() + symbols()))
    chars = [c for c in chars if ord(c) > 0x7F]
    print("chars:", len(chars))

    data = []
    for ch in chars:
        data.append((ord(ch), render(ch, font)))

    # 预览图
    if "--preview" in sys.argv:
        sheet = Image.new("1", (W * 32, H * 8), 0)
        sd = ImageDraw.Draw(sheet)
        for i, (code, rows) in enumerate(data[:256]):
            ox = (i % 32) * W; oy = (i // 32) * H
            for y, bits in enumerate(rows):
                for x in range(W):
                    if bits >> x & 1:
                        sd.point((ox + x, oy + y), 1)
        sheet.resize((W * 32 * 6, H * 8 * 6), Image.NEAREST).save("/tmp/font_sheet.png")
        print("preview -> /tmp/font_sheet.png")

    # C 文件
    out = []
    out.append('#include "font12.h"')
    out.append('')
    out.append('/* GB2312 一级汉字 + 常用符号，%d 字，SimSun 12px 取模 */' % len(data))
    out.append('const unsigned short g_font12_code[%d] = {' % len(data))
    for i in range(0, len(data), 12):
        out.append('    ' + ', '.join('0x%04X' % c for c, _ in data[i:i+12]) + ',')
    out.append('};')
    out.append('')
    out.append('const unsigned char g_font12_bits[%d][24] = {' % len(data))
    for code, rows in data:
        bs = []
        for bits in rows:
            bs.append('0x%02X,0x%02X' % (bits & 0xFF, (bits >> 8) & 0xFF))
        out.append('    {' + ','.join(bs) + '}, /* %s */' % chr(code))
    out.append('};')
    out.append('')
    out.append('const int g_font12_count = (int)(sizeof(g_font12_code) / sizeof(g_font12_code[0]));')
    open(sys.argv[1], 'w', encoding='utf-8').write('\n'.join(out) + '\n')
    print("written:", sys.argv[1])

main()
