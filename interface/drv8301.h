#ifndef DRV8301_H
#define DRV8301_H

#include "stm32f4xx_hal.h"



/* 电流采样放大器增益编码 */
typedef enum
{
    DRV8301_GAIN_10 = 0U,
    DRV8301_GAIN_20 = 1U,
    DRV8301_GAIN_40 = 2U,
    DRV8301_GAIN_80 = 3U
} DRV8301_Gain;


/* 寄存器地址 */
#define DRV8301_REG_STATUS1    0x00U
#define DRV8301_REG_STATUS2    0x01U
#define DRV8301_REG_CONTROL1   0x02U
#define DRV8301_REG_CONTROL2   0x03U

HAL_StatusTypeDef DRV8301_ReadRegister(uint8_t address,
                                     uint16_t *value);

HAL_StatusTypeDef DRV8301_WriteRegister(uint8_t address,
                                      uint16_t value);

HAL_StatusTypeDef DRV8301_SetGain(DRV8301_Gain gain);

HAL_StatusTypeDef DRV8301_SetPWM6(void);
/* 基础配置：六路PWM输入、20倍采样增益 */
HAL_StatusTypeDef DRV8301_Configure(void);

/* drv8301.h */
uint8_t DRV8301_IsFaultActive(void);
#endif
