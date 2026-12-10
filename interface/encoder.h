#ifndef ENCODER_H
#define ENCODER_H

#include "stm32f4xx_hal.h"

#define ENCODER_COUNTS_PER_REV  4000U

HAL_StatusTypeDef Encoder_Start(void);

/* 返回TIM2原始计数 */
uint32_t Encoder_GetRawCount(void);

/* 提供给Simulink模型的有符号累计计数 */
int32_t Encoder_GetCount(void);

/* 初始化编码器转速计算 */
void Encoder_ResetSpeedMeasurement(void);

/* 主循环持续调用，内部每10ms计算一次 */
void Encoder_UpdateSpeedMeasurement(void);

/* 获取编码器计算的机械转速，单位rpm */
int32_t Encoder_GetSpeedRpm(void);

/*
 * 获取从TIM2计数零点开始的累计机械位置。
 * 单位：度；可以大于360°或者小于0°。
 */
float Encoder_GetMechanicalPositionDeg(void);

/*
 * 获取当前单圈机械角度。  
 * 单位：度；范围为0～360°。
 */
float Encoder_GetSingleTurnAngleDeg(void);

/* 将当前机械位置定义为0°，不清除TIM2计数器 */
void Encoder_SetMechanicalZero(void);

/* 获取相对于软件零点的编码器计数 */
int32_t Encoder_GetRelativePositionCount(void);
#endif
