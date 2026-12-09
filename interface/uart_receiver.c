#include "uart_receiver.h"

/* 当前由本模块管理的串口 */
static UART_HandleTypeDef *receiver_uart = NULL;

/* HAL每次接收一个字节 */
static uint8_t receiver_byte;

/* 一条完整命令的缓存 */
static volatile char receiver_line[
    UART_RECEIVER_LINE_SIZE];

/* 当前已经收到的字符数量 */
static volatile uint16_t receiver_index = 0U;

/* 1表示已经收到一条完整命令 */
static volatile uint8_t receiver_line_ready = 0U;


/* 启动串口中断接收 */
HAL_StatusTypeDef UARTReceiver_Init(
    UART_HandleTypeDef *huart)
{
    if (huart == NULL)
    {
        return HAL_ERROR;
    }

    receiver_uart = huart;
    receiver_index = 0U;
    receiver_line_ready = 0U;

    return HAL_UART_Receive_IT(
               receiver_uart,
               &receiver_byte,
               1U);
}


/* HAL完成一个字节接收后调用 */
void HAL_UART_RxCpltCallback(
    UART_HandleTypeDef *huart)
{
    /* 只处理本模块注册的串口 */
    if ((receiver_uart == NULL) ||
        (huart != receiver_uart))
    {
        return;
    }

    /*
     * 上一条命令尚未被主循环取走时，
     * 暂时不接收新的命令内容。
     */
    if (receiver_line_ready == 0U)
    {
        /* 回车或换行表示一条命令结束 */
        if ((receiver_byte == '\r') ||
            (receiver_byte == '\n'))
        {
            /* 忽略空命令 */
            if (receiver_index > 0U)
            {
                receiver_line[receiver_index] = '\0';
                receiver_line_ready = 1U;
            }
        }
        else
        {
            if (receiver_index <
                (UART_RECEIVER_LINE_SIZE - 1U))
            {
                receiver_line[receiver_index] =
                    (char)receiver_byte;

                receiver_index++;
            }
            else
            {
                /* 命令过长，丢弃当前内容 */
                receiver_index = 0U;
            }
        }
    }

    /* 重新启动下一个字节的接收 */
    (void)HAL_UART_Receive_IT(
        receiver_uart,
        &receiver_byte,
        1U);
}


/* 主循环取出一条完整命令 */
uint8_t UARTReceiver_GetLine(
    char *destination,
    uint16_t destination_size)
{
    uint16_t index;
    uint32_t primask;

    if ((destination == NULL) ||
        (destination_size == 0U))
    {
        return 0U;
    }

    if (receiver_line_ready == 0U)
    {
        return 0U;
    }

    /* 复制命令，同时保证目标字符串以'\0'结束 */
    index = 0U;

    while ((index < (destination_size - 1U)) &&
           (receiver_line[index] != '\0'))
    {
        destination[index] =
            (char)receiver_line[index];

        index++;
    }

    destination[index] = '\0';

    /*
     * 清除状态时暂时关闭中断，
     * 防止接收中断与主循环同时修改状态。
     */
    primask = __get_PRIMASK();
    __disable_irq();

    receiver_index = 0U;
    receiver_line_ready = 0U;

    __set_PRIMASK(primask);

    return 1U;
}
