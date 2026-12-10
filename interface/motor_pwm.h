#ifndef MOTOR_PWM_H
#define MOTOR_PWM_H

#include "stm32f4xx_hal.h"

/*
 * 输入为0～1的三相占空比。
 * 必要时围绕50%统一缩放，限制在10%～90%。
 * 本函数不启动PWM，也不使能驱动器。
 */
HAL_StatusTypeDef MotorPWM_SetDuty(float duty_u,
                                   float duty_v,
                                   float duty_w);
								   
								   
void MotorPWM_DisableOutputs(void);
								   
void MotorPWM_PrepareChannels(void);
								   
void MotorPWM_RequestOutputs(void);

#endif
								   
