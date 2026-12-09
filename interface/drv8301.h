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


#define DRV8301_REG_STATUS1    0x00U
#define DRV8301_REG_STATUS2    0x01U
#define DRV8301_DATA_MASK      0x07FFU

typedef struct
{
    /* SPI读取到的原始寄存器值 */
    uint16_t status1;
    uint16_t status2;

    /* Status Register 1 */
    uint8_t fault;					 //总故障
    uint8_t gvdd_uv;
    uint8_t pvdd_uv;                 //欠压
    uint8_t overtemperature_shutdown;//过温关断
    uint8_t overtemperature_warning; //过温警告

    uint8_t fet_ha_overcurrent;      //上桥臂 MOS
    uint8_t fet_la_overcurrent;      //下桥臂 MOS
    uint8_t fet_hb_overcurrent;
    uint8_t fet_lb_overcurrent;
    uint8_t fet_hc_overcurrent;
    uint8_t fet_lc_overcurrent;

    /* Status Register 2 */
    uint8_t gvdd_ov;                 //过压
    uint8_t device_id;
} DRV8301_FaultStatus;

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

HAL_StatusTypeDef DRV8301_ReadFaultStatus(
    DRV8301_FaultStatus *status);
#endif
