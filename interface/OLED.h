#ifndef __OLED_H
#define __OLED_H

#include <stdint.h>

/* 初始化OLED和显存 */
void OLED_Init(void);

/* OLED是否初始化成功 */
uint8_t OLED_IsAvailable(void);

/* 清除显存，不会立即进行I2C通信 */
void OLED_Clear(void);

/* 在显存中写入字符 */
void OLED_ShowChar(
    uint8_t Line,
    uint8_t Column,
    char Char);

/* 在显存中写入字符串 */
void OLED_ShowString(
    uint8_t Line,
    uint8_t Column,
    const char *String);

void OLED_ShowNum(
    uint8_t Line,
    uint8_t Column,
    uint32_t Number,
    uint8_t Length);

void OLED_ShowSignedNum(
    uint8_t Line,
    uint8_t Column,
    int32_t Number,
    uint8_t Length);

void OLED_ShowHexNum(
    uint8_t Line,
    uint8_t Column,
    uint32_t Number,
    uint8_t Length);

void OLED_ShowBinNum(
    uint8_t Line,
    uint8_t Column,
    uint32_t Number,
    uint8_t Length);

/*
 * 每次最多通过I2C刷新一页。
 * 需要在主循环中持续调用。
 */
void OLED_RefreshStep(void);

#endif
