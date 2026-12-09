#include "motor_adc.h"
#include "adc.h"


/* 中断和主循环之间共享的调试数据 */
static volatile uint32_t sync_sample_count = 0U;
static volatile uint16_t sync_ia_raw = 0U;
static volatile uint16_t sync_ib_raw = 0U;
static volatile uint32_t sync_adc2_not_ready = 0U;

/* 真实零偏尚未校准，不使用默认2048冒充有效结果 */
static float current_offset_u = 0.0f;
static float current_offset_v = 0.0f;
static volatile uint8_t current_offsets_ready = 0U;




#define MOTOR_ADC_OFFSET_SAMPLES 1024U
static volatile uint8_t offset_collecting = 0U;
static volatile uint32_t offset_sample_count = 0U;
static uint32_t offset_sum_u = 0U;
static uint32_t offset_sum_v = 0U;


/* 读取一个ADC的注入组Rank 1，仅用于软件触发调试 ,内部辅助函数，读取指定 ADC 的注入组；加 static，只在本文件中使用*/
static HAL_StatusTypeDef MotorADC_ReadInjectedSoftware(
    ADC_HandleTypeDef *hadc,
    uint16_t *value)
{
    HAL_StatusTypeDef status;
    HAL_StatusTypeDef stop_status;

    if ((hadc == NULL) || (value == NULL))
    {
        return HAL_ERROR;
    }

    status = HAL_ADCEx_InjectedStart(hadc);

    if (status != HAL_OK)
    {
        return status;
    }
    //阻塞等待注入组转换完成（等待 JEOC 标志）
    status = HAL_ADCEx_InjectedPollForConversion(hadc, 10U);

    if (status == HAL_OK)
    {
        *value = (uint16_t)HAL_ADCEx_InjectedGetValue(
                              hadc,
                              ADC_INJECTED_RANK_1);
    }

    stop_status = HAL_ADCEx_InjectedStop(hadc);

    /* 优先返回采样错误；采样成功时检查停止操作 */
    if (status != HAL_OK)
    {
        return status;
    }

    return stop_status;
}

/* 依次读取母线电压、U相电流、V相电流的原始值 */
//这部分也是测试用的
HAL_StatusTypeDef MotorADC_ReadRawSoftware(
    MotorADC_RawData *data)
{
    HAL_StatusTypeDef status;
    HAL_StatusTypeDef stop_status;
    MotorADC_RawData result = {0};

    if (data == NULL)
    {
        return HAL_ERROR;
    }

    /* 第一步：ADC1规则组，PC0 / Vbus_AD */
    status = HAL_ADC_Start(&hadc1);

    if (status != HAL_OK)
    {
        return status;
    }
    //阻塞等待规则组转换完成（等待 JEOC 标志）
    status = HAL_ADC_PollForConversion(&hadc1, 10U);

    if (status == HAL_OK)
    {
        result.vbus_raw = (uint16_t)HAL_ADC_GetValue(&hadc1);
    }

    stop_status = HAL_ADC_Stop(&hadc1);

    if (status != HAL_OK)
    {
        return status;
    }

    if (stop_status != HAL_OK)
    {
        return stop_status;
    }

    /* 第二步：ADC1注入组，PC1 / ADC_IA */
    status = MotorADC_ReadInjectedSoftware(&hadc1,
                                           &result.ia_raw);

    if (status != HAL_OK)
    {
        return status;
    }

    /* 第三步：ADC2注入组，PC2 / ADC_IB */
    status = MotorADC_ReadInjectedSoftware(&hadc2,
                                           &result.ib_raw);

    if (status != HAL_OK)
    {
        return status;
    }

    /* 三路全部成功后，才交付本次结果 */
    *data = result;

    return HAL_OK;
}




/* 准备双ADC注入同步采样，等待定时器触发 */
HAL_StatusTypeDef MotorADC_StartInjectedSync(void)
{
    HAL_StatusTypeDef status;

    /* 调用本函数时，TIM1必须尚未开始计数 */
    sync_sample_count = 0U;
    sync_ia_raw = 0U;
    sync_ib_raw = 0U;
	sync_adc2_not_ready = 0U;

    /* 清除可能残留的注入转换状态 */
    __HAL_ADC_CLEAR_FLAG(&hadc1,
                        ADC_FLAG_JEOC | ADC_FLAG_JSTRT);
    __HAL_ADC_CLEAR_FLAG(&hadc2,
                        ADC_FLAG_JEOC | ADC_FLAG_JSTRT);

    /* 从ADC不单独产生转换完成中断 */
    __HAL_ADC_DISABLE_IT(&hadc2, ADC_IT_JEOC);

    /* 先准备ADC2，双模式下等待主ADC同步触发 */
    status = HAL_ADCEx_InjectedStart(&hadc2);

    if (status != HAL_OK)
    {
        return status;
    }

    /* 再准备ADC1，并开启注入转换完成中断 */
    status = HAL_ADCEx_InjectedStart_IT(&hadc1);

    if (status != HAL_OK)
    {
        HAL_ADCEx_InjectedStop(&hadc2);
        return status;
    }

    return HAL_OK;
}

/*
 * 开始收集1024组零电流数据。
 * 调用前必须确保放大器正常工作、真实电流为0。

	offset_collecting 自己定义的**“是否正在收集零偏采样数据”的状态变量**
	0U	没有进行零偏采样
	1U	正在收集零偏采样数据
	开始校准时，将它设置为 1。表示：“从现在起，收到的电流 ADC 数据要用于计算零偏

 */
HAL_StatusTypeDef MotorADC_BeginOffsetCalibration(void)
{
    uint32_t primask;

    primask = __get_PRIMASK();
    __disable_irq();

    if (offset_collecting != 0U)
    {
        __set_PRIMASK(primask);
        return HAL_BUSY;
    }

    /* 重新校准期间，旧零偏不再标记为有效 */
    current_offsets_ready = 0U;

    offset_sum_u = 0U;
    offset_sum_v = 0U;
    offset_sample_count = 0U;

    /* 最后开启收集，避免中断读到尚未初始化的数据 */
    offset_collecting = 1U;

    __set_PRIMASK(primask);

    return HAL_OK;
}
/* 查询已经收集的数据组数：0～1024 */
uint32_t MotorADC_GetOffsetCalibrationCount(void)
{
    return offset_sample_count;
}

/* 每次有效的双ADC采样完成后调用 */
static void MotorADC_CollectOffsetSample(uint16_t raw_u,
                                         uint16_t raw_v)
{
    float offset_u;
    float offset_v;

    if (offset_collecting == 0U)//判断是不是零偏校准状态
    {
        return;
    }

    offset_sum_u += raw_u;
    offset_sum_v += raw_v;
    offset_sample_count++;

    if (offset_sample_count >= MOTOR_ADC_OFFSET_SAMPLES)
    {
        offset_u = (float)offset_sum_u
                   / (float)MOTOR_ADC_OFFSET_SAMPLES;

        offset_v = (float)offset_sum_v
                   / (float)MOTOR_ADC_OFFSET_SAMPLES;

        offset_collecting = 0U;

        /*
         * 使用已有接口保存平均零偏。
         * 若参数检查失败，校准有效标志保持为0。
         */
        if (MotorADC_SetCurrentOffsets(offset_u,
                                       offset_v) != HAL_OK)
        {
            current_offsets_ready = 0U;
        }
    }
}


/* 默认实现：应用层没有提供处理函数时，不执行操作 */
__weak void MotorADC_InjectedSampleCallback(
    uint16_t raw_u,
    uint16_t raw_v)
{
    (void)raw_u;
    (void)raw_v;
}

/* 注入转换完成后，由HAL中断处理函数调用 */
void HAL_ADCEx_InjectedConvCpltCallback(
    ADC_HandleTypeDef *hadc)
{
	if (hadc->Instance == ADC1)
    {
        /*
         * ADC2的JEOC标志置位，
         * 表示它也已经完成注入组转换。
         */
        if (__HAL_ADC_GET_FLAG(&hadc2, ADC_FLAG_JEOC) != RESET)
        {
            sync_ia_raw =
                (uint16_t)HAL_ADCEx_InjectedGetValue(
                    &hadc1,
                    ADC_INJECTED_RANK_1);

            sync_ib_raw =
                (uint16_t)HAL_ADCEx_InjectedGetValue(
                    &hadc2,
                    ADC_INJECTED_RANK_1);
			
			
			/* 新增：需要校准时，累加本组有效数据 */
			MotorADC_CollectOffsetSample(sync_ia_raw, sync_ib_raw);

            /* 清除ADC2标志，为下一次完成检查做准备 */
            __HAL_ADC_CLEAR_FLAG(
                &hadc2,
                ADC_FLAG_JEOC | ADC_FLAG_JSTRT);


			/* 新增：把这组有效采样交给应用层 */
			MotorADC_InjectedSampleCallback(sync_ia_raw, sync_ib_raw);
        }
        else
        {
            /* 不把可能尚未更新的ADC2结果作为新数据 */
            sync_adc2_not_ready++;
        }

        sync_sample_count++;
		

    }
}

/*把得到的数据通过这个函数传入结构体中*/
void MotorADC_GetSyncDebug(MotorADC_SyncDebug *data)
{
    uint32_t primask;

    if (data == NULL)
    {
        return;
    }

    /* 短暂禁止中断，保证三个成员来自同一次快照 */
    primask = __get_PRIMASK();
    __disable_irq();

    data->sample_count = sync_sample_count;
    data->ia_raw = sync_ia_raw;
    data->ib_raw = sync_ib_raw;
	data->adc2_not_ready = sync_adc2_not_ready;

    __set_PRIMASK(primask);
}


//raw原始的，其实就是原始数据
HAL_StatusTypeDef MotorADC_ReadBusRaw(uint16_t *value)
{
    HAL_StatusTypeDef status;

    if (value == NULL)
    {
        return HAL_ERROR;
    }

    /* 启动ADC1规则组：Channel 10 / Vbus_AD */
    status = HAL_ADC_Start(&hadc1);

    if (status != HAL_OK)
    {
        return status;
    }

    /* 等待规则组转换完成 */
    status = HAL_ADC_PollForConversion(&hadc1, 10U);

    if (status == HAL_OK)
    {
        *value = (uint16_t)HAL_ADC_GetValue(&hadc1);
    }

    /*
     * 不调用HAL_ADC_Stop：
     * ADC1还承担持续工作的注入组采样。
     * 规则组未开启连续转换，一次完成后自行等待下一次启动。
     */
    return status;
}


/* 将母线ADC原始值换算为母线电压，单位V */
float MotorADC_BusRawToVoltage(uint16_t raw)
{
    const float adc_reference = 3.3f;
    const float divider_ratio = (95.3f + 4.99f) / 4.99f;

    return ((float)raw / 4095.0f)* adc_reference* divider_ratio;
}

/*
 * 将相电流ADC原始值换算为A。
 * offset为该通道实际校准得到的零电流计数。
 * 按20倍增益、5mΩ采样电阻计算。
 */
float MotorADC_CurrentRawToAmp(uint16_t raw, float offset)
{
    const float adc_reference = 3.3f;
    const float amplifier_gain = 20.0f;
    const float shunt_resistance = 0.005f;

    float count_difference;

    /* 先转成浮点数再相减，允许结果为负数 */
    count_difference = (float)raw - offset;

    return count_difference * adc_reference / (4095.0f * amplifier_gain * shunt_resistance);
}

/* 清除零偏校准状态 */
void MotorADC_ResetCurrentOffsets(void)
{
    uint32_t primask = __get_PRIMASK();

    __disable_irq();
	offset_collecting = 0U;
	offset_sample_count = 0U;
	offset_sum_u = 0U;
	offset_sum_v = 0U;

    current_offsets_ready = 0U;
    current_offset_u = 0.0f;
    current_offset_v = 0.0f;

    __set_PRIMASK(primask);
}

/* 保存校准得到的两相零偏 */
//	保存计算出的零偏
HAL_StatusTypeDef MotorADC_SetCurrentOffsets(float offset_u,
                                             float offset_v)
{
    uint32_t primask;

    /*
     * 这里只检查数值范围。
     * 是否确实在零电流状态采得，
     * 由后续校准流程负责确认。
     * 该判断也会拒绝NaN和无穷大。
     */
    if (!(offset_u > 0.0f && offset_u < 4095.0f) ||
        !(offset_v > 0.0f && offset_v < 4095.0f))
    {
        return HAL_ERROR;
    }

    primask = __get_PRIMASK();
    __disable_irq();

    current_offset_u = offset_u;
    current_offset_v = offset_v;

    /* 两个零偏都写好后，再标记完成 */
    current_offsets_ready = 1U;

    __set_PRIMASK(primask);

    return HAL_OK;
}

/* 查询是否已经保存有效零偏 */
uint8_t MotorADC_CurrentOffsetsReady(void)
{
    return current_offsets_ready;
}



/* 使用已保存的零偏换算电流；未校准时返回HAL_ERROR */
//前两个是输入数据，raw_u和raw_v是U相和V相的adc计数值，第三个是输出结果存放的位置。
HAL_StatusTypeDef MotorADC_ConvertPhaseCurrents(uint16_t raw_u,uint16_t raw_v,MotorADC_PhaseCurrents *currents)
{
    uint32_t primask;
    uint8_t ready;
    float offset_u;
    float offset_v;
    MotorADC_PhaseCurrents result;

    if (currents == NULL)
    {
        return HAL_ERROR;
    }

    if ((raw_u > 4095U) || (raw_v > 4095U))
    {
        return HAL_ERROR;
    }

    /* 一次性取得同一组零偏及其有效状态 */
    primask = __get_PRIMASK();
    __disable_irq();

    ready = current_offsets_ready;
    offset_u = current_offset_u;//零偏校准的u相
    offset_v = current_offset_v;//零偏校准的v相

    __set_PRIMASK(primask);

    if (ready == 0U)
    {
        return HAL_ERROR;
    }

    result.iu = MotorADC_CurrentRawToAmp(raw_u, offset_u);
    result.iv = MotorADC_CurrentRawToAmp(raw_v, offset_v);

    /* 三线制电机：IU + IV + IW = 0 */
    result.iw = -result.iu - result.iv;

    *currents = result;

    return HAL_OK;
}

/* 读取已保存的两相零偏，单位：ADC计数值 */
//	读取保存的零偏，供应用层查看
HAL_StatusTypeDef MotorADC_GetCurrentOffsets(
    float *offset_u,
    float *offset_v)
{
    uint32_t primask;

    if ((offset_u == NULL) || (offset_v == NULL))
    {
        return HAL_ERROR;
    }

    primask = __get_PRIMASK();
    __disable_irq();

    /* 尚未获得可用零偏，不返回校准结果 */
    if (current_offsets_ready == 0U)
    {
        __set_PRIMASK(primask);
        return HAL_ERROR;
    }

    *offset_u = current_offset_u;
    *offset_v = current_offset_v;

    __set_PRIMASK(primask);

    return HAL_OK;
}

