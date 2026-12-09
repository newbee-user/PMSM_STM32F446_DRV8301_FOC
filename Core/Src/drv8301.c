/* DRV8301: mode-1 SPI, software CS, two bytes per complete 16-bit frame.
   These blocking diagnostic functions must not run in the fast-control ISR. */
#include "drv8301.h"
#include "spi.h"

volatile uint16_t g_drv_last_rx_frame = 0U;
volatile uint8_t g_drv_last_hal_status = 0U;

static void SpiGuard(void)
{
    volatile uint32_t n;
    /* At 168 MHz, >=64 NOP instructions already exceed the 50ns CS guard. */
    for (n = 0U; n < 64U; ++n) { __NOP(); }
}

static DRV8301_Result Transfer16(uint16_t command, uint16_t *response)
{
    uint8_t tx[2];
    uint8_t rx[2] = {0U, 0U};
    HAL_StatusTypeDef status;
    if (HAL_GPIO_ReadPin(DRV_EN_GPIO_Port, DRV_EN_Pin) != GPIO_PIN_SET)
    {
        return DRV_DISABLED;
    }
    tx[0] = (uint8_t)(command >> 8);
    tx[1] = (uint8_t)command;
    HAL_GPIO_WritePin(DRV_CS_GPIO_Port, DRV_CS_Pin, GPIO_PIN_RESET);
    SpiGuard();
    status = HAL_SPI_TransmitReceive(&hspi3, tx, rx, 2U, 20U);
    SpiGuard();
    HAL_GPIO_WritePin(DRV_CS_GPIO_Port, DRV_CS_Pin, GPIO_PIN_SET);
    SpiGuard();
    g_drv_last_hal_status = (uint8_t)status;
    if (status != HAL_OK) { return DRV_SPI_ERROR; }
    *response = (uint16_t)(((uint16_t)rx[0] << 8) | rx[1]);
    g_drv_last_rx_frame = *response;
    return DRV_OK;
}

DRV8301_Result DRV8301_ReadRegister(uint8_t address, uint16_t *value)
{
    uint16_t response;
    uint16_t command;
    DRV8301_Result result;
    if ((address > DRV8301_CONTROL2) || (value == NULL))
    { return DRV_BAD_ARGUMENT; }
    command = (uint16_t)(0x8000U | ((uint16_t)address << 11));
    result = Transfer16(command, &response); /* Previous response is discarded. */
    if (result != DRV_OK) { return result; }
    result = Transfer16(command, &response); /* Response to first read. */
    if (result != DRV_OK) { return result; }
    if ((response & 0x8000U) != 0U) { return DRV_FRAME_ERROR; }
    if (((response >> 11) & 0x000FU) != address) { return DRV_ADDRESS_ERROR; }
    *value = response & DRV8301_DATA_MASK;
    return DRV_OK;
}

DRV8301_Result DRV8301_WriteVerified(uint8_t address, uint16_t value)
{
    uint16_t ignored;
    uint16_t actual;
    DRV8301_Result result;
    if (((address != DRV8301_CONTROL1) && (address != DRV8301_CONTROL2)) ||
        ((value & (uint16_t)~DRV8301_DATA_MASK) != 0U))
    { return DRV_BAD_ARGUMENT; }
    result = Transfer16((uint16_t)(((uint16_t)address << 11) | value), &ignored);
    if (result != DRV_OK) { return result; }
    result = DRV8301_ReadRegister(address, &actual);
    if (result != DRV_OK) { return result; }
    return (actual == value) ? DRV_OK : DRV_VERIFY_ERROR;
}

DRV8301_Result DRV8301_ReadAll(DRV8301_Registers *regs)
{
    DRV8301_Result r;
    if (regs == NULL) { return DRV_BAD_ARGUMENT; }
    regs->status1 = regs->status2 = regs->control1 = regs->control2 = 0U;
    regs->valid_mask = 0U;
    r = DRV8301_ReadRegister(DRV8301_STATUS1, &regs->status1);
    if (r != DRV_OK) { return r; } regs->valid_mask |= 1U;
    r = DRV8301_ReadRegister(DRV8301_STATUS2, &regs->status2);
    if (r != DRV_OK) { return r; } regs->valid_mask |= 2U;
    r = DRV8301_ReadRegister(DRV8301_CONTROL1, &regs->control1);
    if (r != DRV_OK) { return r; } regs->valid_mask |= 4U;
    r = DRV8301_ReadRegister(DRV8301_CONTROL2, &regs->control2);
    if (r != DRV_OK) { return r; } regs->valid_mask |= 8U;
    return DRV_OK;
}

DRV8301_Result DRV8301_Configure(void)
{
    uint16_t c1;
    uint16_t c2;
    DRV8301_Result r;
    r = DRV8301_ReadRegister(DRV8301_CONTROL1, &c1);
    if (r != DRV_OK) { return r; }
    r = DRV8301_ReadRegister(DRV8301_CONTROL2, &c2);
    if (r != DRV_OK) { return r; }
    /* Preserve factory OC_ADJ_SET and gate-current settings.
       Clear RESET/PWM_MODE/OCP_MODE, select 6-PWM and latched OCP.
       Factory VDS threshold is NOT a commissioned motor current limit. */
    c1 = (uint16_t)((c1 & 0x07C3U) | 0x0010U);
    r = DRV8301_WriteVerified(DRV8301_CONTROL1, c1);
    if (r != DRV_OK) { return r; }
    /* Normal sensing, gain20, both warnings, cycle-by-cycle TOFF selection.
       Reserved bits are written as zero. */
    (void)c2;
    return DRV8301_WriteVerified(DRV8301_CONTROL2, DRV8301_GAIN20);
}

DRV8301_Result DRV8301_TestGainReadback(void)
{
    uint16_t c2;
    uint16_t base;
    DRV8301_Result r;
    DRV8301_Result restore;
    r = DRV8301_ReadRegister(DRV8301_CONTROL2, &c2);
    if (r != DRV_OK) { return r; }
    base = (uint16_t)(c2 & (uint16_t)~DRV8301_GAIN_MASK);
    r = DRV8301_WriteVerified(DRV8301_CONTROL2, (uint16_t)(base | DRV8301_GAIN20));
    if (r == DRV_OK)
    {
        r = DRV8301_WriteVerified(DRV8301_CONTROL2, (uint16_t)(base | DRV8301_GAIN40));
    }
    /* Always attempt to restore gain20, even if the test failed. */
    restore = DRV8301_WriteVerified(DRV8301_CONTROL2, (uint16_t)(base | DRV8301_GAIN20));
    return (r != DRV_OK) ? r : restore;
}

const char *DRV8301_ResultText(DRV8301_Result result)
{
    switch (result)
    {
        case DRV_OK: return "OK";
        case DRV_DISABLED: return "EN_GATE_LOW";
        case DRV_BAD_ARGUMENT: return "BAD_ARGUMENT";
        case DRV_SPI_ERROR: return "HAL_SPI_ERROR";
        case DRV_FRAME_ERROR: return "SPI_FRAME_ERROR";
        case DRV_ADDRESS_ERROR: return "SPI_RESPONSE_ADDRESS_ERROR";
        case DRV_VERIFY_ERROR: return "REGISTER_READBACK_MISMATCH";
        default: return "UNKNOWN";
    }
}
