#ifndef MOTOR_CONTROL_H
#define MOTOR_CONTROL_H

#include "main.h"



HAL_StatusTypeDef MotorControl_UpdatePhaseCurrents(
    uint16_t raw_u,
    uint16_t raw_v);
	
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

#endif
