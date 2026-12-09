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

static volatile HAL_StatusTypeDef last_fault_clear_status = HAL_ERROR;

/* 供调试器查看，首次发出启动请求后才代表该次结果 */
static volatile HAL_StatusTypeDef last_start_status = HAL_ERROR;
#endif

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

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
    static uint32_t last_tick = 0U;
	static uint32_t bus_updates = 0U;
    static uint32_t last_count = 0U;
	static uint32_t last_bus_tick = 0U;
	static uint16_t bus_raw = 0U;
	static uint32_t bus_mv = 0U;
	static HAL_StatusTypeDef bus_status = HAL_ERROR;
	static uint32_t last_oled_tick = 0U;

    uint32_t now;
    uint32_t elapsed;
    uint32_t delta;
    uint32_t sample_hz;
	MotorCommand_Data serial_command;
	MotorControl_Status control_status;

    MotorADC_SyncDebug debug;
	  
	DRV8301_FaultStatus driver_fault_status;
    char message[180];
    int length;
	
	 //每一次运行到这里花的tick数，HAL_GetTick 基于 SysTick，默认配置每 1ms 触发一次中断
    now = HAL_GetTick();
    elapsed = now - last_tick;
	  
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

			if (bus_status == HAL_OK)
			{
				bus_raw = new_raw;
				bus_updates++;
				bus_mv = (uint32_t)(
                MotorADC_BusRawToVoltage(new_raw) * 1000.0f + 0.5f);
			}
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
				MotorControl_RequestNormalStop();
			}
			else
			{
				int16_t requested_rpm = pending_start_rpm;

				if (requested_rpm != 0)
				{
					pending_start_rpm = 0;
					last_start_status = MotorControl_RequestSpeed(requested_rpm);
				}
			}
			break;
		}	
		case MOTOR_PREP_FAILED:
		break;
	}
	#endif

    if (elapsed >= 1000U)//这个if的作用就是为了确认满1s才进行统计一次
    {
        MotorADC_GetSyncDebug(&debug);
		
		MotorADC_PhaseCurrents phase_currents = {0};
        HAL_StatusTypeDef current_status;

		current_status = MotorADC_ConvertPhaseCurrents(
                     debug.ia_raw,
                     debug.ib_raw,
                     &phase_currents);

        delta = debug.sample_count - last_count;//1s采样次数

        /* 按实际间隔计算频率，避免串口打印时间影响判断 */
		/*delta代表大约1000ms内采样次数，elapsed代表约1000ms*/
        sample_hz = (uint32_t)(
                        ((uint64_t)delta * 1000U) / elapsed);

        last_tick = now;
        last_count = debug.sample_count;
		
		

		
		
		//ST表示本次母线电压读取函数的 HAL 返回状态
        length = snprintf(
             message,
             sizeof(message),
             "Hz=%lu IA=%u IB=%u BUS=%u mV=%lu ST=%u NR=%lu CAL=%u I_ST=%u\r\n",
             (unsigned long)sample_hz,
             (unsigned int)debug.ia_raw,
             (unsigned int)debug.ib_raw,
             (unsigned int)bus_raw,
             (unsigned long)bus_mv,
             (unsigned int)bus_status,
             (unsigned long)debug.adc2_not_ready,
             (unsigned int)MotorADC_CurrentOffsetsReady(),
             (unsigned int)current_status);

        if ((length > 0) && (length < (int)sizeof(message)))
        {
            HAL_UART_Transmit(&huart2,
                              (uint8_t *)message,
                              (uint16_t)length,
                              100U);
        }
		length = snprintf(
             message,
             sizeof(message),
             "APP_COUNT=%lu BUS_UPDATES=%lu\r\n",
             (unsigned long)MotorControl_GetCurrentSampleCount(),
             (unsigned long)bus_updates);

		bus_updates = 0U;  /* 打印值已写入 message，从这里开始统计下一秒 */

		if ((length > 0) && (length < (int)sizeof(message)))
		{
		HAL_UART_Transmit(
        &huart2,
        (uint8_t *)message,
        (uint16_t)length,
        100U);
		}
		
		MotorControl_GetStatus(&control_status);

		length = snprintf(
			message,
			sizeof(message),
			"MC TGT=%d REF=%d ACT=%d SW=%u RUN=%u MOE=%u DF=%u OC=%u CMD_ST=%u\r\n",
			(int)control_status.target_rpm,
			(int)control_status.reference_rpm,
			(int)control_status.actual_rpm,
			(unsigned int)control_status.model_state,
			(unsigned int)control_status.run_requested,
			(unsigned int)control_status.pwm_enabled,
			(unsigned int)control_status.driver_fault,
			(unsigned int)control_status.current_trip,
			(unsigned int)last_start_status);

		if ((length > 0) &&
			(length < (int)sizeof(message)))
		{
			HAL_UART_Transmit(
				&huart2,
				(uint8_t *)message,
				(uint16_t)length,
				100U);
		}
		/* 只有成功保存过DRV8301故障详情时才打印 */
		if (MotorControl_GetDriverFaultStatus(
				&driver_fault_status) != 0U)
		{
			length = snprintf(
				message,
				sizeof(message),
				"DRV S1=%03X S2=%03X F=%u GUV=%u PUV=%u "
				"OTS=%u OTW=%u GOV=%u\r\n",
				(unsigned int)driver_fault_status.status1,
				(unsigned int)driver_fault_status.status2,
				(unsigned int)driver_fault_status.fault,
				(unsigned int)driver_fault_status.gvdd_uv,
				(unsigned int)driver_fault_status.pvdd_uv,
				(unsigned int)driver_fault_status.overtemperature_shutdown,
				(unsigned int)driver_fault_status.overtemperature_warning,
				(unsigned int)driver_fault_status.gvdd_ov);

			if ((length > 0) &&
				(length < (int)sizeof(message)))
			{
				HAL_UART_Transmit(
					&huart2,
					(uint8_t *)message,
					(uint16_t)length,
					100U);
			}

			length = snprintf(
				message,
				sizeof(message),
				"DRV_OC AH=%u AL=%u BH=%u BL=%u CH=%u CL=%u\r\n",
				(unsigned int)driver_fault_status.fet_ha_overcurrent,
				(unsigned int)driver_fault_status.fet_la_overcurrent,
				(unsigned int)driver_fault_status.fet_hb_overcurrent,
				(unsigned int)driver_fault_status.fet_lb_overcurrent,
				(unsigned int)driver_fault_status.fet_hc_overcurrent,
				(unsigned int)driver_fault_status.fet_lc_overcurrent);

			if ((length > 0) &&
				(length < (int)sizeof(message)))
			{
				HAL_UART_Transmit(
					&huart2,
					(uint8_t *)message,
					(uint16_t)length,
				100U);
			}
		}
		
		
	}
	MotorControl_UpdateSpeedRamp();
	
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
