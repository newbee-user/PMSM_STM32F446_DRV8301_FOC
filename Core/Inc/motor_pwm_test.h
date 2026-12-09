#ifndef MOTOR_PWM_TEST_H
#define MOTOR_PWM_TEST_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* MCU-pin test only: these functions always keep DRV_EN LOW. */
HAL_StatusTypeDef MotorPWM_TestStart(void);
void MotorPWM_TestStop(void);
HAL_StatusTypeDef MotorPWM_TestSetPermille(uint16_t u, uint16_t v, uint16_t w);

extern volatile uint8_t g_pwm_test_running;
extern volatile uint16_t g_pwm_test_u;
extern volatile uint16_t g_pwm_test_v;
extern volatile uint16_t g_pwm_test_w;

#ifdef __cplusplus
}
#endif
#endif
