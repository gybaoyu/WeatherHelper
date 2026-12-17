/*
 * board_io.h - E53-2 板上的按键 / LED / 电机 / 红外
 *
 *   按键 KEY-1 : GPIO05 低电平有效（板载 1k 上拉 + 100nF）
 *   LED1       : GPIO06 高电平点亮（NPN 驱动）
 *   电机       : GPIO02 高电平旋转（光耦 + NPN，PWM2 可调速）
 *   红外输出   : GPIO07 高电平 = 检测到物体
 */
#ifndef AI_TERMINAL_BOARD_IO_H
#define AI_TERMINAL_BOARD_IO_H

void board_io_init(void);

/* 每 20ms 调一次；返回 1 表示检测到一次“按下”（已消抖） */
int board_button_pressed(void);

/* 当前按键是否按下（用于长按判断） */
int board_button_down(void);

int board_ir_detected(void);

void board_led_set(int on);
void board_motor_set(int on);

#endif
