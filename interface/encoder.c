#include "encoder.h"
#include "tim.h"

#define ENCODER_COUNTS_PER_REV       4000U
#define ENCODER_SPEED_PERIOD_MS      10U

static uint32_t speed_last_count = 0U;
static uint32_t speed_last_tick = 0U;

static volatile int32_t encoder_speed_rpm = 0;

static uint8_t speed_measurement_ready = 0U;

/*
 * 机械位置软件零点。
 * 保存设置零点时的TIM2原始计数。
 */
static uint32_t position_zero_raw_count = 0U;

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

void Encoder_ResetSpeedMeasurement(void)
{
    speed_last_count =
        Encoder_GetRawCount();

    speed_last_tick =
        HAL_GetTick();

    encoder_speed_rpm = 0;
    speed_measurement_ready = 1U;
}


void Encoder_UpdateSpeedMeasurement(void)
{
    uint32_t now;
    uint32_t elapsed;
    uint32_t current_count;

    int32_t delta_count;
    int32_t new_speed_rpm;
    int64_t numerator;
    int64_t denominator;

    now = HAL_GetTick();

    if (speed_measurement_ready == 0U)
    {
        Encoder_ResetSpeedMeasurement();
        return;
    }

    elapsed =
        (uint32_t)(now - speed_last_tick);

    if (elapsed < ENCODER_SPEED_PERIOD_MS)
    {
        return;
    }

    current_count =
        Encoder_GetRawCount();

    /*
     * 使用无符号减法后转换为有符号数，
     * 可以处理TIM2计数器正常的溢出和反向计数。
     */
    delta_count =
        (int32_t)(
            current_count -
            speed_last_count);

    /*
     * rpm =
     * 计数变化量 × 60000
     * --------------------
     * 每圈计数 × 实际间隔ms
     */
    numerator =
        (int64_t)delta_count * 60000LL;

    denominator =
        (int64_t)ENCODER_COUNTS_PER_REV *
        (int64_t)elapsed;

    new_speed_rpm =
        (int32_t)(
            numerator / denominator);

    /*
     * 简单一阶滤波：
     * 新输出 = 75%旧值 + 25%新测量值
     */
    encoder_speed_rpm =
        (int32_t)(
            ((int64_t)encoder_speed_rpm * 3LL +
             (int64_t)new_speed_rpm) /
            4LL);

    speed_last_count = current_count;
    speed_last_tick = now;
}


int32_t Encoder_GetSpeedRpm(void)
{
    return encoder_speed_rpm;
}

float Encoder_GetMechanicalPositionDeg(void)
{
    int32_t relative_count;

    relative_count =
        Encoder_GetRelativePositionCount();

    return ((float)relative_count * 360.0f) /
           (float)ENCODER_COUNTS_PER_REV;
}
float Encoder_GetSingleTurnAngleDeg(void)
{
    int32_t relative_count;
    int32_t single_turn_count;

    relative_count =
        Encoder_GetRelativePositionCount();

    /*
     * 只保留当前机械圈内的计数。
     *
     * 正转超过一圈后重新回到0～3999；
     * 反转时可能暂时得到负余数。
     */
    single_turn_count =
        relative_count %
        (int32_t)ENCODER_COUNTS_PER_REV;

    /*
     * C语言中的负数取余可能得到负值。
     *
     * 例如：
     * -1000 % 4000 = -1000
     *
     * 加上4000以后：
     * -1000 + 4000 = 3000
     *
     * 对应单圈角度270°。
     */
    if (single_turn_count < 0)
    {
        single_turn_count +=
            (int32_t)ENCODER_COUNTS_PER_REV;
    }

    /*
     * 将0～3999计数转换成0～360°。
     *
     * 实际返回范围为：
     * 0° ≤ angle < 360°
     */
    return ((float)single_turn_count *
            360.0f) /
           (float)ENCODER_COUNTS_PER_REV;
}
void Encoder_SetMechanicalZero(void)
{
    /*
     * 只保存当前计数，不修改TIM2->CNT，
     * 因此不会影响Simulink中的FOC电角度。
     */
    position_zero_raw_count =
        Encoder_GetRawCount();
}
int32_t Encoder_GetRelativePositionCount(void)
{
    uint32_t current_raw_count;

    current_raw_count =
        Encoder_GetRawCount();

    /*
     * 先进行无符号减法，再转换为有符号数，
     * 可以正常处理TIM2的32位计数器回绕。
     */
    return (int32_t)(
        current_raw_count -
        position_zero_raw_count);
}
