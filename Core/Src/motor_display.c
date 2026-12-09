#include "motor_display.h"

#include "OLED.h"
#include "motor_control.h"

#include <stdint.h>
#include <stdio.h>


/* 下一次需要更新的OLED行，范围1～4 */
static uint8_t next_display_line = 1U;


/*
 * 显示一整行文字。
 * 不足16个字符的部分使用空格覆盖，
 * 防止旧的字符残留。
 */
static void MotorDisplay_WriteLine(
    uint8_t Line,
    const char *Text)
{
    char Buffer[17];
    uint8_t i;

    /* 先把一整行填充为空格 */
    for (i = 0U; i < 16U; i++)
    {
        Buffer[i] = ' ';
    }

    Buffer[16] = '\0';

    /* 将新内容复制进16字符缓冲区 */
    for (i = 0U;
         (i < 16U) && (Text[i] != '\0');
         i++)
    {
        Buffer[i] = Text[i];
    }

    OLED_ShowString(Line, 1U, Buffer);
}


void MotorDisplay_Init(void)
{
    OLED_Init();
    next_display_line = 1U;
}


/*
 * 每次调用只更新一行。
 * 连续调用4次后完成整屏更新。
 */
void MotorDisplay_Update(void)
{
    MotorControl_Status Status;
    char Text[17];
    uint32_t BusMv;

    MotorControl_GetStatus(&Status);

    BusMv = (uint32_t)(
        Status.bus_voltage * 1000.0f + 0.5f);

    switch (next_display_line)
    {
        case 1U:
            /*
             * 例如：
             * TGT:  1000 RPM
             */
            (void)snprintf(
                Text,
                sizeof(Text),
                "TGT:%6d RPM",
                (int)Status.target_rpm);
            break;

        case 2U:
            /*
             * R：当前斜坡参考转速
             * A：实际转速
             */
            (void)snprintf(
                Text,
                sizeof(Text),
                "R:%5d A:%5d",
                (int)Status.reference_rpm,
                (int)Status.actual_rpm);
            break;

        case 3U:
            /*
             * B：母线电压，单位mV
             * S：Simulink模型状态
             */
            (void)snprintf(
                Text,
                sizeof(Text),
                "B:%5lumV S:%u",
                (unsigned long)BusMv,
                (unsigned int)Status.model_state);
            break;

        case 4U:
        default:
            /*
             * RUN：运行请求
             * PWM：TIM1主输出
             * F第一位：DRV8301故障
             * F第二位：软件过流
             */
            (void)snprintf(
                Text,
                sizeof(Text),
                "RUN:%u PWM:%u F:%u%u",
                (unsigned int)Status.run_requested,
                (unsigned int)Status.pwm_enabled,
                (unsigned int)Status.driver_fault,
                (unsigned int)Status.current_trip);
            break;
    }

    MotorDisplay_WriteLine(
        next_display_line,
        Text);

    next_display_line++;

    if (next_display_line > 4U)
    {
        next_display_line = 1U;
    }
}
