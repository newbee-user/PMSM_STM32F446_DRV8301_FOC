#include "motor_command.h"
#include "uart_receiver.h"

#include <stdlib.h>
#include <string.h>

#define MOTOR_COMMAND_BUFFER_SIZE       32U
#define MOTOR_COMMAND_SPEED_LIMIT_RPM   3000L
#define MOTOR_COMMAND_POSITION_LIMIT_DEG    3600L


uint8_t MotorCommand_Read(
    MotorCommand_Data *command)
{
    char line[MOTOR_COMMAND_BUFFER_SIZE];
    char *end_pointer;
    long speed;
	long position;       /* 新增：解析位置命令 */

    if (command == NULL)
    {
        return 0U;
    }

    /* 当前没有收到一整行命令 */
    if (UARTReceiver_GetLine(
            line,
            sizeof(line)) == 0U)
    {
        return 0U;
    }

    /* 默认认为命令无效 */
    command->type = MOTOR_COMMAND_INVALID;
    command->speed_rpm = 0;
	command->position_deg = 0;

    /* 平滑停机命令 */
    if (strcmp(line, "STOP") == 0)
    {
        command->type = MOTOR_COMMAND_STOP;
        return 1U;
    }
	/* 清除故障锁存命令 */
	if (strcmp(line, "CLEAR") == 0)
	{
		command->type =
			MOTOR_COMMAND_CLEAR_FAULT;

		return 1U;
	}
	/* 将电机当前位置设置为机械0° */
	if (strcmp(line, "ZERO") == 0)
	{
		command->type =
			MOTOR_COMMAND_SET_ZERO;

		return 1U;
	}
	
	
	/* 位置命令，例如P90、P-45、P0 */
	if (line[0] == 'P')
	{
		position = strtol(
					   &line[1],
					   &end_pointer,
					   10);

		/*
		 * P0也是合法位置命令，
		 * 因此这里不判断position是否等于0。
		 */
		if ((end_pointer != &line[1]) &&
			(*end_pointer == '\0') &&
			(position >=
				-MOTOR_COMMAND_POSITION_LIMIT_DEG) &&
			(position <=
				 MOTOR_COMMAND_POSITION_LIMIT_DEG))
		{
			command->type =
				MOTOR_COMMAND_POSITION;

			command->position_deg =
				(int32_t)position;
		}

		return 1U;
	}


    /* 转速命令，例如S1000或S-500 */
    if (line[0] == 'S')
    {
        speed = strtol(
                    &line[1],
                    &end_pointer,
                    10);

        if ((end_pointer != &line[1]) &&
            (*end_pointer == '\0') &&
            (speed != 0L) &&
            (speed >= -MOTOR_COMMAND_SPEED_LIMIT_RPM) &&
            (speed <=  MOTOR_COMMAND_SPEED_LIMIT_RPM))
        {
            command->type = MOTOR_COMMAND_SPEED;
            command->speed_rpm = (int16_t)speed;
        }
    }

    return 1U;
}
