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
#include "usart.h"
#include "gpio.h"
#include "tim.h"
#include "spi.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "motor_pwm_test.h"
#include "drv8301.h"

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
volatile uint8_t g_drv_ready = 0U;
volatile uint8_t g_drv_fault_latched = 0U;
volatile uint8_t g_drv_gain_test_passed = 0U;
volatile uint8_t g_drv_fault_pin_at_trip = 0U;
volatile uint8_t g_drv_octw_pin_at_trip = 0U;
DRV8301_Result g_drv_error = DRV_OK;
DRV8301_Registers g_drv_regs;


/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
static void Text(const char *s)
{
  uint16_t n = 0U;
  while (s[n] != '\0') { ++n; }
  (void)HAL_UART_Transmit(&huart2, (uint8_t *)s, n, 100U);
}

static void Hex16(uint16_t value)
{
  static const char digits[] = "0123456789ABCDEF";
  uint8_t out[6];
  out[0] = '0'; out[1] = 'x';
  out[2] = (uint8_t)digits[(value >> 12) & 15U];
  out[3] = (uint8_t)digits[(value >> 8) & 15U];
  out[4] = (uint8_t)digits[(value >> 4) & 15U];
  out[5] = (uint8_t)digits[value & 15U];
  (void)HAL_UART_Transmit(&huart2, out, sizeof(out), 100U);
}

static uint8_t PwmInputsAreOff(void)
{
  if ((TIM1->BDTR & TIM_BDTR_MOE) != 0U) { return 0U; }
  if ((TIM1->CR1 & TIM_CR1_CEN) != 0U) { return 0U; }
  if ((TIM1->CCER & (TIM_CCER_CCxE_MASK | TIM_CCER_CCxNE_MASK)) != 0U)
  { return 0U; }
  if ((GPIOA->IDR & (GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10)) != 0U)
  { return 0U; }
  if ((GPIOB->IDR & (GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15)) != 0U)
  { return 0U; }
  return 1U;
}

static uint8_t FaultPresent(const DRV8301_Registers *r)
{
  return (uint8_t)((r->status1 != 0U) ||
                  ((r->status2 & DRV8301_GVDD_OV) != 0U));
}

static uint8_t ConfigurationMatches(const DRV8301_Registers *r)
{
  return (uint8_t)(((r->control1 & 0x003CU) == 0x0010U) &&
                  (r->control2 == DRV8301_GAIN20));
}

static void PrintSnapshot(void)
{
  static const char * const names[11] = {
    "FETLC_OC", "FETHC_OC", "FETLB_OC", "FETHB_OC", "FETLA_OC", "FETHA_OC",
    "OTW", "OTSD", "PVDD_UV", "GVDD_UV", "FAULT_SUMMARY"
  };
  uint8_t i;
  Text("LAST SNAPSHOT valid="); Hex16(g_drv_regs.valid_mask);
  Text(" S1="); Hex16(g_drv_regs.status1);
  Text(" S2="); Hex16(g_drv_regs.status2);
  Text(" C1="); Hex16(g_drv_regs.control1);
  Text(" C2="); Hex16(g_drv_regs.control2);
  Text("\r\nLIVE EN=");
  Text(HAL_GPIO_ReadPin(DRV_EN_GPIO_Port, DRV_EN_Pin) == GPIO_PIN_SET ? "1" : "0");
  Text(" nFAULT=");
  Text(HAL_GPIO_ReadPin(DRV_FAULT_GPIO_Port, DRV_FAULT_Pin) == GPIO_PIN_SET ? "1" : "0");
  Text(" nOCTW=");
  Text(HAL_GPIO_ReadPin(DRV_OCTW_GPIO_Port, DRV_OCTW_Pin) == GPIO_PIN_SET ? "1" : "0");
  Text(" MOE="); Text((TIM1->BDTR & TIM_BDTR_MOE) != 0U ? "1" : "0");
  Text(" READY="); Text(g_drv_ready != 0U ? "1" : "0");
  Text(" LATCH="); Text(g_drv_fault_latched != 0U ? "1" : "0");
  Text("\r\n");
  if ((g_drv_regs.valid_mask & 1U) != 0U)
  {
    for (i = 0U; i < 11U; ++i)
    {
      if ((g_drv_regs.status1 & (1U << i)) != 0U)
      { Text("  S1: "); Text(names[i]); Text("\r\n"); }
    }
  }
  if (((g_drv_regs.valid_mask & 2U) != 0U) &&
      ((g_drv_regs.status2 & DRV8301_GVDD_OV) != 0U))
  { Text("  S2: GVDD_OV\r\n"); }
}

static void Trip(const char *reason, DRV8301_Result result)
{
  /* Snapshot is captured before disable where possible. No SPI after EN=0. */
  g_drv_fault_pin_at_trip = (uint8_t)HAL_GPIO_ReadPin(DRV_FAULT_GPIO_Port, DRV_FAULT_Pin);
  g_drv_octw_pin_at_trip = (uint8_t)HAL_GPIO_ReadPin(DRV_OCTW_GPIO_Port, DRV_OCTW_Pin);
  MotorPWM_TestStop();
  g_drv_ready = 0U;
  g_drv_fault_latched = 1U;
  g_drv_error = result;
  Text("LATCHED: "); Text(reason); Text(" transport="); Text(DRV8301_ResultText(result));
  Text(" last_rx="); Hex16(g_drv_last_rx_frame);
  Text(" HAL="); Hex16(g_drv_last_hal_status);
  Text(" captured nFAULT="); Hex16(g_drv_fault_pin_at_trip);
  Text(" nOCTW="); Hex16(g_drv_octw_pin_at_trip); Text("\r\n");
  PrintSnapshot();
  Text("EN_GATE disabled; no automatic retry. Inspect cause before sending e.\r\n");
}

static void PrepareDriver(void)
{
  DRV8301_Result r;
  g_drv_ready = 0U;
  g_drv_gain_test_passed = 0U;
  g_drv_regs.valid_mask = 0U;
  MotorPWM_TestStop();
  HAL_GPIO_WritePin(DRV_DC_CAL_GPIO_Port, DRV_DC_CAL_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(DRV_CS_GPIO_Port, DRV_CS_Pin, GPIO_PIN_SET);
  HAL_Delay(2U); /* Full reset: comfortably greater than 20us. */
  if (PwmInputsAreOff() == 0U)
  { Trip("PWM_INPUT_INTERLOCK", DRV_OK); return; }

  HAL_GPIO_WritePin(DRV_EN_GPIO_Port, DRV_EN_Pin, GPIO_PIN_SET);
  HAL_Delay(20U); /* Datasheet SPI/device readiness max 10ms, with margin. */
  r = DRV8301_ReadAll(&g_drv_regs);
  if (r != DRV_OK) { Trip("INITIAL_READ", r); return; }
  if ((FaultPresent(&g_drv_regs) != 0U) ||
      (HAL_GPIO_ReadPin(DRV_FAULT_GPIO_Port, DRV_FAULT_Pin) == GPIO_PIN_RESET) ||
      (HAL_GPIO_ReadPin(DRV_OCTW_GPIO_Port, DRV_OCTW_Pin) == GPIO_PIN_RESET))
  { Trip("INITIAL_DEVICE_STATUS", DRV_OK); return; }

  r = DRV8301_Configure();
  if (r != DRV_OK) { Trip("CONFIGURE", r); return; }
  r = DRV8301_TestGainReadback();
  if (r != DRV_OK) { Trip("GAIN_READBACK_TEST", r); return; }
  g_drv_gain_test_passed = 1U;
  r = DRV8301_ReadAll(&g_drv_regs);
  if (r != DRV_OK) { Trip("FINAL_READ", r); return; }
  if ((FaultPresent(&g_drv_regs) != 0U) ||
      (ConfigurationMatches(&g_drv_regs) == 0U) ||
      (PwmInputsAreOff() == 0U) ||
      (HAL_GPIO_ReadPin(DRV_FAULT_GPIO_Port, DRV_FAULT_Pin) == GPIO_PIN_RESET) ||
      (HAL_GPIO_ReadPin(DRV_OCTW_GPIO_Port, DRV_OCTW_Pin) == GPIO_PIN_RESET))
  { Trip("FINAL_STATUS_OR_INTERLOCK", DRV_OK); return; }

  g_drv_error = DRV_OK;
  g_drv_fault_latched = 0U;
  g_drv_ready = 1U;
  Text("PASS: gain20 -> gain40 -> gain20, each read back.\r\n");
  Text("READY: 6PWM inputs OFF; gain20; OCP latch; DC_CAL=0.\r\n");
  PrintSnapshot();
}

static void ServiceDriver(uint8_t print)
{
  DRV8301_Result r;
  if (g_drv_ready == 0U) { return; }
  if (PwmInputsAreOff() == 0U)
  { Trip("PWM_INPUT_INTERLOCK", DRV_OK); return; }
  if ((HAL_GPIO_ReadPin(DRV_FAULT_GPIO_Port, DRV_FAULT_Pin) == GPIO_PIN_RESET) ||
      (HAL_GPIO_ReadPin(DRV_OCTW_GPIO_Port, DRV_OCTW_Pin) == GPIO_PIN_RESET))
  {
    r = DRV8301_ReadAll(&g_drv_regs);
    Trip("FAULT_OR_WARNING_PIN", r);
    return;
  }
  if (print != 0U)
  {
    r = DRV8301_ReadAll(&g_drv_regs);
    if (r != DRV_OK) { Trip("PERIODIC_SPI", r); return; }
    if ((FaultPresent(&g_drv_regs) != 0U) ||
        (ConfigurationMatches(&g_drv_regs) == 0U))
    { Trip("STATUS_OR_CONFIGURATION_CHANGED", DRV_OK); return; }
    PrintSnapshot();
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
  MX_TIM1_Init();
  MX_SPI3_Init();
  /* USER CODE BEGIN 2 */
  uint8_t command;
  uint32_t report_tick;
  MotorPWM_TestStop();
  HAL_GPIO_WritePin(DRV_DC_CAL_GPIO_Port, DRV_DC_CAL_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(DRV_CS_GPIO_Port, DRV_CS_Pin, GPIO_PIN_SET);
  Text("STEP3: DRV8301 SPI diagnostics; motor disconnected; PWM OFF.\r\n");
  Text("e=prepare, r=read, t=gain test, d/0=disable. No PWM-start command.\r\n");
  Text("Check all six MCU PWM inputs LOW before sending e.\r\n");
  report_tick = HAL_GetTick();
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    ServiceDriver(0U);
    if (HAL_UART_Receive(&huart2, &command, 1U, 0U) == HAL_OK)
    {
      if ((command == 'e') || (command == 'E'))
      {
        PrepareDriver();
      }
      else if ((command == 'd') || (command == 'D') || (command == '0'))
      {
        MotorPWM_TestStop();
        g_drv_ready = 0U;
        Text("DISABLED: EN=0, MOE=0. Registers below are cached, not live.\r\n");
        PrintSnapshot();
      }
      else if ((command == 'r') || (command == 'R'))
      {
        if (g_drv_ready != 0U) { ServiceDriver(1U); }
        else
        {
          Text("DRIVER DISABLED: cached snapshot only; no SPI while EN=0.\r\n");
          PrintSnapshot();
        }
      }
      else if ((command == 't') || (command == 'T'))
      {
        if (g_drv_ready != 0U)
        {
          DRV8301_Result r = DRV8301_TestGainReadback();
          if (r != DRV_OK) { Trip("GAIN_READBACK_TEST", r); }
          else
          {
            g_drv_gain_test_passed = 1U;
            Text("PASS: gain20 -> gain40 -> gain20, each read back.\r\n");
            ServiceDriver(1U);
          }
        }
        else { Text("Not ready. Inspect hardware before sending e.\r\n"); }
      }
    }
    if ((HAL_GetTick() - report_tick) >= 1000U)
    {
      report_tick = HAL_GetTick();
      if (g_drv_ready != 0U) { ServiceDriver(1U); }
      else { Text("STEP3: PWM OFF; driver disabled; waiting.\r\n"); }
    }
    HAL_Delay(1U);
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
  RCC_OscInitStruct.PLL.PLLQ = 7;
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
  __HAL_TIM_MOE_DISABLE_UNCONDITIONALLY(&htim1);
  HAL_GPIO_WritePin(DRV_EN_GPIO_Port, DRV_EN_Pin, GPIO_PIN_RESET);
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
