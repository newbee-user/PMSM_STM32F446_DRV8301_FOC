#ifndef MOTOR_CONTROL_H
#define MOTOR_CONTROL_H

#include "main.h"
#include "drv8301.h"
#include <stdint.h>


HAL_StatusTypeDef MotorControl_UpdatePhaseCurrents(
    uint16_t raw_u,
    uint16_t raw_v);
	
typedef struct
{
    int16_t target_rpm;       /* 最终目标转速 */
    int16_t reference_rpm;    /* 斜坡后的当前参考转速 */
    int16_t actual_rpm;       /* 模型计算的实际转速 */
	
	float bus_voltage;        /* 最近一次母线电压，单位V */

    uint8_t model_state;      /* PMSM_MC_B.Switch */
    uint8_t run_requested;    /* 是否存在运行请求 */
    uint8_t pwm_enabled;      /* TIM1主输出是否开启 */

    uint8_t driver_fault;     /* DRV8301故障锁存 */
    uint8_t current_trip;     /* 软件过流锁存 */
	uint8_t stall_fault;
	uint8_t overspeed_fault;
} MotorControl_Status;

typedef struct
{
    float ia;
    float ib;
    float ic;
    float bus_voltage;

    int16_t reference_rpm;
    int16_t actual_rpm;

    uint8_t model_state;
    uint8_t valid;
} MotorControl_CurrentTripSnapshot;
	
/* 初始化算法 */
void MotorControl_Init(void);

/* 更新算法输入，当前只接入编码器 */
void MotorControl_UpdateInputs(void);

//增加读取函数
uint32_t MotorControl_GetCurrentSampleCount(void);

/* 主循环调用：换算并保存母线电压 */
HAL_StatusTypeDef MotorControl_UpdateBusVoltage(uint16_t raw);

void MotorControl_Stop(void);

HAL_StatusTypeDef MotorControl_CheckStartConditions(void);

HAL_StatusTypeDef MotorControl_RequestStart(int16_t speed_rpm);

HAL_StatusTypeDef MotorControl_ConfigureDriver(void);

HAL_StatusTypeDef MotorControl_BeginCurrentCalibration(void);
/* 实现查询函数 */
HAL_StatusTypeDef MotorControl_PollCurrentCalibration(void);
//上电准备失败后的驱动关断
void MotorControl_ShutdownDriver(void);

/* motor_control.h */
void MotorControl_CheckCurrentSampleTimeout(void);

//增加统一速度命令接口
HAL_StatusTypeDef MotorControl_RequestSpeed(
    int16_t speed_rpm);


//运行中修改目标的函数
HAL_StatusTypeDef MotorControl_SetSpeedTarget(
    int16_t target_rpm);


//增加速度斜坡函数
void MotorControl_UpdateSpeedRamp(void);

void MotorControl_RequestNormalStop(void);

/* 获取一组一致的电机运行状态 */
void MotorControl_GetStatus(MotorControl_Status *status);

HAL_StatusTypeDef MotorControl_ClearFaults(void);


HAL_StatusTypeDef MotorControl_CaptureDriverFaultStatus(void);

uint8_t MotorControl_GetDriverFaultStatus(
    DRV8301_FaultStatus *status);
	
void MotorControl_GetCurrentTripSnapshot(
    MotorControl_CurrentTripSnapshot *snapshot);

/* 主循环调用：检查电机是否堵转 */
void MotorControl_CheckStall(void);

/* 主循环调用：检查实际转速是否超限 */
void MotorControl_CheckOverspeed(void);

/*
 * 电机停止后，将当前位置设置为机械0°。
 */
HAL_StatusTypeDef MotorControl_SetMechanicalZero(void);

/*
 * 请求运行到指定机械位置。
 * 位置相对于ZERO建立的软件零点，单位：度。
 */
HAL_StatusTypeDef MotorControl_RequestPosition(
    int32_t target_position_deg);

/* 主循环持续调用，内部每10ms更新一次位置环 */
void MotorControl_UpdatePositionControl(void);

#endif
