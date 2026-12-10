#include "motor_pwm.h"
#include "tim.h"



/* 1表示已经写入首组三相占空比，正在等TIM1更新 */
static volatile uint8_t pwm_enable_pending = 0U;


HAL_StatusTypeDef MotorPWM_SetDuty(float duty_u,
                                   float duty_v,
                                   float duty_w)
{
    float offset_u;
    float offset_v;
    float offset_w;
    float max_offset;
    float magnitude;
    float scale = 1.0f;

    uint32_t period;
    uint32_t ccr_u;
    uint32_t ccr_v;
    uint32_t ccr_w;
    uint32_t update_disabled;

    /* 检查输入，异常数值直接返回错误 */
    if (!(duty_u >= 0.0f && duty_u <= 1.0f) ||
        !(duty_v >= 0.0f && duty_v <= 1.0f) ||
        !(duty_w >= 0.0f && duty_w <= 1.0f))
    {
        return HAL_ERROR;
    }

    period = __HAL_TIM_GET_AUTORELOAD(&htim1);

    if (period != 5250U)
    {
        return HAL_ERROR;
    }

    /* 计算各相占空比相对于50%的偏移 */
    offset_u = duty_u - 0.5f;
    offset_v = duty_v - 0.5f;
    offset_w = duty_w - 0.5f;

    /* 找出最大的偏移绝对值 */
    max_offset = (offset_u >= 0.0f) ? offset_u : -offset_u;

    magnitude = (offset_v >= 0.0f) ? offset_v : -offset_v;
    if (magnitude > max_offset)
    {
        max_offset = magnitude;
    }

    magnitude = (offset_w >= 0.0f) ? offset_w : -offset_w;
    if (magnitude > max_offset)
    {
        max_offset = magnitude;
    }

    /* 最大偏移限制为0.4，即占空比10%～90% */
    if (max_offset > 0.4f)
    {
        scale = 0.4f / max_offset;
    }

    duty_u = 0.5f + offset_u * scale;
    duty_v = 0.5f + offset_v * scale;
    duty_w = 0.5f + offset_w * scale;

    /* 换算成比较值，四舍五入 */
    ccr_u = (uint32_t)(duty_u * (float)period + 0.5f);
    ccr_v = (uint32_t)(duty_v * (float)period + 0.5f);
    ccr_w = (uint32_t)(duty_w * (float)period + 0.5f);

    /* 最后的整数边界保护 */
    if (ccr_u < 525U)  ccr_u = 525U;
    if (ccr_u > 4725U) ccr_u = 4725U;

    if (ccr_v < 525U)  ccr_v = 525U;
    if (ccr_v > 4725U) ccr_v = 4725U;

    if (ccr_w < 525U)  ccr_w = 525U;
    if (ccr_w > 4725U) ccr_w = 4725U;

    /*
     * 写三相预装载值时，暂时禁止更新事件，
     * 避免只写了一部分就被同时装入有效寄存器。
     * 计数器继续运行。
     */
    update_disabled = READ_BIT(TIM1->CR1, TIM_CR1_UDIS);
    SET_BIT(TIM1->CR1, TIM_CR1_UDIS);

    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, ccr_u);
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_2, ccr_v);
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_3, ccr_w);

    if (update_disabled == 0U)
    {
        CLEAR_BIT(TIM1->CR1, TIM_CR1_UDIS);
    }

    return HAL_OK;
}
/* 关闭 TIM1 的主输出和互补输出，保留计数器运行 */
void MotorPWM_DisableOutputs(void)
{
	CLEAR_BIT(htim1.Instance->BDTR, TIM_BDTR_MOE);
    pwm_enable_pending = 0U;
}

/* 上电初始化时调用一次：准备三相主输出和互补输出 */
void MotorPWM_PrepareChannels(void)
{
    /* 先关闭总输出，保持 MOE = 0 */
    MotorPWM_DisableOutputs();

    /* U相：CH1 / CH1N
     * V相：CH2 / CH2N
     * W相：CH3 / CH3N */
    SET_BIT(htim1.Instance->CCER,
            TIM_CCER_CC1E | TIM_CCER_CC1NE |
            TIM_CCER_CC2E | TIM_CCER_CC2NE |
            TIM_CCER_CC3E | TIM_CCER_CC3NE);
}

/* 仅在采样回调中、成功写入三相占空比后调用 */
void MotorPWM_RequestOutputs(void)
{
    /* 已经输出PWM，后续周期只需要更新占空比 */
    if ((htim1.Instance->BDTR & TIM_BDTR_MOE) != 0U)
    {
        return;
    }

    /* 第一次请求：清掉旧标志，等待一次新的更新事件 */
    if (pwm_enable_pending == 0U)
    {
        __HAL_TIM_CLEAR_FLAG(&htim1, TIM_FLAG_UPDATE);
        pwm_enable_pending = 1U;
        return;
    }

    /* 又进入了采样回调，检查首组占空比是否已装载 */
    if (__HAL_TIM_GET_FLAG(&htim1, TIM_FLAG_UPDATE) != RESET)
    {
        SET_BIT(htim1.Instance->BDTR, TIM_BDTR_MOE);
        pwm_enable_pending = 0U;
    }
}

