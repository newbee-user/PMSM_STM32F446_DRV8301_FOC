#include "drv8301.h"
#include "main.h"
#include "spi.h"

/* SPI3 收发一个16位帧：高字节先传输 */
static HAL_StatusTypeDef DRV8301_Transfer16(uint16_t tx,
                                         uint16_t *rx)
{
    uint8_t tx_data[2];
    uint8_t rx_data[2] = {0};
    HAL_StatusTypeDef status;

    if (rx == NULL)
    {
        return HAL_ERROR;
    }

    *rx = 0U;

    /* 将16位数据拆成两个字节 */
    tx_data[0] = (uint8_t)(tx >> 8);
    tx_data[1] = (uint8_t)(tx & 0xFFU);

    /* 拉低片选，开始一帧 */
    HAL_GPIO_WritePin(SPI3_NSS_GPIO_Port,
                      SPI3_NSS_Pin,
                      GPIO_PIN_RESET);

    /* 连续收发两个字节，共16个时钟 */
    status = HAL_SPI_TransmitReceive(&hspi3,
                                    tx_data,
                                    rx_data,
                                    2U,
                                    10U);

    /* 无论成功或失败，都释放片选 */
    HAL_GPIO_WritePin(SPI3_NSS_GPIO_Port,
                      SPI3_NSS_Pin,
                      GPIO_PIN_SET);

    if (status == HAL_OK)
    {
        /* 将收到的两个字节拼成16位数据 */
        *rx = ((uint16_t)rx_data[0] << 8)
            | (uint16_t)rx_data[1];
    }

    /* 初期调试：留出充足的帧间间隔 */
    HAL_Delay(1U);

    return status;
}
/* 读取一个寄存器，成功时通过 value 返回11位数据 */
HAL_StatusTypeDef DRV8301_ReadRegister(uint8_t address,
                                           uint16_t *value)
{
    uint16_t command;
    uint16_t response;
    HAL_StatusTypeDef status;

    /* DRV8301 当前使用的寄存器地址为0～3 */
    if ((value == NULL) || (address > DRV8301_REG_CONTROL2))
    {
        return HAL_ERROR;
    }

    *value = 0U;

    /* bit15=1：读命令；bit14～11：寄存器地址 */
    command = (uint16_t)(0x8000U | ((uint16_t)address << 11));

    /* 第一帧：发送读请求，丢弃本帧接收结果 */
    status = DRV8301_Transfer16(command, &response);
    if (status != HAL_OK)
    {
        return status;
    }

    /* 第二帧：再次发送相同读请求，接收第一帧的结果 */
    status = DRV8301_Transfer16(command, &response);
    if (status != HAL_OK)
    {
        return status;
    }

    /* bit15为SPI帧错误标志，不是电机故障标志 */
    if ((response & 0x8000U) != 0U)
    {
        return HAL_ERROR;
    }

    /* 检查返回的寄存器地址 */
    if (((response >> 11) & 0x000FU) != address)
    {
        return HAL_ERROR;
    }

    /* 取低11位寄存器数据 */
    *value = response & 0x07FFU;

    return HAL_OK;
}

/*写寄存器*/
HAL_StatusTypeDef DRV8301_WriteRegister(uint8_t address,
                                            uint16_t value)
{
    uint16_t command;
    uint16_t response;

    /* 地址2、3可写；寄存器数据只有11位 */
    if (((address != 2U) && (address != 3U)) ||
        (value > 0x07FFU))
    {
        return HAL_ERROR;
    }

    /* bit15=0：写操作
       bit14～11：寄存器地址
       bit10～0：写入数据 */
    command = (uint16_t)(((uint16_t)address << 11) | value);

    return DRV8301_Transfer16(command, &response);
}


/*设置电流增益，主要作用是给采样电流进行一定倍数的放大*/
HAL_StatusTypeDef DRV8301_SetGain(DRV8301_Gain gain)
{
    uint16_t original;
    uint16_t target;
    uint16_t readback;
    HAL_StatusTypeDef status;

    if ((unsigned int)gain > 3U)
    {
        return HAL_ERROR;
    }

    /* 先读取当前配置 */
    status = DRV8301_ReadRegister(DRV8301_REG_CONTROL2,
                                 &original);
    if (status != HAL_OK)
    {
        return status;
    }

    /* 只修改D3、D2，保留其他配置 */
    target = (uint16_t)(
        (original & (uint16_t)~0x000CU)
        | ((uint16_t)gain << 2));

    /* 写入新配置 */
    status = DRV8301_WriteRegister(DRV8301_REG_CONTROL2,
                                  target);
    if (status != HAL_OK)
    {
        return status;
    }

    /* 读回确认 */
    status = DRV8301_ReadRegister(DRV8301_REG_CONTROL2,
                                 &readback);
    if (status != HAL_OK)
    {
        return status;
    }

    if (readback != target)
    {
        return HAL_ERROR;
    }

    return HAL_OK;
}


/*六路 PWM 输入模式配置函数*/
HAL_StatusTypeDef DRV8301_SetPWM6(void)
{
    uint16_t original;
    uint16_t target;
    uint16_t readback;
    HAL_StatusTypeDef status;

    /* 读取控制寄存器1 */
    status = DRV8301_ReadRegister(DRV8301_REG_CONTROL1,
                                 &original);
    if (status != HAL_OK)
    {
        return status;
    }

    /*
     * D3：PWM_MODE，清零选择六路PWM输入。
     * D2：GATE_RESET，写0，避免发出复位命令。
     * 其他配置保持不变。
     */
    target = original & (uint16_t)~0x000CU;

    status = DRV8301_WriteRegister(DRV8301_REG_CONTROL1,
                                  target);
    if (status != HAL_OK)
    {
        return status;
    }

    /* 读回检查 */
    status = DRV8301_ReadRegister(DRV8301_REG_CONTROL1,
                                 &readback);
    if (status != HAL_OK)
    {
        return status;
    }

    if (readback != target)
    {
        return HAL_ERROR;
    }

    return HAL_OK;
}

HAL_StatusTypeDef DRV8301_Configure(void)
{
    HAL_StatusTypeDef status;
    uint16_t original;
    uint16_t target;
    uint16_t readback;

    /* 1. 配置六路PWM输入模式 */
    status = DRV8301_SetPWM6();

    if (status != HAL_OK)
    {
        return status;
    }

    /* 2. 配置20倍电流采样增益 */
    status = DRV8301_SetGain(DRV8301_GAIN_20);

    if (status != HAL_OK)
    {
        return status;
    }

    /* 3. 清除内部两路放大器的校准控制位 */
    status = DRV8301_ReadRegister(DRV8301_REG_CONTROL2,
                                 &original);

    if (status != HAL_OK)
    {
        return status;
    }

    /* D4、D5置0：两路放大器连接正常采样输入 */
    target = original & (uint16_t)~0x0030U;

    status = DRV8301_WriteRegister(DRV8301_REG_CONTROL2,
                                  target);

    if (status != HAL_OK)
    {
        return status;
    }

    /* 4. 读回确认 */
    status = DRV8301_ReadRegister(DRV8301_REG_CONTROL2,
                                 &readback);

    if (status != HAL_OK)
    {
        return status;
    }

    if (readback != target)
    {
        return HAL_ERROR;
    }

    return HAL_OK;
}

/* drv8301.c */
//这是 **三元运算符 `? :`**，格式固定：条件 ? 条件成立时返回的值 : 条件不成立时返回的值`
uint8_t DRV8301_IsFaultActive(void)
{
    return (HAL_GPIO_ReadPin(FAULT_GPIO_Port, FAULT_Pin) == GPIO_PIN_RESET) ? 1U : 0U;
}

HAL_StatusTypeDef DRV8301_ReadFaultStatus(
    DRV8301_FaultStatus *status)
{
    uint16_t status1;
    uint16_t status2;

    if (status == NULL)
    {
        return HAL_ERROR;
    }

    if (DRV8301_ReadRegister(
            DRV8301_REG_STATUS1,
            &status1) != HAL_OK)
    {
        return HAL_ERROR;
    }

    if (DRV8301_ReadRegister(
            DRV8301_REG_STATUS2,
            &status2) != HAL_OK)
    {
        return HAL_ERROR;
    }

    /* DRV8301每个寄存器的有效数据为D10～D0 */
    status->status1 = status1 & DRV8301_DATA_MASK;
    status->status2 = status2 & DRV8301_DATA_MASK;
	
	/* 解析Status Register 1 */
	status->fault =
		(uint8_t)((status->status1 >> 10U) & 0x01U);

	status->gvdd_uv =
		(uint8_t)((status->status1 >> 9U) & 0x01U);

	status->pvdd_uv =
		(uint8_t)((status->status1 >> 8U) & 0x01U);

	status->overtemperature_shutdown =
		(uint8_t)((status->status1 >> 7U) & 0x01U);

	status->overtemperature_warning =
		(uint8_t)((status->status1 >> 6U) & 0x01U);

	status->fet_ha_overcurrent =
		(uint8_t)((status->status1 >> 5U) & 0x01U);

	status->fet_la_overcurrent =
		(uint8_t)((status->status1 >> 4U) & 0x01U);

	status->fet_hb_overcurrent =
		(uint8_t)((status->status1 >> 3U) & 0x01U);

	status->fet_lb_overcurrent =
		(uint8_t)((status->status1 >> 2U) & 0x01U);

	status->fet_hc_overcurrent =
		(uint8_t)((status->status1 >> 1U) & 0x01U);

	status->fet_lc_overcurrent =
		(uint8_t)(status->status1 & 0x01U);

	/* 解析Status Register 2 */
	status->gvdd_ov =
		(uint8_t)((status->status2 >> 7U) & 0x01U);

	status->device_id =
		(uint8_t)(status->status2 & 0x0FU);

    return HAL_OK;
}

