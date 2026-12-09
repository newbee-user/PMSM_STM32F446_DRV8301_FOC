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
#endif
