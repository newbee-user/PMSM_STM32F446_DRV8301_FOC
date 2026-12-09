#ifndef MOTOR_ADC_H
#define MOTOR_ADC_H

#include "stm32f4xx_hal.h"

/* 三路ADC原始采样结果 */
typedef struct
{
    uint16_t vbus_raw;   /* 母线电压：ADC1规则组 */
    uint16_t ia_raw;     /* U相电流：ADC1注入组 */
    uint16_t ib_raw;     /* V相电流：ADC2注入组 */
} MotorADC_RawData;

/* 软件触发采样，仅用于当前静态调试阶段 */
HAL_StatusTypeDef MotorADC_ReadRawSoftware(
    MotorADC_RawData *data);
/* 同步注入采样的调试结果 */
typedef struct
{
    uint32_t sample_count;  /* 已完成的同步采样次数，adc1完成回调次数 */
	uint32_t adc2_not_ready;     /* ADC1完成时ADC2尚未完成*/
    uint16_t ia_raw;        // 最近一次U相原始值 
    uint16_t ib_raw;        /* 最近一次V相原始值 */
} MotorADC_SyncDebug;

/* 准备双ADC注入同步采样，等待定时器触发 */
HAL_StatusTypeDef MotorADC_StartInjectedSync(void);

/* 获取一次完整的调试数据快照 */
void MotorADC_GetSyncDebug(MotorADC_SyncDebug *data);

/* 主循环使用：软件触发读取母线电压原始值 */
HAL_StatusTypeDef MotorADC_ReadBusRaw(uint16_t *value);

/* 将母线ADC原始值换算为母线电压，单位V */
float MotorADC_BusRawToVoltage(uint16_t raw);


/*
 * 将相电流ADC原始值换算为A。
 * offset为该通道实际校准得到的零电流计数。
 * 按20倍增益、5mΩ采样电阻计算。
 */
float MotorADC_CurrentRawToAmp(uint16_t raw, float offset);

/* 清除零偏校准状态 */
void MotorADC_ResetCurrentOffsets(void);

/* 保存校准得到的两相零偏 */
HAL_StatusTypeDef MotorADC_SetCurrentOffsets(float offset_u,
                                             float offset_v);

/* 查询是否已经保存有效零偏 */
uint8_t MotorADC_CurrentOffsetsReady(void);



/* 三相电流，单位A */
typedef struct
{
    float iu;
    float iv;
    float iw;
} MotorADC_PhaseCurrents;

/* 使用已保存的零偏换算电流；未校准时返回HAL_ERROR */
HAL_StatusTypeDef MotorADC_ConvertPhaseCurrents(
    uint16_t raw_u,
    uint16_t raw_v,
    MotorADC_PhaseCurrents *currents);

/*
 * 开始收集1024组零电流数据。
 * 调用前必须确保放大器正常工作、真实电流为0。
 */
HAL_StatusTypeDef MotorADC_BeginOffsetCalibration(void);

/* 查询已经收集的数据组数：0～1024 */
uint32_t MotorADC_GetOffsetCalibrationCount(void);

HAL_StatusTypeDef MotorADC_GetCurrentOffsets(
    float *offset_u,
    float *offset_v);
	
/* 每次获得一组有效的两相采样后调用 */
void MotorADC_InjectedSampleCallback(
    uint16_t raw_u,
    uint16_t raw_v);



#endif 

