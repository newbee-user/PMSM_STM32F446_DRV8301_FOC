#ifndef UART_RECEIVER_H
#define UART_RECEIVER_H

#include "stm32f4xx_hal.h"

#define UART_RECEIVER_LINE_SIZE    32U

/* 启动指定串口的中断接收 */
HAL_StatusTypeDef UARTReceiver_Init(
    UART_HandleTypeDef *huart);

/*
 * 主循环读取一条完整命令。
 * 返回1：读取到命令；
 * 返回0：当前没有完整命令。
 */
uint8_t UARTReceiver_GetLine(
    char *destination,
    uint16_t destination_size);
/*
 * UART接收错误恢复服务。
 * 必须在主循环中持续调用。
 */
void UARTReceiver_Service(void);
#endif
