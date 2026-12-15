/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "adc.h"
#include "i2c.h"
#include "spi.h"
#include "tim.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include "drv8301.h"
#include "encoder.h"
#include "motor_control.h"
#include "motor_adc.h"
#include "motor_pwm.h"
#include "uart_receiver.h"
#include "motor_command.h"
#include "OLED.h"
#include "motor_display.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
volatile float current_test_zero;
volatile float current_test_positive;
volatile float current_test_negative;

/* 当前驱动板未接，保持为0；实物上电准备时再开启 */
#define MOTOR_PREP_ENABLE    1U


#define POSITION_STILL_TIME_MS        100U
#define POSITION_ARRIVAL_TIMEOUT_MS  1000U

typedef enum
{
    POSITION_REPORT_IDLE,          /* 当前没有位置命令等回报 */
    POSITION_REPORT_WAIT_PROFILE,  /* 等轨迹走完 */
    POSITION_REPORT_WAIT_ARRIVAL,  /* 轨迹已结束，等实际电机停稳 */
    POSITION_REPORT_SEND_OK,       /* 已确认到位，等待串口发送 */
    POSITION_REPORT_SEND_TIMEOUT   /* 已判定超时，等待串口发送 */
} PositionReportState;

static PositionReportState position_report_state = POSITION_REPORT_IDLE;
static uint8_t position_still_timing = 0U;       /* 是否正在累计停稳时间 */
static uint32_t position_still_since = 0U;       /* 本次停稳计时起点 */
static uint32_t position_profile_end_tick = 0U;  /* 首次看到轨迹结束的时刻 */
static uint8_t position_ok_message[] = "POS_OK\r\n";
static uint8_t position_timeout_message[] = "POS_TIMEOUT\r\n";

typedef enum
{
    MOTOR_PREP_WAIT_BUS = 0,    /* 等待第一次成功读取母线电压 */
    MOTOR_PREP_BEGIN_CAL,       /* 驱动已配置，准备发起零偏校准 */
    MOTOR_PREP_WAIT_CAL,        /* 校准已发起，等待结果 */
    MOTOR_PREP_READY,           /* 准备完成，等待单独的启动命令 */
    MOTOR_PREP_FAILED           /* 本次准备失败 */
} MotorPrepState;

#if MOTOR_PREP_ENABLE
static MotorPrepState motor_prep_state = MOTOR_PREP_WAIT_BUS;
/* 0：没有新命令；非零：下一次启动请求的目标转速，单位 rpm */
static volatile int16_t pending_start_rpm = 0;

static volatile uint8_t pending_stop_request = 0U;
static volatile uint8_t pending_fault_clear_request = 0U;


/* 收到ZERO命令后置1 */
static volatile uint8_t pending_zero_request = 0U;

/* 记录最近一次ZERO命令的执行结果，方便Watch观察 */
static volatile HAL_StatusTypeDef last_zero_status =
    HAL_ERROR;

static volatile HAL_StatusTypeDef last_fault_clear_status = HAL_ERROR;

/* 供调试器查看，首次发出启动请求后才代表该次结果 */
static volatile HAL_StatusTypeDef last_start_status = HAL_ERROR;
/*
 * 用于读取一组一致的电机状态，
 * 判断ZERO命令执行时电机是否真正停止。
 */
static MotorControl_Status control_status;

/* 是否存在尚未处理的位置命令 */
static volatile uint8_t pending_position_request = 0U;

/* 尚未处理的目标机械位置，单位：度 */
static volatile int32_t pending_position_deg = 0;

/* 成功ZERO后允许位置命令；成功执行速度命令后失效 */
static uint8_t position_zero_valid = 0U;

/* 判断转子是否停稳：编码器计数连续200 ms没有变化 */
#define MOTOR_ZERO_STILL_TIME_MS  200U

static uint8_t zero_still_tracking = 0U;
static uint32_t zero_last_count = 0U;
static uint32_t zero_still_since = 0U;
#endif

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
static void PositionReport_Service(void)
{
    uint32_t now;
    uint32_t elapsed;
    uint8_t *message;
    uint16_t length;

    if (position_report_state == POSITION_REPORT_IDLE)
    {
        return;
    }

    now = HAL_GetTick();

    if (position_report_state == POSITION_REPORT_WAIT_PROFILE)
    {
        if (MotorControl_IsPositionProfileDone() == 0U)
        {
            return;
        }

        /* 第一次看到轨迹结束，只在这里记录一次 1 秒计时的起点。 */
        position_profile_end_tick = now;
        position_still_timing = 0U;
        position_report_state = POSITION_REPORT_WAIT_ARRIVAL;
    }

    if (position_report_state == POSITION_REPORT_WAIT_ARRIVAL)
    {
        elapsed = now - position_profile_end_tick;

        if (MotorControl_PositionIsSettled() == 0U)
        {
            /* 失去停稳条件，只重置 100 ms 计时。 */
            position_still_timing = 0U;
        }
        else if (position_still_timing == 0U)
        {
            position_still_since = now;
            position_still_timing = 1U;
        }
        else if ((now - position_still_since >= POSITION_STILL_TIME_MS) &&
                 (position_still_since - position_profile_end_tick <=
                  POSITION_ARRIVAL_TIMEOUT_MS - POSITION_STILL_TIME_MS))
        {
            /* 连续停稳满 100 ms，且这 100 ms 能在时限内完成。 */
            position_report_state = POSITION_REPORT_SEND_OK;
        }

        if (position_report_state == POSITION_REPORT_WAIT_ARRIVAL)
        {
            if (elapsed < POSITION_ARRIVAL_TIMEOUT_MS)
            {
                return;
            }

            /* 先锁定超时结果，再执行一次正常停机。 */
            position_report_state = POSITION_REPORT_SEND_TIMEOUT;
            MotorControl_RequestNormalStop();
        }
    }

    if (position_report_state == POSITION_REPORT_SEND_OK)
    {
        message = position_ok_message;
        length = sizeof(position_ok_message) - 1U;
    }
    else
    {
        message = position_timeout_message;
        length = sizeof(position_timeout_message) - 1U;
    }

    /* 串口忙时保留结果，下轮重试。发送启动成功后清除回报状态。 */
    if (HAL_UART_Transmit_IT(&huart2, message, length) == HAL_OK)
    {
        position_report_state = POSITION_REPORT_IDLE;
    }
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_USART2_UART_Init();
  MX_SPI3_Init();
  MX_TIM1_Init();
  MX_TIM2_Init();
  MX_ADC1_Init();
  MX_ADC2_Init();
  MX_I2C1_Init();
  /* USER CODE BEGIN 2 */
  
  
/* 初始化OLED并显示通信测试信息 */
MotorDisplay_Init();

//OLED_ShowString(1U, 1U, "OLED OK");
//OLED_ShowString(2U, 1U, "STM32F446");
//OLED_ShowString(3U, 1U, "ADDR:0x");
//OLED_ShowHexNum(3U, 8U, 0x78U, 2U);
//OLED_ShowString(4U, 1U, "I2C1 100K");
  
  if (UARTReceiver_Init(&huart2) != HAL_OK)
{
    Error_Handler();
}
 /* 驱动保持关闭 */
HAL_GPIO_WritePin(EN_GATE_GPIO_Port,
                  EN_GATE_Pin,
                  GPIO_PIN_RESET);

HAL_GPIO_WritePin(DC_CAL_GPIO_Port,
                  DC_CAL_Pin,
                  GPIO_PIN_RESET);

HAL_GPIO_WritePin(SPI3_NSS_GPIO_Port,
                  SPI3_NSS_Pin,
                  GPIO_PIN_SET);

/* TIM1保持停止 */
CLEAR_BIT(TIM1->BDTR, TIM_BDTR_MOE);
CLEAR_BIT(TIM1->CR1, TIM_CR1_CEN);

/* 启动编码器 */
if (Encoder_Start() != HAL_OK)
{
    Error_Handler();
}

/* 暂时以上电位置作为机械0° */
Encoder_SetMechanicalZero();

Encoder_ResetSpeedMeasurement();

/* 初始化算法，不执行控制计算 */
MotorControl_Init();


/* 每次程序启动，真实电流零偏重新标记为未校准 */
MotorADC_ResetCurrentOffsets();

/* 驱动器继续保持关闭 */
HAL_GPIO_WritePin(EN_GATE_GPIO_Port,
                  EN_GATE_Pin,
                  GPIO_PIN_RESET);

/* 确保TIM1停止，主输出关闭 */
CLEAR_BIT(TIM1->CR1, TIM_CR1_CEN);//这是计数器的使能位嘛


/* 关闭 TIM1 的主输出和互补输出，保留计数器运行 */
MotorPWM_PrepareChannels();

/* 测试限幅：预期得到90%、50%、10% */
if (MotorPWM_SetDuty(0.50f, 0.50f, 0.50f) != HAL_OK)
{
    Error_Handler();
}


/* 在ADC准备好之前，将预装载参数装入有效寄存器 */
if (HAL_TIM_GenerateEvent(&htim1,
                          TIM_EVENTSOURCE_UPDATE) != HAL_OK)
{
    Error_Handler();
}
__HAL_TIM_SET_COUNTER(&htim1, 0U);
__HAL_TIM_CLEAR_FLAG(&htim1, TIM_FLAG_UPDATE);




/* 先准备双ADC，等待硬件触发 */
if (MotorADC_StartInjectedSync() != HAL_OK)
{
    Error_Handler();
}

/* 最后启动TIM1计数，不开启三相PWM输出 */
if (HAL_TIM_Base_Start(&htim1) != HAL_OK)
{
    Error_Handler();
}
/* 仅验证数学换算，2048是测试数字，不是真实校准值 */
current_test_zero =
    MotorADC_CurrentRawToAmp(2048U, 2048.0f);

current_test_positive =
    MotorADC_CurrentRawToAmp(2148U, 2048.0f);

current_test_negative =
    MotorADC_CurrentRawToAmp(1948U, 2048.0f);

///* 启动 U 相主输出和互补输出 */
//if (HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_1) != HAL_OK)
//{
//    Error_Handler();
//}
//if (HAL_TIMEx_PWMN_Start(&htim1, TIM_CHANNEL_1) != HAL_OK)
//{
//    Error_Handler();
//}

///* 启动 V 相主输出和互补输出 */
//if (HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_2) != HAL_OK)
//{
//    Error_Handler();
//}
//if (HAL_TIMEx_PWMN_Start(&htim1, TIM_CHANNEL_2) != HAL_OK)
//{
//    Error_Handler();
//}

///* 启动 W 相主输出和互补输出 */
//if (HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_3) != HAL_OK)
//{
//    Error_Handler();
//}
//if (HAL_TIMEx_PWMN_Start(&htim1, TIM_CHANNEL_3) != HAL_OK)
//{
//    Error_Handler();
//}
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
	static uint32_t last_bus_tick = 0U;
	static HAL_StatusTypeDef bus_status = HAL_ERROR;
	static uint32_t last_oled_tick = 0U;

    uint32_t now;
	MotorCommand_Data serial_command;

	    /*
		 * 无论电机处于准备、运行、停止还是故障状态，
		 * 都持续维护UART接收。
		 */
		UARTReceiver_Service();
	 //每一次运行到这里花的tick数，HAL_GetTick 基于 SysTick，默认配置每 1ms 触发一次中断
    now = HAL_GetTick();
	  
	  /* 独立计算编码器机械转速 */
	Encoder_UpdateSpeedMeasurement();
	  
	MotorControl_CheckCurrentSampleTimeout(); 
	/* 主循环每隔约 1 ms 尝试采一次母线电压 */
	
	/* 驱动故障发生后，在主循环中通过SPI保存具体原因 */
	(void)MotorControl_CaptureDriverFaultStatus();
    if ((now - last_bus_tick) >= 1U)
	{
		uint16_t new_raw = 0U;

		last_bus_tick = now;
		bus_status = MotorADC_ReadBusRaw(&new_raw);

		if (bus_status == HAL_OK)
		{
			bus_status = MotorControl_UpdateBusVoltage(new_raw);

		}
	}
	
	#if MOTOR_PREP_ENABLE
	switch (motor_prep_state)
	{
		case MOTOR_PREP_WAIT_BUS:
			/* bus_status 的初始值应为 HAL_ERROR。
			* 第一次读取并更新母线电压成功后，再准备驱动。 */
			if (bus_status == HAL_OK)
			{
				if (MotorControl_ConfigureDriver() == HAL_OK)
				{
					motor_prep_state = MOTOR_PREP_BEGIN_CAL;
				}
				else
				{
					MotorControl_ShutdownDriver();
					motor_prep_state = MOTOR_PREP_FAILED;
				}
			}
			break;

		case MOTOR_PREP_BEGIN_CAL:
			if (MotorControl_BeginCurrentCalibration() == HAL_OK)
			{
				motor_prep_state = MOTOR_PREP_WAIT_CAL;
			}
			else
			{
				MotorControl_ShutdownDriver();
				motor_prep_state = MOTOR_PREP_FAILED;
			}
			break;

		case MOTOR_PREP_WAIT_CAL:
		{
			HAL_StatusTypeDef status = MotorControl_PollCurrentCalibration();

			if (status == HAL_OK)
			{
				motor_prep_state = MOTOR_PREP_READY;
			}
			else if (status != HAL_BUSY)
			{
				/* HAL_ERROR 或 HAL_TIMEOUT */
				MotorControl_ShutdownDriver();
				motor_prep_state = MOTOR_PREP_FAILED;
			}
			break;
		}

		case MOTOR_PREP_READY:
		{
			    uint32_t zero_now;
				uint32_t zero_count;

				MotorControl_GetStatus(&control_status);
				zero_now = HAL_GetTick();
				zero_count = Encoder_GetRawCount();

				if ((control_status.run_requested != 0U) ||
					(control_status.pwm_enabled != 0U))
				{
					/* 电机仍有运行请求，或PWM仍开启 */
					zero_still_tracking = 0U;
				}
				else if ((zero_still_tracking == 0U) ||
						 (zero_count != zero_last_count))
				{
					/* 刚关闭输出，或者转子仍在移动，重新开始计时 */
					zero_last_count = zero_count;
					zero_still_since = zero_now;
					zero_still_tracking = 1U;
				}
			/*
			* 先检查串口是否收到新命令，
			* 再把串口命令转换成现有的pending请求。
			*/
			if (MotorCommand_Read(&serial_command) != 0U)
			{
				if (serial_command.type == MOTOR_COMMAND_STOP)
				{
					/* 串口STOP命令 */
					pending_start_rpm = 0;
					pending_stop_request = 1U;
				}
				
				else if (serial_command.type ==
						MOTOR_COMMAND_SPEED)
				{
					/* 串口S1000或者S-500命令 */
					pending_start_rpm = serial_command.speed_rpm;
				}
				else if (serial_command.type ==
						MOTOR_COMMAND_CLEAR_FAULT)
				{	
					pending_fault_clear_request = 1U;
				}
				else if (serial_command.type ==
						MOTOR_COMMAND_SET_ZERO)
				{

					/*
					 * 这里只提交请求，
					 * 不直接修改编码器零点。
					 */
					pending_zero_request = 1U;
				}
				else if (serial_command.type == MOTOR_COMMAND_POSITION)
				{
					if (position_zero_valid != 0U)
					{
						pending_position_deg = serial_command.position_deg;
						pending_position_request = 1U;
						pending_start_rpm = 0;
					}
					else
					{
						/* 没有有效零点：本条P命令直接丢弃 */
						pending_position_request = 0U;
					}
				}
				else
				{	
					/* 无效命令，不执行操作 */
				}
			}
			if (pending_fault_clear_request != 0U)
			{
				pending_fault_clear_request = 0U;

				/* 防止清除故障后立即执行旧的启动命令 */
				pending_start_rpm = 0;

				last_fault_clear_status =
					MotorControl_ClearFaults();
			}
			
			
			
			else if (pending_stop_request != 0U)
			{
				/* 停止优先，同时丢弃尚未执行的启动命令 */
				pending_start_rpm = 0;
				pending_stop_request = 0U;
				position_report_state = POSITION_REPORT_IDLE;  /* 用户中止，取消本次回报 */
				MotorControl_RequestNormalStop();
			}
			else if (pending_zero_request != 0U)
				{
					pending_zero_request = 0U;
					pending_start_rpm = 0;
					pending_position_request = 0U;

					if ((control_status.run_requested == 0U) &&
						(control_status.pwm_enabled == 0U) &&
						(zero_still_tracking != 0U) &&
						((uint32_t)(zero_now - zero_still_since) >=
						 MOTOR_ZERO_STILL_TIME_MS) &&
						(Encoder_GetRawCount() == zero_last_count))
					{
						Encoder_SetMechanicalZero();
						position_report_state = POSITION_REPORT_IDLE;  /* 零点已改变，取消旧回报 */
						position_zero_valid = 1U;
						last_zero_status = HAL_OK;
					}
					else
					{
						/* 本次ZERO被拒绝，原机械零点保持不变 */
						last_zero_status = HAL_BUSY;
					}
				}
				else if (pending_position_request != 0U)
				{
					int32_t requested_position_deg;

					requested_position_deg = pending_position_deg;
					pending_position_request = 0U;
					pending_start_rpm = 0;

					if (position_zero_valid != 0U)
					{
						if (MotorControl_RequestPosition(requested_position_deg) == HAL_OK)
						{
							position_report_state = POSITION_REPORT_WAIT_PROFILE;  /* 新命令先等轨迹结束 */
							position_still_timing = 0U;
						}
					}
				}
				else
				{
					int16_t requested_rpm = pending_start_rpm;

					if (requested_rpm != 0)
					{
						pending_start_rpm = 0;
						last_start_status = MotorControl_RequestSpeed(requested_rpm);

						if (last_start_status == HAL_OK)
						{
							/* 已切换到速度模式，下次位置控制必须重新ZERO */
							position_zero_valid = 0U;
							pending_position_request = 0U;
							zero_still_tracking = 0U;
						}
					}
				}
			break;
		}	
		case MOTOR_PREP_FAILED:
		break;
	}
	#endif
	
	
	/* 位置环产生目标转速 */
	MotorControl_UpdatePositionControl();

	MotorControl_UpdateSpeedRamp();
	/* 根据参考速度和独立编码器速度检查堵转 */
	MotorControl_CheckStall();
	MotorControl_CheckOverspeed();
	PositionReport_Service();
	
	 /*
     * 新增：OLED属于低优先级任务，
     * 放在主循环其他重要工作之后。
     */
    if ((uint32_t)(now - last_oled_tick) >= 100U)
    {
        last_oled_tick = now;
        MotorDisplay_Update();
    }
	
	/*
	* 每次主循环最多发送OLED的一页。
	* 如果没有需要刷新的页面，会立即返回。
	*/
	OLED_RefreshStep();
	

    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 8;
  RCC_OscInitStruct.PLL.PLLN = 336;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 2;
  RCC_OscInitStruct.PLL.PLLR = 2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}

#ifdef  USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
