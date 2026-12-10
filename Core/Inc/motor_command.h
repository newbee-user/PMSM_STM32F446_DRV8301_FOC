#ifndef MOTOR_COMMAND_H
#define MOTOR_COMMAND_H

#include "stm32f4xx_hal.h"

/* 接收到的命令类型 */
typedef enum
{
    MOTOR_COMMAND_NONE = 0,
    MOTOR_COMMAND_SPEED,
	MOTOR_COMMAND_POSITION,       /* 新增：位置命令 */
    MOTOR_COMMAND_SET_ZERO,       /* 新增：当前位置设为零点 */
    MOTOR_COMMAND_STOP,
	MOTOR_COMMAND_CLEAR_FAULT,
    MOTOR_COMMAND_INVALID
} MotorCommand_Type;

/* 解析完成的一条电机命令 */
typedef struct
{
    MotorCommand_Type type;
    int16_t speed_rpm;
	/* 位置指令，当前先使用整数角度 */
    int32_t position_deg;
} MotorCommand_Data;

/*
 * 尝试读取并解析一条串口命令。
 * 返回1：收到了一条完整命令；
 * 返回0：目前没有完整命令。
 */
uint8_t MotorCommand_Read(
    MotorCommand_Data *command);

#endif
