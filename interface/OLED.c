#include "OLED.h"
#include "OLED_Font.h"
#include "i2c.h"

#include <stddef.h>


#define OLED_I2C_ADDRESS        0x78U
#define OLED_I2C_TIMEOUT_MS     10U

#define OLED_WIDTH              128U
#define OLED_PAGE_COUNT         8U
#define OLED_BUFFER_SIZE        1024U


/*
 * OLED显存：
 * 8页，每页128字节，总计1024字节。
 */
static uint8_t oled_buffer[OLED_BUFFER_SIZE];

/*
 * I2C发送缓冲区：
 * 1字节控制信息 + 128字节页面数据。
 */
static uint8_t oled_tx_buffer[OLED_WIDTH + 1U];

/* 每一位对应一页是否需要刷新 */
static uint8_t oled_dirty_pages = 0U;

/* 下次优先检查的页面 */
static uint8_t oled_next_page = 0U;

/* OLED是否已经成功初始化 */
static uint8_t oled_available = 0U;


static uint8_t oled_retry_pending = 0U;
static uint32_t oled_last_error_tick = 0U;

/* 连续发送一组OLED命令 */
static HAL_StatusTypeDef OLED_WriteCommands(
    const uint8_t *Commands,
    uint16_t Length)
{
    uint16_t i;

    if ((Commands == NULL) ||
        (Length == 0U) ||
        (Length > OLED_WIDTH))
    {
        return HAL_ERROR;
    }

    /* 0x00表示后续内容为命令 */
    oled_tx_buffer[0] = 0x00U;

    for (i = 0U; i < Length; i++)
    {
        oled_tx_buffer[i + 1U] = Commands[i];
    }

    return HAL_I2C_Master_Transmit(
        &hi2c1,
        OLED_I2C_ADDRESS,
        oled_tx_buffer,
        (uint16_t)(Length + 1U),
        OLED_I2C_TIMEOUT_MS);
}


/* 设置OLED页面和横向起始位置 */
static HAL_StatusTypeDef OLED_SetPageAddress(
    uint8_t Page,
    uint8_t X)
{
    uint8_t Commands[3];

    if ((Page >= OLED_PAGE_COUNT) ||
        (X >= OLED_WIDTH))
    {
        return HAL_ERROR;
    }

    Commands[0] =
        (uint8_t)(0xB0U | Page);

    Commands[1] =
        (uint8_t)(0x10U | ((X & 0xF0U) >> 4U));

    Commands[2] =
        (uint8_t)(X & 0x0FU);

    return OLED_WriteCommands(
        Commands,
        3U);
}


/* 将显存中的一页发送到OLED */
static HAL_StatusTypeDef OLED_TransmitPage(
    uint8_t Page)
{
    uint16_t i;
    uint16_t BufferOffset;

    if (Page >= OLED_PAGE_COUNT)
    {
        return HAL_ERROR;
    }

    if (OLED_SetPageAddress(Page, 0U) != HAL_OK)
    {
        return HAL_ERROR;
    }

    /* 0x40表示后续内容全部为显示数据 */
    oled_tx_buffer[0] = 0x40U;

    BufferOffset =
        (uint16_t)Page * OLED_WIDTH;

    for (i = 0U; i < OLED_WIDTH; i++)
    {
        oled_tx_buffer[i + 1U] =
            oled_buffer[BufferOffset + i];
    }

    return HAL_I2C_Master_Transmit(
        &hi2c1,
        OLED_I2C_ADDRESS,
        oled_tx_buffer,
        OLED_WIDTH + 1U,
        OLED_I2C_TIMEOUT_MS);
}


/* 将指定页面标记为需要刷新 */
static void OLED_MarkPageDirty(uint8_t Page)
{
    if (Page < OLED_PAGE_COUNT)
    {
        oled_dirty_pages |=
            (uint8_t)(1U << Page);
    }
}


void OLED_Init(void)
{
    uint8_t Page;
	oled_retry_pending = 0U;
	oled_last_error_tick = 0U;

    static const uint8_t InitCommands[] =
    {
        0xAEU,             /* 关闭显示 */

        0xD5U, 0x80U,      /* 显示时钟 */
        0xA8U, 0x3FU,      /* 64行 */
        0xD3U, 0x00U,      /* 显示偏移 */
        0x40U,             /* 起始行 */

        0xA1U,             /* 左右方向 */
        0xC8U,             /* 上下方向 */

        0xDAU, 0x12U,      /* COM配置 */
        0x81U, 0xCFU,      /* 对比度 */
        0xD9U, 0xF1U,      /* 预充电 */
        0xDBU, 0x30U,      /* VCOMH */

        0xA4U,             /* 使用显存内容 */
        0xA6U,             /* 正常显示 */

        0x8DU, 0x14U,      /* 开启充电泵 */

        0x20U, 0x02U,      /* 页寻址模式 */

        0xAFU              /* 开启显示 */
    };

    oled_available = 0U;
    oled_dirty_pages = 0U;
    oled_next_page = 0U;

    HAL_Delay(100U);

    /* OLED没有应答时不再反复阻塞主循环 */
    if (HAL_I2C_IsDeviceReady(
            &hi2c1,
            OLED_I2C_ADDRESS,
            3U,
            20U) != HAL_OK)
    {
        return;
    }

    if (OLED_WriteCommands(
            InitCommands,
            (uint16_t)sizeof(InitCommands))
        != HAL_OK)
    {
        return;
    }

    OLED_Clear();

    oled_available = 1U;

    /*
     * 初始化阶段允许一次性清除整块屏幕。
     * 此时电机控制尚未启动。
     */
    for (Page = 0U;
         Page < OLED_PAGE_COUNT;
         Page++)
    {
        if (OLED_TransmitPage(Page) != HAL_OK)
        {
            oled_available = 0U;
            return;
        }
    }

    oled_dirty_pages = 0U;
}


uint8_t OLED_IsAvailable(void)
{
    return oled_available;
}


void OLED_Clear(void)
{
    uint16_t i;

    for (i = 0U;
         i < OLED_BUFFER_SIZE;
         i++)
    {
        oled_buffer[i] = 0U;
    }

    /* 八页全部需要刷新 */
    oled_dirty_pages = 0xFFU;
}


void OLED_ShowChar(
    uint8_t Line,
    uint8_t Column,
    char Char)
{
    uint8_t TopPage;
    uint8_t BottomPage;
    uint8_t X;
    uint8_t FontIndex;
    uint8_t i;

    if ((Line < 1U) ||
        (Line > 4U) ||
        (Column < 1U) ||
        (Column > 16U))
    {
        return;
    }

    if ((Char < ' ') || (Char > '~'))
    {
        Char = '?';
    }

    TopPage =
        (uint8_t)((Line - 1U) * 2U);

    BottomPage =
        (uint8_t)(TopPage + 1U);

    X =
        (uint8_t)((Column - 1U) * 8U);

    FontIndex =
        (uint8_t)(Char - ' ');

    for (i = 0U; i < 8U; i++)
    {
        oled_buffer[
            (uint16_t)TopPage * OLED_WIDTH +
            X + i] =
            OLED_F8x16[FontIndex][i];

        oled_buffer[
            (uint16_t)BottomPage * OLED_WIDTH +
            X + i] =
            OLED_F8x16[FontIndex][i + 8U];
    }

    OLED_MarkPageDirty(TopPage);
    OLED_MarkPageDirty(BottomPage);
}


void OLED_ShowString(
    uint8_t Line,
    uint8_t Column,
    const char *String)
{
    uint8_t i = 0U;

    if (String == NULL)
    {
        return;
    }

    while ((String[i] != '\0') &&
           ((uint8_t)(Column + i) <= 16U))
    {
        OLED_ShowChar(
            Line,
            (uint8_t)(Column + i),
            String[i]);

        i++;
    }
}


static uint32_t OLED_Pow(
    uint32_t X,
    uint32_t Y)
{
    uint32_t Result = 1U;

    while (Y > 0U)
    {
        Result *= X;
        Y--;
    }

    return Result;
}


void OLED_ShowNum(
    uint8_t Line,
    uint8_t Column,
    uint32_t Number,
    uint8_t Length)
{
    uint8_t i;

    for (i = 0U; i < Length; i++)
    {
        OLED_ShowChar(
            Line,
            (uint8_t)(Column + i),
            (char)(
                Number /
                OLED_Pow(
                    10U,
                    (uint32_t)(Length - i - 1U)) %
                10U +
                (uint32_t)'0'));
    }
}


void OLED_ShowSignedNum(
    uint8_t Line,
    uint8_t Column,
    int32_t Number,
    uint8_t Length)
{
    uint8_t i;
    uint32_t AbsoluteNumber;

    if (Number >= 0)
    {
        OLED_ShowChar(
            Line,
            Column,
            '+');

        AbsoluteNumber =
            (uint32_t)Number;
    }
    else
    {
        OLED_ShowChar(
            Line,
            Column,
            '-');

        /*
         * 这种写法也能正确处理INT32_MIN，
         * 避免直接对-2147483648取负数溢出。
         */
        AbsoluteNumber =
            (uint32_t)(-(Number + 1)) + 1U;
    }

    for (i = 0U; i < Length; i++)
    {
        OLED_ShowChar(
            Line,
            (uint8_t)(Column + i + 1U),
            (char)(
                AbsoluteNumber /
                OLED_Pow(
                    10U,
                    (uint32_t)(Length - i - 1U)) %
                10U +
                (uint32_t)'0'));
    }
}


void OLED_ShowHexNum(
    uint8_t Line,
    uint8_t Column,
    uint32_t Number,
    uint8_t Length)
{
    uint8_t i;
    uint8_t SingleNumber;

    for (i = 0U; i < Length; i++)
    {
        SingleNumber =
            (uint8_t)(
                Number /
                OLED_Pow(
                    16U,
                    (uint32_t)(Length - i - 1U)) %
                16U);

        if (SingleNumber < 10U)
        {
            OLED_ShowChar(
                Line,
                (uint8_t)(Column + i),
                (char)(SingleNumber + '0'));
        }
        else
        {
            OLED_ShowChar(
                Line,
                (uint8_t)(Column + i),
                (char)(SingleNumber - 10U + 'A'));
        }
    }
}


void OLED_ShowBinNum(
    uint8_t Line,
    uint8_t Column,
    uint32_t Number,
    uint8_t Length)
{
    uint8_t i;

    for (i = 0U; i < Length; i++)
    {
        OLED_ShowChar(
            Line,
            (uint8_t)(Column + i),
            (char)(
                Number /
                OLED_Pow(
                    2U,
                    (uint32_t)(Length - i - 1U)) %
                2U +
                (uint32_t)'0'));
    }
}


/*
 * 每次调用最多发送一页。
 * 没有脏页时立即返回，不进行I2C通信。
 */
void OLED_RefreshStep(void)
{
    uint8_t Count;
    uint8_t Page;
    uint8_t PageMask;

    /* OLED初始化失败或者没有需要刷新的页面 */
    if ((oled_available == 0U) ||
        (oled_dirty_pages == 0U))
    {
        return;
    }

    /*
     * 上一次发送失败后，等待100ms再尝试。
     * 防止I2C异常时连续阻塞主循环。
     */
    if (oled_retry_pending != 0U)
    {
        if ((uint32_t)(
                HAL_GetTick() -
                oled_last_error_tick) < 100U)
        {
            return;
        }

        oled_retry_pending = 0U;
    }

    /* 从上次页面的下一页开始寻找脏页 */
    for (Count = 0U;
         Count < OLED_PAGE_COUNT;
         Count++)
    {
        Page =
            (uint8_t)(
                (oled_next_page + Count) %
                OLED_PAGE_COUNT);

        PageMask =
            (uint8_t)(1U << Page);

        if ((oled_dirty_pages & PageMask) != 0U)
        {
            if (OLED_TransmitPage(Page) == HAL_OK)
            {
                /*
                 * 本页发送成功，
                 * 清除对应的脏页标志。
                 */
                oled_dirty_pages &=
                    (uint8_t)(~PageMask);

                oled_retry_pending = 0U;
            }
            else
            {
                /*
                 * 发送失败时不清除脏页，
                 * 记录失败时刻，100ms后重试。
                 */
                oled_retry_pending = 1U;
                oled_last_error_tick =
                    HAL_GetTick();
            }

            /* 下一次从后面的页面开始查找 */
            oled_next_page =
                (uint8_t)(
                    (Page + 1U) %
                    OLED_PAGE_COUNT);

            /* 每次调用最多发送一页 */
            return;
        }
    }
}
