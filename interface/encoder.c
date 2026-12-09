#include "encoder.h"
#include "tim.h"

/* 将硬件计数按32位有符号位置解释，并扩展到64位 ,把原始值解释成正负位置*/
static int64_t Encoder_GetSignedCount(void)
{
    uint32_t raw = Encoder_GetRawCount();

    if (raw <= 0x7FFFFFFFU)
    {
        return (int64_t)raw;
    }

    return (int64_t)raw - 4294967296LL;
}

HAL_StatusTypeDef Encoder_Start(void)
{
    /* 仅在开始测试时清零，不要运行中反复调用 */
    __HAL_TIM_SET_COUNTER(&htim2, 0U);

    return HAL_TIM_Encoder_Start(&htim2, TIM_CHANNEL_ALL);
}


//读取硬件原始值,直接读取 TIM2 的 CNT,返回类型是 uint32_t
uint32_t Encoder_GetRawCount(void)
{
    return __HAL_TIM_GET_COUNTER(&htim2);
}

/* 提供给Simulink模型的有符号累计计数 */
int32_t Encoder_GetCount(void)
{
    return (int32_t)Encoder_GetSignedCount();
}

