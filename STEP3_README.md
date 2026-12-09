# 第三步：DRV8301 SPI配置读回与故障诊断

当前主程序为第三步。STEP2_README.md仅作上一阶段记录，第三步没有启动PWM的串口命令。以此前通过的PWM阶段工程为基础建立独立副本；本次再次附带的基础7z工程不包含此前新增的PWM模块，因此本阶段承接已保存的第二步版本。

## 1. 本阶段目标和边界

完成SPI3通信、DRV8301寄存器读写、配置读回、两路电流放大器增益切换、故障状态显示。电机三相线继续断开。芯片准备过程中可拉高EN_GATE，但六路MCU PWM输入必须一直为低，TIM1 MOE/CEN和通道输出使能均保持关闭。

本工程不是最终电机运行固件；VDS过流阈值尚未针对电机和MOSFET热态导通电阻设计，也未接入同步电流保护、编码器或FOC算法。

## 2. 使用顺序

1. 解压到新的英文目录，打开 `MDK-ARM/PMSM_F446_FOC.uvprojx`。
2. 在本地Keil Rebuild，无错误后下载。首次无需先执行CubeMX Generate Code。
3. USART2仍为115200、8N1；PA2=TX、PA3=RX。
4. 复位后默认EN_GATE=0、MOE=0。先测六个MCU PWM引脚均为低，电机断开。
5. 串口使用普通文本发送字符 `e`，不使用HEX发送。
6. 检查增益读回PASS、READY及四个寄存器的打印结果。
7. 使用 `r`重复读取；`t`重复增益测试；`d`关闭；再次 `e`重新准备。

所有命令都不会启动PWM。出现LATCHED后先排查原因；程序不会自动重试。

## 3. 硬件与CubeMX对照

| 功能 | 引脚 | 配置 |
|---|---|---|
| SPI时钟 | PC10 | SPI3_SCK，AF6 |
| SPI接收 | PC11 | SPI3_MISO，AF6 |
| SPI发送 | PC12 | SPI3_MOSI，AF6 |
| 片选 | PA15 / DRV_CS | 软件GPIO，默认高 |
| 使能 | PB8 / DRV_EN | GPIO，默认低 |
| 放大器校准 | PB9 / DRV_DC_CAL | GPIO，本阶段保持低 |
| 故障输出 | PD2 / DRV_FAULT | GPIO输入，No Pull，板上已有上拉 |
| 过流/过温提示 | PB4 / DRV_OCTW | GPIO输入，No Pull，板上已有上拉 |

| SPI3参数 | 设置 |
|---|---|
| Mode | Full Duplex Master |
| Data Size | 8 bit |
| CPOL | Low |
| CPHA | 2 Edge，SPI mode 1 |
| First Bit | MSB first |
| NSS | Software |
| Prescaler | 64 |
| 实际时钟 | APB1=42MHz，SCK=656.25kHz |
| CRC / TI Mode | Disable |
| DMA / NVIC | 本阶段不启用 |

SYS保持Serial Wire，释放PA15和PB4的JTAG复用。SPI3没有定时器的倍频规则，不能拿84MHz来计算它的SCK。

IOC已同步手工编辑SPI和GPIO参数；本环境未运行CubeMX界面重新生成。后续若重新生成，核对引脚、SPI模式、HAL_SPI_MODULE_ENABLED及Keil源文件列表，避免出现重复MSP函数。

## 4. 初始化和EN_GATE时序

`e`命令执行：

1. MotorPWM_TestStop：无条件清MOE，停止六路PWM，EN_GATE低。
2. EN_GATE保持低至少2ms，完成完整复位，避开10～20us低脉冲的复位过渡区。
3. 检查MOE=0、CEN=0、通道使能关闭，并读取六个PWM引脚确认均低。
4. EN_GATE拉高，等待20ms，为数据手册最大10ms就绪时间留余量。
5. 读取初始状态和控制寄存器，检查故障脚与状态。
6. 写入配置并逐项读回。
7. 执行增益20倍→40倍→20倍测试，每次写后读回核对。
8. 再次读取状态、配置和引脚，全部满足才置READY=1。

EN_GATE低时不执行SPI传输。完整关闭芯片后内部寄存器可能恢复默认，因此要先记录诊断，再关闭；关闭后打印的是缓存快照，不是实时SPI读数。

拉高EN_GATE是唤醒驱动、放大器和内部电源的必要步骤，不代表允许输出PWM。六PWM模式下保持六个输入低，不能沿用第二步的默认PWM测试主循环。本阶段main.c已移除所有PWM启动命令。

## 5. SPI帧原理与源码

命令16位：D15=读写，D14..D11=地址，D10..D0=数据。读为1，写为0。

每一帧用两个8位字节发送，高字节先发，片选在两个字节期间连续保持低。片选高低前后增加时间保护。SPI传输失败也会释放片选。

读命令结果在下一帧返回。DRV8301_ReadRegister发送同一读命令两次，舍弃第一帧返回值，使用第二帧结果，并检查SPI帧故障位和回传地址。不能把第一帧接收值直接当成本次读取结果。

示例：读Control2发送0x9800；写20倍增益、其余Control2相关功能为0时发送0x1804；写40倍增益为0x1808。若逻辑分析仪观察完整响应帧，可能看到地址位包含在0x1804中；串口C2只打印剥离地址后的11位数据0x0004。

| 文件 | 内容 |
|---|---|
| spi.c/.h | SPI3和PC10/11/12初始化 |
| drv8301.c/.h | SPI帧、下一帧响应、寄存器校验、增益测试 |
| main.c | 关闭输出的互锁、准备流程、串口显示、诊断锁存 |
| gpio.c/main.h | PD2与PB4输入、引脚标签 |
| stm32f4xx_hal_conf.h | 开启SPI驱动模块 |
| .uvprojx | 加入SPI HAL及新增源文件 |

接口包括DRV8301_ReadRegister、DRV8301_WriteVerified、DRV8301_ReadAll、DRV8301_Configure、DRV8301_TestGainReadback。它们是阻塞台架诊断接口，不可放入后续16kHz控制中断。

## 6. 本阶段配置值

Control1保留芯片完整复位后读到的OC_ADJ_SET与栅极驱动电流档位；清除复位位，选择六PWM及过流锁存关断模式。未宣称默认VDS门限适合实际电机，后续功率运行前需重新设计。

Control2最终为0x0004：放大倍数20，两个放大器正常测量，校准位关闭，同时报告过流/过温提示，其余相关功能保持所选默认状态。中间测试写0x0008后，最终恢复0x0004。

本阶段不是实际模拟增益精度测试。20/40/20读回验证通信和寄存器控制；实际电流幅值、方向、偏置以及模拟放大比例将在下一阶段通过ADC和已知电流验证。

## 7. 串口与验收输出

| 命令 | 功能 |
|---|---|
| e | 在PWM全部关闭的互锁下，完整复位并准备芯片 |
| r | READY时实时读取；关闭时仅显示缓存并明确标记 |
| t | READY时重复20/40/20寄存器测试 |
| d或0 | 关闭芯片，保持PWM关闭 |

成功示例（C1和S2示意值不作固定要求）：

```text
PASS: gain20 -> gain40 -> gain20, each read back.
READY: 6PWM inputs OFF; gain20; OCP latch; DC_CAL=0.
LAST SNAPSHOT valid=0x000F S1=0x0000 S2=... C1=... C2=0x0004
LIVE EN=1 nFAULT=1 nOCTW=1 MOE=0 READY=1 LATCH=0
```

valid=0xF表示四个寄存器均成功读取；部分读取失败时valid可小于0xF，未读取字段的0不代表正常。

| 项目 | 通过标准 | 记录 |
|---|---|---|
| 目标编译 | Keil Rebuild无错误 | 待填写 |
| 上电默认 | PB8低，六路PWM引脚低 | 待填写 |
| e准备 | PASS及READY=1 | 待填写 |
| SPI读回 | valid=0xF，重复读取稳定 | 待填写 |
| Control1 | 六PWM，OCP锁存模式 | 待填写 |
| Control2 | 最终0x0004 | 待填写 |
| 增益测试 | 每次t均20→40→20读回成功 | 待填写 |
| 故障状态 | S1=0，S2的GVDD_OV位为0，nFAULT/nOCTW均高 | 待填写 |
| 功率控制输入 | 准备后六路仍低，MOE=0，CEN=0 | 待填写 |
| d关闭 | PB8低，PWM仍关闭，不再做SPI实时读取 | 待填写 |
| 重新e | 显式重新准备，配置重新写入并读回 | 待填写 |

状态寄存器2含Device ID，所以不能简单要求S2整体等于0。GVDD_OV为其D7（0x0080），Device ID在低4位。

## 8. 故障诊断

S1状态位从D10到D0：FAULT_SUMMARY、GVDD_UV、PVDD_UV、OTSD、OTW、FETHA_OC、FETLA_OC、FETHB_OC、FETLB_OC、FETHC_OC、FETLC_OC。SPI完整响应帧的D15是SPI帧格式错误，与S1中的设备故障位不同。

程序在主循环检查故障脚，并定期读取配置。发生异常后记录快照/引脚，关闭EN_GATE并锁存，不自动恢复。该诊断轮询不是最终实时故障保护链路，也没有完成BKIN硬件保护验证。

可观察变量：g_drv_ready、g_drv_fault_latched、g_drv_gain_test_passed、g_drv_regs、g_drv_error、g_drv_last_rx_frame、g_drv_last_hal_status、g_drv_fault_pin_at_trip和g_drv_octw_pin_at_trip。

若打印LATCHED且transport=OK，表示SPI传输可以成功，但故障状态或PWM互锁不满足，不是整个测试通过。关闭后的LIVE故障脚可能变化，故障时的引脚值以captured字段为准；寄存器字段是最后一次完整或部分读取快照。

不要通过短接电源或让功率级过流来测试。关闭测试使用d；寄存器读回异常及超时已在宿主模型中测试。

## 9. 排查顺序

- HAL_SPI_ERROR：查看HAL状态、供电、SPI初始化与片选。先确认数据线未短路。
- SPI_RESPONSE_ADDRESS_ERROR、SPI_FRAME_ERROR：检查CPOL低、CPHA第二边沿、16时钟同一CS窗口、高字节先发、延后一帧取数，以及PC11/MISO接线。
- REGISTER_READBACK_MISMATCH：检查MOSI、片选、SPI模式和命令位；读写可能只有一个方向正常。
- INITIAL_DEVICE_STATUS：先看S1的PVDD_UV/GVDD_UV或过温/过流指示，检查母线、内部电源和器件状态，不反复发送e掩盖原因。
- PWM_INPUT_INTERLOCK：六路输入中至少一项不满足关闭条件。保持EN低，检查是否下载了正确的第三步main.c、OIS/OSSI、GPIO复用或线路电平。
- 读数全0或全1：不能当作通信正常；地址检查和增益读回测试应拒绝这类错误。

必要时可测VDD_SPI约3.3V、REF约3.3V，芯片正常工作且无电流时SO1/SO2应接近REF/2。不要外部给内部稳压输出脚供电；这些只是辅助供电检查，不能替代下一阶段的ADC校准。

## 10. 已完成的离线检查与限制

修改后的全部Core源码与SPI/TIM HAL已通过宿主GCC C99语法检查。使用实际drv8301.c配合模拟SPI流水线执行：延迟响应、两个字节同CS、配置掩码、20/40/20读回、EN低禁止通信、全0/全1及错误响应拒绝、设备故障与SPI故障区分、超时释放片选、写入失败后的20倍恢复尝试、只读寄存器写入拦截等检查。

另核对Keil工程XML、文件路径、IOC与代码参数、当前main.c无PWM启动命令。以上均不是ARMCC/Keil目标编译链接或实机验证；本环境没有目标工具链和板卡。通过本节台架验收后，下一阶段接入母线电压和相电流ADC采样、零点校准。

参考：TI DRV8301数据手册SLOS719F第6.8、7.4、7.5、7.6节，https://www.ti.com/lit/ds/symlink/drv8301.pdf 。
