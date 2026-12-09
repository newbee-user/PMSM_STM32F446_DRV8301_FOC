/* Commissioning aid. Not a production FOC/power-stage start interface. */
#include "motor_pwm_test.h"
#include "tim.h"

volatile uint8_t g_pwm_test_running = 0U;
volatile uint16_t g_pwm_test_u = 500U;
volatile uint16_t g_pwm_test_v = 500U;
volatile uint16_t g_pwm_test_w = 500U;

HAL_StatusTypeDef MotorPWM_TestSetPermille(uint16_t u, uint16_t v, uint16_t w)
{
    uint32_t arr;
    uint32_t old_udis;

    if ((u < 100U) || (u > 900U) ||
        (v < 100U) || (v > 900U) ||
        (w < 100U) || (w > 900U))
    {
        return HAL_ERROR;
    }

    HAL_GPIO_WritePin(DRV_EN_GPIO_Port, DRV_EN_Pin, GPIO_PIN_RESET);
    arr = __HAL_TIM_GET_AUTORELOAD(&htim1);

    /* Hold update transfers while all three preload values are written. */
    old_udis = htim1.Instance->CR1 & TIM_CR1_UDIS;
    SET_BIT(htim1.Instance->CR1, TIM_CR1_UDIS);
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, (arr * u + 500U) / 1000U);
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_2, (arr * v + 500U) / 1000U);
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_3, (arr * w + 500U) / 1000U);
    if (old_udis == 0U) { CLEAR_BIT(htim1.Instance->CR1, TIM_CR1_UDIS); }

    g_pwm_test_u = u;
    g_pwm_test_v = v;
    g_pwm_test_w = w;
    return HAL_OK;
}

void MotorPWM_TestStop(void)
{
    /* This must clear MOE even when channel-enable bits are still set. */
    __HAL_TIM_MOE_DISABLE_UNCONDITIONALLY(&htim1);
    HAL_GPIO_WritePin(DRV_EN_GPIO_Port, DRV_EN_Pin, GPIO_PIN_RESET);

    (void)HAL_TIM_PWM_Stop(&htim1, TIM_CHANNEL_1);
    (void)HAL_TIMEx_PWMN_Stop(&htim1, TIM_CHANNEL_1);
    (void)HAL_TIM_PWM_Stop(&htim1, TIM_CHANNEL_2);
    (void)HAL_TIMEx_PWMN_Stop(&htim1, TIM_CHANNEL_2);
    (void)HAL_TIM_PWM_Stop(&htim1, TIM_CHANNEL_3);
    (void)HAL_TIMEx_PWMN_Stop(&htim1, TIM_CHANNEL_3);
    CLEAR_BIT(htim1.Instance->CR1, TIM_CR1_CEN);
    __HAL_TIM_MOE_DISABLE_UNCONDITIONALLY(&htim1);
    g_pwm_test_running = 0U;
}

HAL_StatusTypeDef MotorPWM_TestStart(void)
{
    HAL_GPIO_WritePin(DRV_EN_GPIO_Port, DRV_EN_Pin, GPIO_PIN_RESET);
    if (g_pwm_test_running != 0U) { return HAL_OK; }

    __HAL_TIM_MOE_DISABLE_UNCONDITIONALLY(&htim1);
    CLEAR_BIT(htim1.Instance->CR1, TIM_CR1_CEN);
    CLEAR_BIT(htim1.Instance->CR1, TIM_CR1_UDIS);
    if (MotorPWM_TestSetPermille(g_pwm_test_u, g_pwm_test_v, g_pwm_test_w)
        != HAL_OK)
    {
        return HAL_ERROR;
    }
    htim1.Instance->EGR = TIM_EGR_UG;
    __HAL_TIM_CLEAR_FLAG(&htim1, TIM_FLAG_UPDATE);

    /* HAL start calls set MOE/CEN themselves. DRV_EN MUST remain LOW here.
       Sequential MCU-pin startup edges are harmless in this scoped test. */
    if (HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_1) != HAL_OK) { goto fail; }
    if (HAL_TIMEx_PWMN_Start(&htim1, TIM_CHANNEL_1) != HAL_OK) { goto fail; }
    if (HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_2) != HAL_OK) { goto fail; }
    if (HAL_TIMEx_PWMN_Start(&htim1, TIM_CHANNEL_2) != HAL_OK) { goto fail; }
    if (HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_3) != HAL_OK) { goto fail; }
    if (HAL_TIMEx_PWMN_Start(&htim1, TIM_CHANNEL_3) != HAL_OK) { goto fail; }

    __HAL_TIM_MOE_DISABLE_UNCONDITIONALLY(&htim1);
    CLEAR_BIT(htim1.Instance->CR1, TIM_CR1_CEN);
    htim1.Instance->EGR = TIM_EGR_UG;
    __HAL_TIM_SET_COUNTER(&htim1, 0U);
    __HAL_TIM_CLEAR_FLAG(&htim1, TIM_FLAG_UPDATE);
    __HAL_TIM_MOE_ENABLE(&htim1);
    __HAL_TIM_ENABLE(&htim1);
    g_pwm_test_running = 1U;
    return HAL_OK;

fail:
    MotorPWM_TestStop();
    return HAL_ERROR;
}
