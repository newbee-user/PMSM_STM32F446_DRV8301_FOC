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

static volatile uint8_t uart_restart_pending = 0U;


/* 启动串口中断接收 */
HAL_StatusTypeDef UARTReceiver_Init(
    UART_HandleTypeDef *huart)
{
    HAL_StatusTypeDef status;

    if (huart == NULL)
    {
        return HAL_ERROR;
    }

    receiver_uart = huart;
    receiver_index = 0U;
    receiver_line_ready = 0U;
    uart_restart_pending = 0U;

    /* 启动第一次单字节中断接收 */
    status = HAL_UART_Receive_IT(
                 receiver_uart,
                 &receiver_byte,
                 1U);

    /*
     * 第一次启动失败时，也交给主循环继续尝试恢复。
     */
    if (status != HAL_OK)
    {
        uart_restart_pending = 1U;
    }

    /* 必须返回本次初始化结果 */
    return status;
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

/*
 * UART发生奇偶校验、噪声、帧错误或者ORE溢出时，
 * HAL会调用此函数。
 */
void HAL_UART_ErrorCallback(
    UART_HandleTypeDef *huart)
{
    /* 只处理本模块注册的串口 */
    if ((receiver_uart == NULL) ||
        (huart != receiver_uart))
    {
        return;
    }

    /*
     * 不在中断中执行复杂恢复，
     * 只通知主循环重新启动接收。
     */
    uart_restart_pending = 1U;
}
/*
 * 在主循环中持续调用。
 * 当UART接收发生错误时，自动恢复单字节中断接收。
 */
void UARTReceiver_Service(void)
{
    HAL_StatusTypeDef status;
    uint32_t primask;

    if ((receiver_uart == NULL) ||
        (uart_restart_pending == 0U))
    {
        return;
    }

    /*
     * 先清除恢复请求。
     * 如果后面的重新接收仍然失败，
     * 会再次将它设置为1。
     */
    uart_restart_pending = 0U;

    /*
     * 发生UART错误以后，当前正在接收的半条命令
     * 可能已经不完整，因此将它丢弃。
     *
     * 如果已经有一条完整命令等待主循环处理，
     * 则保留该完整命令。
     */
    primask = __get_PRIMASK();
    __disable_irq();

    if (receiver_line_ready == 0U)
    {
        receiver_index = 0U;
    }

    __set_PRIMASK(primask);

    /*
     * 终止已经异常的接收过程，
     * 将HAL内部RxState恢复到READY。
     */
    status =
        HAL_UART_AbortReceive(receiver_uart);

    if (status != HAL_OK)
    {
        uart_restart_pending = 1U;
        return;
    }

    /*
     * STM32F4通过读取SR和DR清除ORE标志。
     * HAL宏负责完成这个操作。
     */
    __HAL_UART_CLEAR_OREFLAG(receiver_uart);

    /* 重新启动单字节中断接收 */
    status =
        HAL_UART_Receive_IT(
            receiver_uart,
            &receiver_byte,
            1U);

    if (status != HAL_OK)
    {
        /*
         * 本次恢复失败，
         * 下一轮主循环继续尝试。
         */
        uart_restart_pending = 1U;
    }
}
