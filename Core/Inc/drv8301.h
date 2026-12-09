#ifndef DRV8301_H
#define DRV8301_H
#ifdef __cplusplus
extern "C" {
#endif
#include "main.h"

#define DRV8301_STATUS1       0U
#define DRV8301_STATUS2       1U
#define DRV8301_CONTROL1      2U
#define DRV8301_CONTROL2      3U
#define DRV8301_DATA_MASK     0x07FFU
#define DRV8301_GAIN_MASK     0x000CU
#define DRV8301_GAIN20        0x0004U
#define DRV8301_GAIN40        0x0008U
#define DRV8301_GVDD_OV       0x0080U

typedef enum
{
    DRV_OK = 0,
    DRV_DISABLED,
    DRV_BAD_ARGUMENT,
    DRV_SPI_ERROR,
    DRV_FRAME_ERROR,
    DRV_ADDRESS_ERROR,
    DRV_VERIFY_ERROR
} DRV8301_Result;

typedef struct
{
    uint16_t status1;
    uint16_t status2;
    uint16_t control1;
    uint16_t control2;
    uint8_t valid_mask; /* Bits 0..3 identify registers read successfully. */
} DRV8301_Registers;

extern volatile uint16_t g_drv_last_rx_frame;
extern volatile uint8_t g_drv_last_hal_status;

DRV8301_Result DRV8301_ReadRegister(uint8_t address, uint16_t *value);
DRV8301_Result DRV8301_WriteVerified(uint8_t address, uint16_t value);
DRV8301_Result DRV8301_ReadAll(DRV8301_Registers *regs);
DRV8301_Result DRV8301_Configure(void);
DRV8301_Result DRV8301_TestGainReadback(void);
const char *DRV8301_ResultText(DRV8301_Result result);

#ifdef __cplusplus
}
#endif
#endif
