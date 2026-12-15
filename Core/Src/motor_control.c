#include "motor_control.h"
#include "encoder.h"
#include "PMSM_MC.h"
#include "motor_adc.h"

#include "drv8301.h"
#include "motor_pwm.h"
#include <string.h>
#include "main.h"
#include <math.h>  /* fabsf 求浮点绝对值，sqrtf 求浮点平方根 */


/* 24V系统的临时运行电压范围，单位V */
#define MOTOR_BUS_MIN_VOLTAGE_V    18.0f
#define MOTOR_BUS_MAX_VOLTAGE_V    28.0f

#define MOTOR_CAL_TIMEOUT_MS    200U
/* 软件集成阶段保持为0 */
#define MOTOR_PWM_OUTPUT_ALLOWED    1U


/* 首次空载对齐阶段：相电流瞬时值的临时停机门限，单位 A */
#define MOTOR_ALIGN_CURRENT_TRIP_A    1.5f   /* 转子对齐阶段 */
#define MOTOR_RUN_CURRENT_TRIP_A      1.5f   /* 正常运行阶段，暂沿用调试值 */


/* 软件调试门限：连续 2 ms 没有收到有效的双ADC采样 */
#define MOTOR_CURRENT_SAMPLE_TIMEOUT_MS    2U

#define MOTOR_ALIGNMENT_ONLY    0U

/* 堵转判断参数 */
#define MOTOR_STALL_MIN_REFERENCE_RPM   300
#define MOTOR_STALL_MAX_ACTUAL_RPM       50
#define MOTOR_STALL_TIMEOUT_MS          800U

/* 设置机械零点时允许的最大残余转速 */
#define MOTOR_ZERO_MAX_SPEED_RPM    5



//代表：
//当前测试最高限制为±1000 rpm；
//每10 ms调整一次；(下面10U改为1U，代表斜坡函数1ms改动5rpm)
//每次调整5 rpm；
//加减速斜率约为500 rpm/s。
#define MOTOR_TEST_SPEED_LIMIT_RPM    3000
#define MOTOR_SPEED_RAMP_PERIOD_MS    1U


/* 超速保护参数：当前命令上限1000 rpm，留20%余量 */
#define MOTOR_OVERSPEED_TRIP_RPM       3300
#define MOTOR_OVERSPEED_TIMEOUT_MS       100U


#define MOTOR_SPEED_RAMP_STEP_RPM     5

#define MOTOR_START_SPEED_RPM    100

#define MOTOR_BUS_TIMEOUT_MS  50U


	/* 位置环每10ms运行一次，即100Hz */
#define MOTOR_POSITION_LOOP_PERIOD_MS       10U

/* 位置误差每1°产生2rpm速度指令 */
#define MOTOR_POSITION_KP_RPM_PER_DEG       2.0f

/* 位置模式初期最高只允许300rpm */
#define MOTOR_POSITION_SPEED_LIMIT_RPM      300

/* 位置误差进入±1°后，速度指令设为0 */
#define MOTOR_POSITION_TOLERANCE_DEG        1.0f

/* 位置轨迹的最高规划转速，单位 rpm。
 * 行程足够长时，规划速度最高达到 100 rpm；
 * 行程较短时，会提前减速，峰值可以低于 100 rpm。
 */
#define POSITION_PROFILE_MAX_RPM       100.0f

/* 位置轨迹的加速度和减速度幅值，单位 rpm/s。
 * 设为 500 rpm/s，表示在匀加速阶段，每经过 10 ms，
 * 规划转速增加 5 rpm；匀减速阶段按相同幅值下降。
 */
#define POSITION_PROFILE_ACCEL_RPM_S   500.0f
#define MOTOR_POSITION_ARRIVAL_MAX_RPM  5  /* 到位判定允许的最大实际转速 */



static volatile uint32_t last_current_sample_tick = 0U;
static volatile uint8_t current_sample_received = 0U;

/* 软件检测到相电流异常后置1，目前复位后清除 */
static volatile uint8_t current_trip_latched = 0U;

static uint32_t calibration_start_tick = 0U;
static uint8_t calibration_pending = 0U;

/* 一旦检测到故障就置 1，本阶段仅在系统复位后清零 */
static volatile uint8_t driver_fault_latched = 0U;

/* 堵转故障锁存 */
static volatile uint8_t stall_fault_latched = 0U;

/* 堵转计时状态 */
static uint8_t stall_timer_active = 0U;
static uint32_t stall_start_tick = 0U;


/* 超速故障锁存 */
static volatile uint8_t overspeed_fault_latched = 0U;

/* 超速持续时间判断 */
static uint8_t overspeed_timer_active = 0U;
static uint32_t overspeed_start_tick = 0U;

/* 最近一次DRV8301硬件故障详情 */
static DRV8301_FaultStatus latest_driver_fault_status;

/* 是否已经成功读取到故障详情 */
static volatile uint8_t driver_fault_status_valid = 0U;


/* 应用层收到有效采样的累计次数 */
static volatile uint32_t current_sample_callback_count = 0U;

/* 保存最近一次读取成功的母线电压，单位V */
static volatile float latest_bus_voltage = 0.0f;


static volatile uint32_t last_bus_success_tick = 0U;//保存最近一次读取成功的毫秒时刻
static volatile uint8_t bus_sample_received = 0U;//用来区分“上电后还没读到过数据”和“已经成功读到过数据”。

static volatile uint8_t bus_sample_fresh = 0U;

/* 软件运行请求：0=停止，1=请求运行 */
static volatile uint8_t control_run_requested = 0U;

/* DRV8301是否已完成配置及读回检查 */
static volatile uint8_t driver_config_ready = 0U;

static volatile int16_t speed_target_rpm = 0;
static uint32_t last_speed_ramp_tick = 0U;

/* 正在执行正常减速停机 */
static volatile uint8_t normal_stop_in_progress = 0U;

volatile MotorControl_CurrentTripSnapshot
    current_trip_snapshot = {0};
	
/* 1：当前处于位置控制模式 */
static volatile uint8_t position_control_enabled = 0U;

/* 相对于ZERO零点的目标累计机械角度 */
static volatile int32_t position_target_deg = 0;

/* 上一次位置环运行时间 */
static uint32_t last_position_control_tick = 0U;	
/* ==================== 位置轨迹规划状态 ==================== */

/* 保存本次轨迹的起点、终点、方向、峰值速度和各段时间。 */
static PositionProfile position_profile;

/* 收到新位置命令后置 1，建立好新轨迹后清 0。 */
static uint8_t position_profile_pending = 0U;

/* 轨迹开始时的 HAL_GetTick()，用来计算整段运动的累计时间。 */
static uint32_t position_profile_start_tick = 0U;

/* 当前这一拍应该到达的机械角度，后续用于计算位置误差。 */
static float position_reference_deg = 0.0f;

/* 当前这一拍的规划转速，后续作为速度前馈。 */
static float position_feedforward_rpm = 0.0f;
/* 1 表示本次轨迹已走完，接下来仍需检查实际位置和转速。 */
static volatile uint8_t position_profile_done = 0U;

	
	
	/*
 * 调试用停机原因：
 * 0：没有异常停机
 * 1：DRV8301故障
 * 2：电流转换失败
 * 3：母线采样超时
 * 4：母线电压越界
 * 5：驱动器未准备好
 * 6：软件过流
 * 7：模型校准失败
 * 8：PWM占空比无效
 * 9：电流采样超时
 */
volatile uint8_t motor_stop_reason = 0U;


/*
 * 复位当前版本模型的内部状态。
 * 调用前必须停止控制计算，并关闭功率输出。
 * 仅用于初始化或后续启动准备，不在每次采样中调用。
 */
static void MotorControl_ResetModel(void)
{
    /* 清除模型中间信号和历史状态 */
    memset(&PMSM_MC_B, 0, sizeof(PMSM_MC_B));
    memset(&PMSM_MC_DW, 0, sizeof(PMSM_MC_DW));

    /* 复位模型时间和错误状态 */
    PMSM_MC_M->Timing.clockTick0 = 0U;
    rtmSetErrorStatus(PMSM_MC_M, NULL);

    /* 恢复模型要求的初始值 */
    PMSM_MC_initialize();
	
	/* 模型初始化后，默认不允许运行 */
	MotorRunEnable = 0U;

    /* 清除目标转速和上一次计算结果 */
    MotorSpdRef = 0;
    MotorActSpd = 0.0f;

    UVoltage_PWM = 0.0f;
    VVoltage_PWM = 0.0f;
    WVoltage_PWM = 0.0f;
    SD_MosCtr = 0U;
}

/*
 * 请求启动软件控制流程。
 * 只允许在主循环中调用，不在中断中调用。
 * 本函数不使能驱动板，也不打开PWM功率输出。
 */
HAL_StatusTypeDef MotorControl_RequestStart(int16_t speed_rpm)
{
    uint32_t primask;
    HAL_StatusTypeDef status;
	

    /* 零转速不作为启动请求 */
	if ((speed_rpm == 0) ||
		(speed_rpm > MOTOR_TEST_SPEED_LIMIT_RPM) ||
		(speed_rpm < -MOTOR_TEST_SPEED_LIMIT_RPM))
	{
		return HAL_ERROR;
	}

    /* 已有运行请求时，不重复复位模型 */
    if (control_run_requested != 0U)
    {
        return HAL_BUSY;
    }

    /* 检查故障、零偏和母线条件 */
    status = MotorControl_CheckStartConditions();

    if (status != HAL_OK)
    {
        return status;
    }

    /* 准备期间保持功率输出关闭 */
    MotorPWM_DisableOutputs();

    /*
     * 当前运行请求为0，采样中断不会执行模型step，
     * 因此可以在主循环中复位模型内部状态。
     */
    /*
	* Switch=0：上电后的初始状态，第一次启动需要执行校准；
	* Switch=4：已经完成校准后的停止状态，再启动不需要重新校准；
	* 其他状态：说明上次没有正常停止，重新复位模型更安全。
	*/
	if ((PMSM_MC_B.Switch != 0U) &&
		(PMSM_MC_B.Switch != 4U))
	{
		MotorControl_ResetModel();
	}

	/* 提交启动请求之前暂时保持模型停止 */
	MotorRunEnable = 0U;

    /*
     * 再次检查，并提交启动请求。
     * 防止模型复位期间出现故障后，仍然接受启动。
     */
    primask = __get_PRIMASK();
    __disable_irq();

    status = MotorControl_CheckStartConditions();

    if (status == HAL_OK)
    {
        /*
		* 启动时先保持零速。
		* 完成编码器对齐并进入Switch=5后，再逐渐升到目标值。
		*/
		/* 保存最终目标转速 */
		speed_target_rpm = speed_rpm;

		
		MotorSpdRef = 0;

		last_speed_ramp_tick = HAL_GetTick();
		
		/* 新一次启动，清除上一次调试原因 */
		motor_stop_reason = 0U;
		/*
		* 允许Simulink状态机运行：
		* 第一次启动会从状态0进入校准；
		* 正常停机后再启动会从状态4直接进入状态5。
		*/
		MotorRunEnable = 1U;
		control_run_requested = 1U;
	}

    __set_PRIMASK(primask);

    return status;
}

void MotorControl_Init(void)
{
    /* 上电初始化阶段，保持停止 */
    MotorControl_Stop();

    /* 完整复位模型内部状态 */
    MotorControl_ResetModel();

    /* 给模型提供当前编码器计数 */
    Ecode_Cnt = Encoder_GetCount();
}

void MotorControl_UpdateInputs(void)
{
    /* 硬件计数传给模型 */
    Ecode_Cnt = Encoder_GetCount();

    /*
     * 后续在这里补充：
     * ACurrent_Sample
     * BCurrent_Sample
     * CCurrent_Sample
     * VBus_Sample
     */
}

/* 将两相ADC原始值转换为三相电流，更新算法输入 */
HAL_StatusTypeDef MotorControl_UpdatePhaseCurrents(
    uint16_t raw_u,
    uint16_t raw_v)
{
    MotorADC_PhaseCurrents currents;
    HAL_StatusTypeDef status;

    status = MotorADC_ConvertPhaseCurrents(
                 raw_u,
                 raw_v,
                 &currents);

    if (status != HAL_OK)
    {
        /* 零偏未准备好等情况下，不更新算法输入 */
        return status;
    }

    /* 单位：A，与Simulink算法输入保持一致 */
    ACurrent_Sample = currents.iu;
    BCurrent_Sample = currents.iv;
    CCurrent_Sample = currents.iw;

    return HAL_OK;
}


static void MotorControl_CaptureCurrentTripSnapshot(void)
{
    /*
     * 必须在MotorControl_Stop()之前调用，
     * 否则参考速度和运行状态可能已经被清除。
     */
    current_trip_snapshot.ia = ACurrent_Sample;
    current_trip_snapshot.ib = BCurrent_Sample;
    current_trip_snapshot.ic = CCurrent_Sample;

    current_trip_snapshot.bus_voltage =
        VBus_Sample;

    current_trip_snapshot.reference_rpm =
        (int16_t)MotorSpdRef;

    current_trip_snapshot.actual_rpm =
    (int16_t)Encoder_GetSpeedRpm();

    current_trip_snapshot.model_state =
        (uint8_t)PMSM_MC_B.Switch;

    current_trip_snapshot.valid = 1U;
}

/* 由ADC采样中断调用，运行频率约16kHz */
void MotorADC_InjectedSampleCallback(
    uint16_t raw_u,
    uint16_t raw_v)
{
	float current_trip_a;
	uint32_t now;
    /* 先计数，即使未校准，也能验证回调已进入 */
    current_sample_callback_count++;
	now = HAL_GetTick();                /* 读取当前毫秒数 */
    last_current_sample_tick = now;     /* 记录最近一次有效电流采样的时刻 */
    current_sample_received = 1U;       /* 标记已经收到过有效采样 */
	
	
	/* 驱动配置完成后，持续监测FAULT并锁存故障 */
	if ((driver_config_ready != 0U) &&
		(DRV8301_IsFaultActive() != 0U))
	{
		driver_fault_latched = 1U;
	}
	if (driver_fault_latched != 0U)
	{
		motor_stop_reason = 1U;
		MotorControl_Stop();
		return;
	}
	
	/* 新增：更新算法使用的编码器计数 */
    Ecode_Cnt = Encoder_GetCount();
	


	if ((bus_sample_received != 0U) &&
		((uint32_t)(now - last_bus_success_tick) < MOTOR_BUS_TIMEOUT_MS))
	{
		VBus_Sample = latest_bus_voltage;
		bus_sample_fresh = 1U;
	}
	else
	{
		bus_sample_fresh = 0U;
	}

	/* 电流换算失败：关闭功率输出，结束本次处理 */
	if (MotorControl_UpdatePhaseCurrents(raw_u, raw_v)
		!= HAL_OK)
	{
		motor_stop_reason = 2U;
		MotorControl_Stop();
		return;
	}

	/* 母线数据尚未收到或已超时：关闭功率输出 */
	if (bus_sample_fresh == 0U)
	{
		motor_stop_reason = 3U;
		MotorControl_Stop();
		return;
	}
	
	/* 母线电压超出允许范围，撤销运行请求并关闭输出 */
	if (!((VBus_Sample >= MOTOR_BUS_MIN_VOLTAGE_V) &&
		(VBus_Sample <= MOTOR_BUS_MAX_VOLTAGE_V)))
	{
		motor_stop_reason = 4U;
		MotorControl_Stop();
		return;
	}
	/* 驱动尚未配置完成，不允许执行控制算法 */
	if (driver_config_ready == 0U)
	{
		motor_stop_reason = 5U;
		MotorControl_Stop();
		return;
	}
	
	
	
	/*
	 * 只有存在运行请求时，才执行软件过流保护。
	 * 停止状态不进行过流判断，避免零点噪声误触发。
	 */
	if (control_run_requested != 0U)
	{
		/* Switch == 5 表示模型已进入正常闭环运行 */
		if (PMSM_MC_B.Switch == 5U)
		{
			current_trip_a = MOTOR_RUN_CURRENT_TRIP_A;
		}
		else
		{
			current_trip_a = MOTOR_ALIGN_CURRENT_TRIP_A;
		}

		/* 任意一相超过允许范围，锁存故障并立即停机 */
		if (!((ACurrent_Sample >= -current_trip_a) &&
			  (ACurrent_Sample <=  current_trip_a) &&
			  (BCurrent_Sample >= -current_trip_a) &&
			  (BCurrent_Sample <=  current_trip_a) &&
			  (CCurrent_Sample >= -current_trip_a) &&
			  (CCurrent_Sample <=  current_trip_a)))
		{
			/*
			 * 只保存第一次过流的数据，
			 * 防止后续采样覆盖故障现场。
			 */
			if (current_trip_latched == 0U)
			{
				MotorControl_CaptureCurrentTripSnapshot();
			}

			current_trip_latched = 1U;
			motor_stop_reason = 6U;

			MotorControl_Stop();
			return;
		}
	}


	/*
	 * 无论电机运行还是停止，都持续执行模型。
	 *
	 * 停止状态下：
	 * MotorRunEnable = 0；
	 * 模型保持或进入Switch = 4；
	 * 但内部编码器测速仍然持续更新。
	 */
	PMSM_MC_step();


	/*
	 * 当前没有运行请求：
	 * 模型可以继续计算和更新编码器测速，
	 * 但必须保证TIM1主输出关闭。
	 */
	if (control_run_requested == 0U)
	{
		MotorPWM_DisableOutputs();
		return;
	}
	/* 新增：模型进入 CalFailed，结束本次启动请求 */
	if (PMSM_MC_B.Switch == 3U)
	{
		motor_stop_reason = 7U;
		MotorControl_Stop();
		return;
	}
	
//	/* 模型已经完成正常停机，清除应用层运行状态 */
//	if (PMSM_MC_B.Switch == 4U)
//	{
//		MotorControl_Stop();
//		return;
//	}
//	
//	
	/*
	* 首次上电测试只执行编码器对齐。
	* Switch == 5 表示对齐成功，即将进入正常闭环。
	*/
	if ((MOTOR_ALIGNMENT_ONLY != 0U) &&
		(PMSM_MC_B.Switch == 5U))
	{
		MotorControl_Stop();
		return;
	}
	

	/* 模型未允许功率输出：保持 PWM 关闭 */
	//SD_MosCtr算法输出的功率输出使能信号，不是电机转速
	if (SD_MosCtr == 0U)
	{
		MotorPWM_DisableOutputs();
		return;
	}

	/* 将算法计算的三相占空比写入 PWM 比较寄存器 */
	if (MotorPWM_SetDuty(
			UVoltage_PWM,
			VVoltage_PWM,
			WVoltage_PWM) != HAL_OK)
	{
		motor_stop_reason = 8U;
		/* 占空比无效或定时器配置异常，撤销运行请求 */
		MotorControl_Stop();
		return;
	}

	/* 前面的故障、采样、运行请求及SD_MosCtr检查均已通过 */
	if (MOTOR_PWM_OUTPUT_ALLOWED != 0U)
	{
		MotorPWM_RequestOutputs();
	}

	/*
	* 本步只更新比较寄存器。
	* 尚未开启 TIM1 的功率输出。
	*/

	/*
	* 算法结果保存在：
	* UVoltage_PWM
	* VVoltage_PWM
	* WVoltage_PWM
	* SD_MosCtr
	*
	* 下一步再处理这些输出。
	*/
}

//在 motor_control.c 中增加读取函数
uint32_t MotorControl_GetCurrentSampleCount(void)
{
    return current_sample_callback_count;
}


/* 主循环调用：换算并保存母线电压 */
HAL_StatusTypeDef MotorControl_UpdateBusVoltage(uint16_t raw)
{
    float voltage;
    uint32_t tick;
    uint32_t primask;

    if (raw > 4095U)
    {
        return HAL_ERROR;
    }

    voltage = MotorADC_BusRawToVoltage(raw);
    tick = HAL_GetTick();

    /* 保证采样回调看到的电压和时间属于同一次更新 */
    primask = __get_PRIMASK();
    __disable_irq();

    latest_bus_voltage = voltage;
    last_bus_success_tick = tick;
    bus_sample_received = 1U;

    __set_PRIMASK(primask);

    return HAL_OK;
}

/* 撤销运行请求，并关闭功率输出 */
void MotorControl_Stop(void)
{
    uint32_t primask = __get_PRIMASK();

    __disable_irq();
	
	/* 无论正常停机还是故障停机，都取消模型运行许可 */
	MotorRunEnable = 0U;

    control_run_requested = 0U;
	speed_target_rpm = 0;
	MotorSpdRef = 0;
	normal_stop_in_progress = 0U;
	position_control_enabled = 0U;
	position_profile_done = 0U;  /* 新增：退出位置模式，清除轨迹结束标志 */

	MotorPWM_DisableOutputs();

    __set_PRIMASK(primask);
}

/* 请求正常停机：先通过速度斜坡降到0 */
void MotorControl_RequestNormalStop(void)
{
	/* STOP同时退出位置控制模式 */
    position_control_enabled = 0U;
	position_profile_done = 0U;  /* 新增：退出位置模式，清除轨迹结束标志 */

    if (control_run_requested == 0U)
    {
        return;
    }

    /* 当前没有运行，不需要处理 */
    if (control_run_requested == 0U)
    {
        return;
    }

    /*
     * 已进入正常闭环运行：
     * 将最终目标改为0，由速度斜坡逐渐减速。
     */
    if (PMSM_MC_B.Switch == 5U)
    {
		/* 通知速度斜坡逐渐减速到0 */
        normal_stop_in_progress = 1U;
        speed_target_rpm = 0;
    }
    else
    {
        /*
         * 如果仍在对齐或其他启动阶段，
         * 无法执行正常减速，直接关闭输出。
         */
        MotorControl_Stop();
    }
}

/* 结束本次驱动准备，关闭驱动并作废本次配置和零偏 */
void MotorControl_ShutdownDriver(void)
{
    /* 先撤销运行请求，关闭TIM1功率输出 */
    MotorControl_Stop();

    /* 先作废就绪状态，再拉低EN_GATE。
     * 这样采样回调不会把主动关闭驱动当成新的运行故障。 */
    driver_config_ready = 0U;
    HAL_GPIO_WritePin(EN_GATE_GPIO_Port, EN_GATE_Pin, GPIO_PIN_RESET);

    /* 结束本次校准，作废可能已收集的零偏 */
    MotorADC_ResetCurrentOffsets();
    calibration_pending = 0U;
}


/* 检查目前已接入的软件启动条件，不开启输出 */
//意思就是收到母线采样电压，数据正常，并且完成了零篇校准，也没有故障
/* 检查启动条件，但不打开PWM输出 */
/* 检查目前已接入的软件启动条件，不开启输出 */
HAL_StatusTypeDef MotorControl_CheckStartConditions(void)
{
    uint32_t primask;
    uint32_t now;
    uint32_t bus_tick;
    float bus_voltage;
    uint8_t bus_received;
	
	uint8_t stall_fault;       /* 堵转故障锁存快照 */
    uint8_t fault_latched;
    uint8_t current_trip;       /* 新增：软件过流锁存快照 */
    uint8_t driver_ready;
	uint8_t overspeed_fault;

    /* 取出一组一致的状态快照 */
    primask = __get_PRIMASK();
    __disable_irq();

    bus_voltage = latest_bus_voltage;
    bus_tick = last_bus_success_tick;
    bus_received = bus_sample_received;
    fault_latched = driver_fault_latched;
    current_trip = current_trip_latched;  /* 新增 */
	stall_fault = stall_fault_latched;
	overspeed_fault = overspeed_fault_latched;
    driver_ready = driver_config_ready;

    __set_PRIMASK(primask);

    /*
     * 以下任意故障存在，都拒绝启动：
     * 1. DRV8301故障已经锁存；
     * 2. 软件过流已经锁存；
     * 3. FAULT引脚当前仍然有效。
     */
    if ((fault_latched != 0U) ||
		(current_trip != 0U) ||
		(stall_fault != 0U) ||
		(overspeed_fault != 0U) ||
		(DRV8301_IsFaultActive() != 0U))
	{
		return HAL_ERROR;
	}

    /* 尚未完成真实电流零偏校准 */
    if ((calibration_pending != 0U) ||
        (MotorADC_CurrentOffsetsReady() == 0U))
    {
        return HAL_ERROR;
    }

    /* 尚未收到母线采样 */
    if (bus_received == 0U)
    {
        return HAL_ERROR;
    }

    {
        uint32_t current_tick =
            last_current_sample_tick;

        now = HAL_GetTick();

        /* 尚未收到电流采样，或者电流采样已经超时 */
        if ((current_sample_received == 0U) ||
            ((uint32_t)(now - current_tick) >=
             MOTOR_CURRENT_SAMPLE_TIMEOUT_MS))
        {
            return HAL_ERROR;
        }
    }

    now = HAL_GetTick();

    /* 母线采样已经超时 */
    if ((uint32_t)(now - bus_tick) >=
        MOTOR_BUS_TIMEOUT_MS)
    {
        return HAL_ERROR;
    }

    /* 母线电压不在允许范围内，同时拒绝NaN */
    if (!((bus_voltage >= MOTOR_BUS_MIN_VOLTAGE_V) &&
          (bus_voltage <= MOTOR_BUS_MAX_VOLTAGE_V)))
    {
        return HAL_ERROR;
    }

    /* 驱动配置尚未成功，不接受启动请求 */
    if (driver_ready == 0U)
    {
        return HAL_ERROR;
    }

    return HAL_OK;
}


/*
 * 配置驱动芯片。
 * 仅在主循环或上电准备流程中调用，不在中断中调用。
 * 调用前应已完成驱动供电、EN_GATE使能和稳定等待。
 */
/* 主循环调用：母线供电稳定后，使能并配置DRV8301 */
HAL_StatusTypeDef MotorControl_ConfigureDriver(void)
{
    HAL_StatusTypeDef status;

    /* 运行中，或本次上电已经配置过，拒绝重复配置 */
    if ((control_run_requested != 0U) || (driver_config_ready != 0U))
    {
        return HAL_BUSY;
    }

    /* 准备驱动期间保持三相PWM输出关闭 */
    MotorControl_Stop();

    /* 已锁存故障时，禁止使能驱动 */
    if (driver_fault_latched != 0U)
    {
        return HAL_ERROR;
    }

    /* 先确认已经读到近期的母线电压 */
    if ((bus_sample_received == 0U) ||
        ((uint32_t)(HAL_GetTick() - last_bus_success_tick)
         >= MOTOR_BUS_TIMEOUT_MS))
    {
        return HAL_ERROR;
    }

    if (!((latest_bus_voltage >= MOTOR_BUS_MIN_VOLTAGE_V) &&
          (latest_bus_voltage <= MOTOR_BUS_MAX_VOLTAGE_V)))
    {
        return HAL_ERROR;
    }

    /* 新一轮驱动配置需要重新采集两相电流零偏 */
    MotorADC_ResetCurrentOffsets();

    /* 选择正常电流采样模式，使能驱动芯片 */
    HAL_GPIO_WritePin(DC_CAL_GPIO_Port, DC_CAL_Pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(EN_GATE_GPIO_Port, EN_GATE_Pin, GPIO_PIN_SET);

    /* EN_GATE拉高之后再等待，随后才能进行SPI配置 */
    HAL_Delay(20U);

    status = DRV8301_Configure();

    /* 芯片已经过了启动等待阶段，此时检查FAULT */
    if (DRV8301_IsFaultActive() != 0U)
    {
        driver_fault_latched = 1U;
        status = HAL_ERROR;
    }

    if (status != HAL_OK)
    {
        /* 配置或故障检查失败，重新拉低EN_GATE */
        HAL_GPIO_WritePin(EN_GATE_GPIO_Port, EN_GATE_Pin, GPIO_PIN_RESET);
        driver_config_ready = 0U;
        return status;
    }

    driver_config_ready = 1U;
    return HAL_OK;
}

/* 主循环调用：驱动已配置、电机静止且相电流为零时，开始采集零偏 */
HAL_StatusTypeDef MotorControl_BeginCurrentCalibration(void)
{
	HAL_StatusTypeDef status;
    /* 运行期间不能把实际相电流当成零偏 */
    if ((control_run_requested != 0U) || (calibration_pending != 0U))
	{
		return HAL_BUSY;
	}

    MotorPWM_DisableOutputs();

    if ((driver_config_ready == 0U) || (driver_fault_latched != 0U))
    {
        return HAL_ERROR;
    }

    if (DRV8301_IsFaultActive() != 0U)
    {
        driver_fault_latched = 1U;
        return HAL_ERROR;
    }

    /* 打开已有的零偏采集开关，从后续ADC中断开始累加 */
    status = MotorADC_BeginOffsetCalibration();

	if (status == HAL_OK)
	{
		calibration_start_tick = HAL_GetTick();
		calibration_pending = 1U;
	}

	return status;
}

/* motor_control.c：主循环在校准期间调用 */
HAL_StatusTypeDef MotorControl_PollCurrentCalibration(void)
{
    if (calibration_pending == 0U)
    {
        return HAL_ERROR;
    }

    if (DRV8301_IsFaultActive() != 0U)
    {
        driver_fault_latched = 1U;
    }

    /* 即使ADC刚好收满，驱动异常时也要作废本次结果 */
    if ((driver_fault_latched != 0U) || (driver_config_ready == 0U))
    {
        MotorControl_Stop();
        MotorADC_ResetCurrentOffsets();
        calibration_pending = 0U;
        return HAL_ERROR;
    }

    if ((uint32_t)(HAL_GetTick() - calibration_start_tick)
        >= MOTOR_CAL_TIMEOUT_MS)
    {
        MotorADC_ResetCurrentOffsets();
        calibration_pending = 0U;
        return HAL_TIMEOUT;
    }

    if (MotorADC_CurrentOffsetsReady() == 0U)
    {
        return HAL_BUSY;    /* 正在采集，下次主循环再查 */
    }

    calibration_pending = 0U;
    return HAL_OK;          /* 两相零偏已保存，本次校准结束 */
}

/* motor_control.c */
void MotorControl_CheckCurrentSampleTimeout(void)
{
    uint32_t primask;

    if (control_run_requested == 0U)
    {
        return;
    }

    primask = __get_PRIMASK();
    __disable_irq();

    if ((current_sample_received == 0U) ||
        ((uint32_t)(HAL_GetTick() - last_current_sample_tick)
         >= MOTOR_CURRENT_SAMPLE_TIMEOUT_MS))
    {
		motor_stop_reason = 9U;
        MotorControl_Stop();
    }

    __set_PRIMASK(primask);
}


//运行中修改目标的函数
HAL_StatusTypeDef MotorControl_SetSpeedTarget(
    int16_t target_rpm)
{
    if ((target_rpm > MOTOR_TEST_SPEED_LIMIT_RPM) ||
        (target_rpm < -MOTOR_TEST_SPEED_LIMIT_RPM))
    {
        return HAL_ERROR;
    }

    if (control_run_requested == 0U)
    {
        return HAL_ERROR;
    }

    speed_target_rpm = target_rpm;

    return HAL_OK;
}


//增加速度斜坡函数
void MotorControl_UpdateSpeedRamp(void)
{
    uint32_t now;
    int16_t current;
    int16_t target;
	
	/*
	 * 已经把MotorRunEnable清零后，
	 * 等待Simulink状态机从状态5进入状态4。
	 */
	if ((normal_stop_in_progress != 0U) &&
		(MotorRunEnable == 0U))
	{
		if (PMSM_MC_B.Switch == 4U)
		{
			/*
			 * 模型已经安全进入停止状态，
			 * 现在才真正关闭控制计算和PWM。
			 */
			MotorControl_Stop();
		}

		return;
	}

    /* 尚未启动或者尚未完成编码器对齐 */
    if ((control_run_requested == 0U) ||
        (PMSM_MC_B.Switch != 5U))
    {
        return;
    }
	

    now = HAL_GetTick();

    if ((uint32_t)(now - last_speed_ramp_tick) <
        MOTOR_SPEED_RAMP_PERIOD_MS)
    {
        return;
    }

    last_speed_ramp_tick = now;

    current = MotorSpdRef;
    target = speed_target_rpm;

    if (current < target)
    {
        if ((int32_t)target - current <=
            MOTOR_SPEED_RAMP_STEP_RPM)
        {
            current = target;
        }
        else
        {
            current += MOTOR_SPEED_RAMP_STEP_RPM;
        }
    }
    else if (current > target)
    {
        if ((int32_t)current - target <=
            MOTOR_SPEED_RAMP_STEP_RPM)
        {
            current = target;
        }
        else
        {
            current -= MOTOR_SPEED_RAMP_STEP_RPM;
        }
    }

    /* 正转切换到反转时，避免向模型写入0 */
    if ((MotorSpdRef > 0) &&
        (target < 0) &&
        (current <= 0))
    {
        current = -1;
    }
    /* 反转切换到正转时，避免向模型写入0 */
    else if ((MotorSpdRef < 0) &&
             (target > 0) &&
             (current >= 0))
    {
        current = 1;
    }

    /*
	* 正常停机过程中，速度斜坡已经降到0，
	* 不再依赖模型状态4，直接完成最终停机。
	*/
	/* 先将本次斜坡计算结果写入模型参考转速 */
	MotorSpdRef = current;

	/*
	 * 正常停机斜坡已经到达0：
	 * 暂时不直接关闭控制计算，
	 * 先通知Simulink状态机进入状态4。
	 */
	if ((normal_stop_in_progress != 0U) &&
		(current == 0))
	{
		MotorRunEnable = 0U;
		return;
	}
}


//增加统一速度命令接口
HAL_StatusTypeDef MotorControl_RequestSpeed(
    int16_t speed_rpm)
{
    if (speed_rpm == 0)
    {
        return HAL_ERROR;
    }
	
	/* 手动速度命令会退出位置控制模式 */
    position_control_enabled = 0U;
	position_profile_done = 0U;  /* 新增：退出位置模式，清除轨迹结束标志 */

    /* 已经运行：只更新目标转速 */
    if (control_run_requested != 0U)
    {
        return MotorControl_SetSpeedTarget(speed_rpm);
    }

    /* 当前停止：执行完整启动流程 */
    return MotorControl_RequestStart(speed_rpm);
}


/* 根据起点和终点计算一段从静止开始、到终点停稳的轨迹。 */
static void PositionProfile_Init(PositionProfile *profile,
                                 float start_deg,
                                 float target_deg)
{
    float displacement_deg = target_deg - start_deg;
    float distance_deg = fabsf(displacement_deg);

    /* 1 rpm = 360° / 60 s = 6°/s，先把单位统一成度和秒。 */
    float max_speed_deg_s = POSITION_PROFILE_MAX_RPM * 6.0f;
    float accel_deg_s2 = POSITION_PROFILE_ACCEL_RPM_S * 6.0f;

    /* 加到最高速度再减到零，两段合计需要的角度。 */
    float accel_decel_deg =
        max_speed_deg_s * max_speed_deg_s / accel_deg_s2;

    profile->start_deg = start_deg;
    profile->target_deg = target_deg;
    profile->direction = (displacement_deg < 0.0f) ? -1.0f : 1.0f;

    if (distance_deg <= accel_decel_deg)
    {
        /* 短行程：加速到一半行程就开始减速，中间没有匀速段。 */
        profile->peak_speed_deg_s = sqrtf(distance_deg * accel_deg_s2);
        profile->cruise_time_s = 0.0f;
    }
    else
    {
        /* 长行程：加到最高速度，走完中间的匀速段，再减速。 */
        profile->peak_speed_deg_s = max_speed_deg_s;
        profile->cruise_time_s =
            (distance_deg - accel_decel_deg) / max_speed_deg_s;
    }

    /* 从 0 加到峰值需要的时间。 */
    profile->accel_time_s = profile->peak_speed_deg_s / accel_deg_s2;
}

/* 按轨迹开始后的累计时间，计算当前的参考角度和规划转速。 */
static uint8_t PositionProfile_Sample(const PositionProfile *profile,
                                   uint32_t elapsed_ms,
                                   float *reference_deg,
                                   float *planned_rpm)
{
    const float accel_deg_s2 = POSITION_PROFILE_ACCEL_RPM_S * 6.0f;
    const float elapsed_s = (float)elapsed_ms * 0.001f;

    /* 先加速，再匀速。匀速结束时开始减速。 */
    const float decel_start_s = profile->accel_time_s
                              + profile->cruise_time_s;

    /* 加减速幅值相同，因此减速时间等于加速时间。 */
    const float end_s = decel_start_s + profile->accel_time_s;

    float angle_deg;
    float speed_deg_s;

    /* 到达或超过规划结束时间后，参考角度保持在终点。 */
    if (elapsed_s >= end_s)
    {
        *reference_deg = profile->target_deg;
        *planned_rpm = 0.0f;
        return 1U;
    }

    if (elapsed_s < profile->accel_time_s)
    {
        /* 加速段：从静止起步，速度为 a*t，位移为 0.5*a*t*t。 */
        speed_deg_s = accel_deg_s2 * elapsed_s;
        angle_deg = profile->start_deg
                  + profile->direction * 0.5f * speed_deg_s * elapsed_s;
    }
    else if (elapsed_s < decel_start_s)
    {
        /* 匀速段：总位移 = 加速段位移 + 匀速段位移。 */
        const float accel_distance_deg =
            0.5f * profile->peak_speed_deg_s * profile->accel_time_s;
        const float cruise_elapsed_s = elapsed_s - profile->accel_time_s;

        speed_deg_s = profile->peak_speed_deg_s;
        angle_deg = profile->start_deg + profile->direction *
                    (accel_distance_deg + speed_deg_s * cruise_elapsed_s);
    }
    else
    {
        /* 减速段：用剩余时间算剩余距离，再从终点往回推当前角度。 */
        const float remaining_s = end_s - elapsed_s;

        speed_deg_s = accel_deg_s2 * remaining_s;
        angle_deg = profile->target_deg
                  - profile->direction * 0.5f * speed_deg_s * remaining_s;
    }

    *reference_deg = angle_deg;

    /* 1 rpm = 6°/s。乘 direction 后，反向运动输出负转速。 */
    *planned_rpm = profile->direction * speed_deg_s / 6.0f;
	return 0U;
}
/*
 * 将位置误差转换为速度指令。
 */
static int16_t MotorControl_PositionErrorToSpeed(
    float position_error_deg)
{
    float speed_rpm;

    /* 已进入位置允许误差范围 */
    if ((position_error_deg >=
         -MOTOR_POSITION_TOLERANCE_DEG) &&
        (position_error_deg <=
          MOTOR_POSITION_TOLERANCE_DEG))
    {
        return 0;
    }

    speed_rpm =
        position_error_deg *
        MOTOR_POSITION_KP_RPM_PER_DEG;

    /* 限制位置模式的最高转速 */
    if (speed_rpm >
        (float)MOTOR_POSITION_SPEED_LIMIT_RPM)
    {
        speed_rpm =
            (float)MOTOR_POSITION_SPEED_LIMIT_RPM;
    }
    else if (speed_rpm <
             -(float)MOTOR_POSITION_SPEED_LIMIT_RPM)
    {
        speed_rpm =
            -(float)MOTOR_POSITION_SPEED_LIMIT_RPM;
    }

    return (int16_t)speed_rpm;
}


HAL_StatusTypeDef MotorControl_RequestPosition(
    int32_t target_position_deg)
{
    HAL_StatusTypeDef status;
    float actual_position_deg;
    float position_error_deg;
    int16_t initial_speed_rpm;
    uint32_t primask;

    actual_position_deg =
        Encoder_GetMechanicalPositionDeg();

    position_error_deg =
        (float)target_position_deg -
        actual_position_deg;

    initial_speed_rpm =
        MotorControl_PositionErrorToSpeed(
            position_error_deg);

    /*
     * 当前已经处于目标附近，而且电机没有运行，
     * 不需要为了0rpm重新启动FOC。
     */
    if ((initial_speed_rpm == 0) &&
        (control_run_requested == 0U))
    {
        position_target_deg =
            target_position_deg;

        position_control_enabled = 0U;
		position_profile_done = 1U;  /* 新增：轴已在目标附近，无需起动走轨迹 */

        return HAL_OK;
    }

    /*
     * 电机已经运行：
     * 直接切换到位置模式并更新速度目标。
     */
    if (control_run_requested != 0U)
    {
        primask = __get_PRIMASK();
        __disable_irq();
		/* 当前规划器要求近零速起步。运动中换目标需要另做重规划。 */
		if ((normal_stop_in_progress != 0U) ||
			(MotorSpdRef != 0) ||
			(fabsf((float)Encoder_GetSpeedRpm()) > MOTOR_ZERO_MAX_SPEED_RPM))
		{
			__set_PRIMASK(primask);
			return HAL_BUSY;
		}

        position_target_deg =
            target_position_deg;

        position_control_enabled = 1U;
		position_profile_pending = 1U;  /* 目标已保存，等待位置环建立新轨迹 */
		position_profile_done = 0U;
		speed_target_rpm = 0;  /* 等轨迹第一拍给出速度目标 */
        normal_stop_in_progress = 0U;
        last_position_control_tick = HAL_GetTick();

        __set_PRIMASK(primask);

        return HAL_OK;
    }

    /*
     * 电机当前停止：
     * 使用位置误差产生的初始速度启动FOC。
     */
    status =
        MotorControl_RequestStart(
            initial_speed_rpm);

    if (status == HAL_OK)
    {
        primask = __get_PRIMASK();
        __disable_irq();

        position_target_deg =
            target_position_deg;

        position_control_enabled = 1U;
		position_profile_pending = 1U;  /* 目标已保存，等待位置环建立新轨迹 */
		position_profile_done = 0U;
		speed_target_rpm = 0;  /* 等轨迹第一拍给出速度目标 */
        last_position_control_tick = HAL_GetTick();

        __set_PRIMASK(primask);
    }

    return status;
}


void MotorControl_UpdatePositionControl(void)
{
    uint32_t now;
    uint32_t primask;
    float actual_position_deg;
    float position_error_deg;
    float position_speed_rpm;
	uint8_t profile_done;

    if (position_control_enabled == 0U)
    {
        return;
    }

    /* 电机控制已经停止，位置模式同时结束 */
    if (control_run_requested == 0U)
    {
        position_control_enabled = 0U;
        return;
    }

    /*
     * 等待编码器校准结束并进入正常闭环状态。
     */
    if (PMSM_MC_B.Switch != 5U)
    {
        return;
    }

    now = HAL_GetTick();
	
	
	if (position_profile_pending != 0U)
	{
		/* 已进入正常闭环，读取此时的实际角度作为轨迹起点。 */
		position_reference_deg = Encoder_GetMechanicalPositionDeg();
		position_feedforward_rpm = 0.0f;

		PositionProfile_Init(&position_profile,
							 position_reference_deg,
							 (float)position_target_deg);

		position_profile_start_tick = now;  /* 记录整段轨迹的起点时刻 */
		last_position_control_tick = now;   /* 从这里开始等第一拍 10 ms */
		position_profile_pending = 0U;
		return;
	}

    if ((uint32_t)(now -
        last_position_control_tick) <
        MOTOR_POSITION_LOOP_PERIOD_MS)
    {
        return;
    }

    last_position_control_tick = now;
	
	profile_done = PositionProfile_Sample(&position_profile,
                                      now - position_profile_start_tick,
                                      &position_reference_deg,
                                      &position_feedforward_rpm);
	
	/* 传入从轨迹开始算起的累计时间，得到这一拍的角度和转速。 */
	PositionProfile_Sample(&position_profile,
						   now - position_profile_start_tick,
						   &position_reference_deg,
						   &position_feedforward_rpm);

    actual_position_deg =
        Encoder_GetMechanicalPositionDeg();

    /* 取出这一拍的规划角度和规划转速。 */
	PositionProfile_Sample(&position_profile,
						   now - position_profile_start_tick,
						   &position_reference_deg,
						   &position_feedforward_rpm);

	/* 读取编码器实际角度。 */
	actual_position_deg = Encoder_GetMechanicalPositionDeg();

	/* 用这一拍的规划角度减去实际角度。 */
	position_error_deg = position_reference_deg - actual_position_deg;

	/* 先用规划转速做前馈。 */
	position_speed_rpm = position_feedforward_rpm;

	/* 误差超过死区时，把位置环的速度修正量加上去。 */
	if (fabsf(position_error_deg) > MOTOR_POSITION_TOLERANCE_DEG)
	{
		position_speed_rpm +=
			MOTOR_POSITION_KP_RPM_PER_DEG * position_error_deg;
	}

	/* 对合成后的速度目标做正反向限幅。 */
	position_speed_rpm = fmaxf(-(float)MOTOR_POSITION_SPEED_LIMIT_RPM,
							  fminf((float)MOTOR_POSITION_SPEED_LIMIT_RPM,
									position_speed_rpm));

    /*
     * 位置环允许产生0rpm。
     * MotorRunEnable保持为1，FOC不会退出，
     * 因而到达位置后仍能继续纠正位置偏差。
     */
    primask = __get_PRIMASK();
    __disable_irq();

    /* 如果计算期间已故障停机，就保留停机逻辑写入的零速。 */
	if ((position_control_enabled != 0U) && (control_run_requested != 0U))
	{
		speed_target_rpm = (int16_t)position_speed_rpm;
		position_profile_done = profile_done;
	}

    __set_PRIMASK(primask);
}

uint8_t MotorControl_PositionIsSettled(void)
{
    /* 轨迹结束后，才检查实际角度和实际转速。 */
    if (position_profile_done == 0U)
    {
        return 0U;
    }

    return (fabsf((float)position_target_deg - Encoder_GetMechanicalPositionDeg())
                <= MOTOR_POSITION_TOLERANCE_DEG &&
            fabsf((float)Encoder_GetSpeedRpm())
                <= MOTOR_POSITION_ARRIVAL_MAX_RPM) ? 1U : 0U;
}
/* 让主循环读取轨迹是否已经结束。 */
uint8_t MotorControl_IsPositionProfileDone(void)
{
    return position_profile_done;
}

void MotorControl_GetStatus(
    MotorControl_Status *status)
{
    uint32_t primask;

    if (status == NULL)
    {
        return;
    }

    /*
     * 暂时关闭中断，保证这些变量来自同一时刻，
     * 防止读取一半时ADC控制中断更新了状态。
     */
    primask = __get_PRIMASK();
    __disable_irq();

    status->target_rpm =
        speed_target_rpm;

    status->reference_rpm =
        (int16_t)MotorSpdRef;
	

    status->actual_rpm =
		(int16_t)Encoder_GetSpeedRpm();
	
	status->bus_voltage =
		latest_bus_voltage;

    status->model_state =
        (uint8_t)PMSM_MC_B.Switch;

    status->run_requested =
        control_run_requested;

    status->pwm_enabled =
        ((TIM1->BDTR & TIM_BDTR_MOE) != 0U)
        ? 1U : 0U;
	

    status->driver_fault =
        driver_fault_latched;

    status->current_trip =
        current_trip_latched;
		
	status->stall_fault =
		stall_fault_latched;
		
	status->overspeed_fault =
		overspeed_fault_latched;

    __set_PRIMASK(primask);
}


HAL_StatusTypeDef MotorControl_ClearFaults(void)
{
    uint32_t primask;

    /* 电机仍在运行时，禁止清除故障 */
    if (control_run_requested != 0U)
    {
        return HAL_BUSY;
    }

    /* 清除前再次确保PWM输出关闭 */
    MotorPWM_DisableOutputs();

    /* DRV8301的FAULT引脚仍然有效，故障原因尚未消失 */
    if (DRV8301_IsFaultActive() != 0U)
    {
        return HAL_ERROR;
    }

    /* 清除软件锁存状态 */
    primask = __get_PRIMASK();
    __disable_irq();

    driver_fault_latched = 0U;
	current_trip_latched = 0U;
	stall_fault_latched = 0U;
	overspeed_fault_latched = 0U;
	driver_fault_status_valid = 0U;


	overspeed_timer_active = 0U;
	overspeed_start_tick = 0U;

	/* 同时复位堵转计时器 */
	stall_timer_active = 0U;
	stall_start_tick = 0U;

    __set_PRIMASK(primask);

    return HAL_OK;
}
//增加安全设置函数
HAL_StatusTypeDef MotorControl_SetMechanicalZero(void)
{
    int32_t actual_rpm;

    actual_rpm =
        Encoder_GetSpeedRpm();

    /* 仍然存在运行请求，不允许修改机械零点 */
    if (control_run_requested != 0U)
    {
        return HAL_BUSY;
    }

    /* PWM功率输出仍然开启，不允许修改机械零点 */
    if ((TIM1->BDTR & TIM_BDTR_MOE) != 0U)
    {
        return HAL_BUSY;
    }

    /*
     * 转子仍然在运动时不允许设置零点。
     * 必须等待实际转速进入±5 rpm。
     */
    if ((actual_rpm > MOTOR_ZERO_MAX_SPEED_RPM) ||
        (actual_rpm < -MOTOR_ZERO_MAX_SPEED_RPM))
    {
        return HAL_BUSY;
    }

    /*
     * 只更新软件零点偏置，
     * 不清除TIM2计数器。
     */
    Encoder_SetMechanicalZero();

    return HAL_OK;
}

//堵转检查函数
void MotorControl_CheckStall(void)
{
    uint32_t now;
    int32_t reference_rpm;
    int32_t actual_rpm;

    reference_rpm =
        (int32_t)MotorSpdRef;

    actual_rpm =
        Encoder_GetSpeedRpm();


    /*
     * 只有满足以下条件才检查堵转：
     * 1. 已经收到运行请求；
     * 2. 模型已经进入状态5；
     * 3. TIM1功率输出已经开启。
     */
    if ((control_run_requested == 0U) ||
        (PMSM_MC_B.Switch != 5U) ||
        ((TIM1->BDTR & TIM_BDTR_MOE) == 0U))
    {
        stall_timer_active = 0U;
        stall_start_tick = 0U;
        return;
    }

    /*
     * 参考速度较大，但实际速度仍接近0。
     */
    if (((reference_rpm >=
          MOTOR_STALL_MIN_REFERENCE_RPM) ||
         (reference_rpm <=
          -MOTOR_STALL_MIN_REFERENCE_RPM)) &&
        ((actual_rpm <=
          MOTOR_STALL_MAX_ACTUAL_RPM) &&
         (actual_rpm >=
          -MOTOR_STALL_MAX_ACTUAL_RPM)))
    {
        now = HAL_GetTick();

        /* 第一次满足堵转条件，开始计时 */
        if (stall_timer_active == 0U)
        {
            stall_start_tick = now;
            stall_timer_active = 1U;
            return;
        }

        /* 堵转状态持续时间达到限制 */
        if ((uint32_t)(now - stall_start_tick) >=
            MOTOR_STALL_TIMEOUT_MS)
        {
            stall_fault_latched = 1U;

            stall_timer_active = 0U;
            stall_start_tick = 0U;

            /* 堵转属于故障，立即关闭PWM */
            MotorControl_Stop();
        }
    }
    else
    {
        /*
         * 速度开始正常上升，或者参考速度较小，
         * 取消本次堵转计时。
         */
        stall_timer_active = 0U;
        stall_start_tick = 0U;
    }
}

//增加超速检查函数
void MotorControl_CheckOverspeed(void)
{
    uint32_t now;
    int32_t actual_rpm;

    actual_rpm =
        Encoder_GetSpeedRpm();

    /*
     * 只在正常闭环运行并且PWM开启时检查超速。
     * 停机后手动旋转不会触发软件超速锁存。
     */
    if ((control_run_requested == 0U) ||
        (PMSM_MC_B.Switch != 5U) ||
        ((TIM1->BDTR & TIM_BDTR_MOE) == 0U))
    {
        overspeed_timer_active = 0U;
        overspeed_start_tick = 0U;
        return;
    }

    /*
     * 正转超过+1200 rpm或者反转超过-1200 rpm。
     */
    if ((actual_rpm >= MOTOR_OVERSPEED_TRIP_RPM) ||
        (actual_rpm <= -MOTOR_OVERSPEED_TRIP_RPM))
    {
        now = HAL_GetTick();

        if (overspeed_timer_active == 0U)
        {
            overspeed_start_tick = now;
            overspeed_timer_active = 1U;
            return;
        }

        /*
         * 连续超速50 ms才锁存，
         * 避免单次编码器测速跳变导致误停机。
         */
        if ((uint32_t)(now - overspeed_start_tick) >=
            MOTOR_OVERSPEED_TIMEOUT_MS)
        {
            overspeed_fault_latched = 1U;

            overspeed_timer_active = 0U;
            overspeed_start_tick = 0U;

            /* 超速属于故障，立即关闭PWM */
            MotorControl_Stop();
        }
    }
    else
    {
        overspeed_timer_active = 0U;
        overspeed_start_tick = 0U;
    }
}

/*
 * 主循环调用：
 * 驱动故障锁存后，通过SPI读取一次具体故障原因。
 */
HAL_StatusTypeDef MotorControl_CaptureDriverFaultStatus(void)
{
    DRV8301_FaultStatus status;

    /* 没有驱动芯片故障，不需要读取 */
    if (driver_fault_latched == 0U)
    {
        return HAL_BUSY;
    }

    /* 本次故障已经读取成功，不重复进行SPI通信 */
    if (driver_fault_status_valid != 0U)///* 这个判断是否已经成功读取到故障详情 */
    {
        return HAL_OK;
    }

    if (DRV8301_ReadFaultStatus(&status) != HAL_OK)
    {
        return HAL_ERROR;
    }

    latest_driver_fault_status = status;
    driver_fault_status_valid = 1U;

    return HAL_OK;
}


/* 获取已经保存的DRV8301故障详情 */
uint8_t MotorControl_GetDriverFaultStatus(
    DRV8301_FaultStatus *status)
{
    uint32_t primask;
    uint8_t valid;

    if (status == NULL)
    {
        return 0U;
    }

    primask = __get_PRIMASK();
    __disable_irq();

    valid = driver_fault_status_valid;

    if (valid != 0U)
    {
        *status = latest_driver_fault_status;
    }

    __set_PRIMASK(primask);

    return valid;
}

void MotorControl_GetCurrentTripSnapshot(
    MotorControl_CurrentTripSnapshot *snapshot)
{
    uint32_t primask;

    if (snapshot == NULL)
    {
        return;
    }

    primask = __get_PRIMASK();
    __disable_irq();

    snapshot->ia = current_trip_snapshot.ia;
    snapshot->ib = current_trip_snapshot.ib;
    snapshot->ic = current_trip_snapshot.ic;

    snapshot->bus_voltage =
        current_trip_snapshot.bus_voltage;

    snapshot->reference_rpm =
        current_trip_snapshot.reference_rpm;

    snapshot->actual_rpm =
        current_trip_snapshot.actual_rpm;

    snapshot->model_state =
        current_trip_snapshot.model_state;

    snapshot->valid =
        current_trip_snapshot.valid;

    __set_PRIMASK(primask);
}
