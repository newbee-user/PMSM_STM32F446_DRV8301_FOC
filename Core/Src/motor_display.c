#include "motor_display.h"

#include "OLED.h"
#include "motor_control.h"
#include "drv8301.h"

#include <stdint.h>
#include <stdio.h>


/* 下一次需要更新的OLED行，范围1～4 */
static uint8_t next_display_line = 1U;
/*
 * 0：正常页面
 * 1：软件过流页面
 * 2：DRV8301故障页面
 * 3：电机堵转页面
 * 4：电机超速页面
 */
static uint8_t last_display_mode = 0xFFU;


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


//故障文字转换函数
static const char *MotorDisplay_GetDriverFaultText(
    const DRV8301_FaultStatus *Fault)
{
    if (Fault->overtemperature_shutdown != 0U)
    {
        return "OVER TEMP STOP";
    }

    if (Fault->gvdd_uv != 0U)
    {
        return "GVDD UNDERVOLT";
    }

    if (Fault->pvdd_uv != 0U)
    {
        return "PVDD UNDERVOLT";
    }

    if (Fault->gvdd_ov != 0U)
    {
        return "GVDD OVERVOLT";
    }

    if (Fault->fet_ha_overcurrent != 0U)
    {
        return "MOS OC A-HIGH";
    }

    if (Fault->fet_la_overcurrent != 0U)
    {
        return "MOS OC A-LOW";
    }

    if (Fault->fet_hb_overcurrent != 0U)
    {
        return "MOS OC B-HIGH";
    }

    if (Fault->fet_lb_overcurrent != 0U)
    {
        return "MOS OC B-LOW";
    }

    if (Fault->fet_hc_overcurrent != 0U)
    {
        return "MOS OC C-HIGH";
    }

    if (Fault->fet_lc_overcurrent != 0U)
    {
        return "MOS OC C-LOW";
    }

    if (Fault->overtemperature_warning != 0U)
    {
        return "OVER TEMP WARN";
    }

    return "UNKNOWN FAULT";
}


void MotorDisplay_Init(void)
{
    OLED_Init();
    next_display_line = 1U;
	last_display_mode = 0xFFU;
}


/*
 * 每次调用只更新一行。
 * 连续调用4次后完成整屏更新。
 */
void MotorDisplay_Update(void)
{
    MotorControl_Status Status;
    DRV8301_FaultStatus DriverFault;

    char Text[17];
    uint32_t BusMv;
    uint8_t DisplayMode;
    uint8_t DriverStatusValid;

    MotorControl_GetStatus(&Status);

    BusMv = (uint32_t)(
        Status.bus_voltage * 1000.0f + 0.5f);

    /*
     * 驱动芯片故障优先级最高，
     * 软件电流保护其次。
     */
    if (Status.driver_fault != 0U)
	{
		/* DRV8301硬件故障 */
		DisplayMode = 2U;
	}
	else if (Status.current_trip != 0U)
	{
		/* 软件过流故障 */
		DisplayMode = 1U;
	}
	else if (Status.overspeed_fault != 0U)
	{
		DisplayMode = 4U;
	}
	
	else if (Status.stall_fault != 0U)
	{
		/* 电机堵转故障 */
		DisplayMode = 3U;
	}
	else
	{
		/* 正常显示 */
		DisplayMode = 0U;
	}

    /*
     * 页面类型发生变化时，
     * 从第一行开始刷新新页面。
     */
    if (DisplayMode != last_display_mode)
    {
        next_display_line = 1U;
        last_display_mode = DisplayMode;
    }

    if (DisplayMode == 2U)
    {
        /* DRV8301硬件故障页面 */
        DriverStatusValid =
            MotorControl_GetDriverFaultStatus(
                &DriverFault);

        switch (next_display_line)
        {
            case 1U:
                (void)snprintf(
                    Text,
                    sizeof(Text),
                    "FAULT:DRV8301");
                break;

            case 2U:
                if (DriverStatusValid != 0U)
                {
                    (void)snprintf(
                        Text,
                        sizeof(Text),
                        "S1:%03X S2:%03X",
                        (unsigned int)DriverFault.status1,
                        (unsigned int)DriverFault.status2);
                }
                else
                {
                    (void)snprintf(
                        Text,
                        sizeof(Text),
                        "READING STATUS");
                }
                break;

            case 3U:
                if (DriverStatusValid != 0U)
                {
                    (void)snprintf(
                        Text,
                        sizeof(Text),
                        "%s",
                        MotorDisplay_GetDriverFaultText(
                            &DriverFault));
                }
                else
                {
                    Text[0] = '\0';
                }
                break;

            case 4U:
            default:
                (void)snprintf(
                    Text,
                    sizeof(Text),
                    "CHECK THEN CLEAR");
                break;
        }
    }
    else if (DisplayMode == 1U)
    {
        /* 软件过流故障页面 */
        switch (next_display_line)
        {
            case 1U:
                (void)snprintf(
                    Text,
                    sizeof(Text),
                    "FAULT:CURRENT");
                break;

            case 2U:
                (void)snprintf(
                    Text,
                    sizeof(Text),
                    "SOFTWARE OC TRIP");
                break;

            case 3U:
                (void)snprintf(
                    Text,
                    sizeof(Text),
                    "R:%5d A:%5d",
                    (int)Status.reference_rpm,
                    (int)Status.actual_rpm);
                break;

            case 4U:
            default:
                (void)snprintf(
                    Text,
                    sizeof(Text),
                    "CHECK THEN CLEAR");
                break;
        }
    }
	else if (DisplayMode == 3U)
	{
		/* 电机堵转故障页面 */
		switch (next_display_line)
		{
			case 1U:
				(void)snprintf(
					Text,
					sizeof(Text),
					"FAULT:STALL");
				break;

			case 2U:
				(void)snprintf(
					Text,
					sizeof(Text),
					"MOTOR BLOCKED");
				break;

			case 3U:
				(void)snprintf(
					Text,
					sizeof(Text),
					"CHECK LOAD/AXIS");
				break;

			case 4U:
			default:
				(void)snprintf(
					Text,
					sizeof(Text),
					"SEND CLEAR");
				break;
		}
	}
	else if (DisplayMode == 4U)
	{
		/* 电机超速故障页面 */
		switch (next_display_line)
		{
			case 1U:
				(void)snprintf(
					Text,
					sizeof(Text),
					"FAULT:OVERSPEED");
				break;

			case 2U:
				(void)snprintf(
					Text,
					sizeof(Text),
					"SPEED TOO HIGH");
				break;

			case 3U:
				(void)snprintf(
					Text,
					sizeof(Text),
					"CHECK ENCODER");
				break;

			case 4U:
			default:
				(void)snprintf(
					Text,
					sizeof(Text),
					"SEND CLEAR");
				break;
		}
	}
    else
    {
        /* 正常运行页面 */
        switch (next_display_line)
        {
            case 1U:
                (void)snprintf(
                    Text,
                    sizeof(Text),
                    "TGT:%6d RPM",
                    (int)Status.target_rpm);
                break;

            case 2U:
                (void)snprintf(
                    Text,
                    sizeof(Text),
                    "R:%5d A:%5d",
                    (int)Status.reference_rpm,
                    (int)Status.actual_rpm);
                break;

            case 3U:
                (void)snprintf(
                    Text,
                    sizeof(Text),
                    "B:%5lumV S:%u",
                    (unsigned long)BusMv,
                    (unsigned int)Status.model_state);
                break;

            case 4U:
            default:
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
