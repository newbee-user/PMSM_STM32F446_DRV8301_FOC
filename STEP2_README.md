# 第二步：TIM1三对互补PWM的MCU引脚测试

本工程以本次上传的 PMSM_F446_FOC.7z 为基础建立独立阶段副本。目标是验证 MCU 到 DRV8301 输入端的六路逻辑PWM，尚未接入电流、编码器、SPI驱动准备或FOC算法。本阶段不会让电机转动。

## 1. 使用方式

1. 电机三相线保持断开；按第一步已验证的方法供电。
2. 将压缩包解压到新的英文路径，不覆盖第一步工程。
3. 打开 `MDK-ARM/PMSM_F446_FOC.uvprojx`。
4. 执行 Rebuild，确认编译和链接通过后下载。
5. 串口使用 USART2，PA2=TX，PA3=RX，115200、8N1、无流控。
6. 上电后自动在MCU引脚输出三组名义50%的PWM，PB8/DRV_EN始终为低，DRV8301功率级不使能。

当前环境没有Keil/ARMCC目标编译器，未执行目标编译链接、CubeMX图形界面重新生成或实机测试。已完成修改文件与TIM驱动的宿主GCC语法检查、Keil项目XML及源文件路径检查、寄存器配置与IOC对照，以及使用原HAL宏的MOE关断回归检查。宿主64位平台检查会出现HAL中32位寄存器取反的宽度警告，不等同于ARMCC诊断。

## 2. 本阶段修改

| 文件 | 内容 |
|---|---|
| Core/Src/tim.c、Core/Inc/tim.h | TIM1初始化、六个AF1引脚、死区与空闲状态 |
| Core/Src/motor_pwm_test.c、Core/Inc/motor_pwm_test.h | MCU侧测试启停、占空比更新、强制MOE关断 |
| Core/Src/main.c | 调用TIM1初始化、串口测试命令、保持DRV_EN低、错误时关闭输出 |
| Core/Inc/stm32f4xx_hal_conf.h | 开启HAL_TIM_MODULE_ENABLED |
| MDK-ARM/PMSM_F446_FOC.uvprojx | 加入tim.c和motor_pwm_test.c |
| PMSM_F446_FOC.ioc | 对齐TIM1参数和引脚；PLLQ从2改为7 |

PLLQ改为7后对应48MHz输出，与第一步建议一致；SYSCLK和TIM1仍为168MHz。当前未启用USB。

工程中已带源文件，第一次可以直接Rebuild，无需先按Generate Code。IOC配置已同步编辑，但未在CubeMX界面实际打开重生成；如打开时提示配置调整，应先按下表核对，不能忽略后直接启用功率级。后续CubeMX重生成后，核对测试模块仍列于Keil工程、TIM模块已开启，且不存在重复的TIM1初始化/MSP函数。

## 3. 硬件对应

| 相 | 主输出 | 互补输出 | DRV8301输入网络 |
|---|---|---|---|
| U | PA8 / TIM1_CH1 | PB13 / TIM1_CH1N | PWM_AH / PWM_AL |
| V | PA9 / TIM1_CH2 | PB14 / TIM1_CH2N | PWM_BH / PWM_BL |
| W | PA10 / TIM1_CH3 | PB15 / TIM1_CH3N | PWM_CH / PWM_CL |

PB8=DRV_EN固定低；PB9=DRV_DC_CAL低；PA15=DRV_CS高。不要为了观察MOS栅极波形把PB8改成高。本阶段只测MCU逻辑信号，驱动芯片尚未完成初始化。

## 4. CubeMX对照配置

TIM1通道1、2、3均选择PWM Generation CHx CHxN。确保引脚正好是上表六个；PB0/PB1等替代引脚不得替换PB14/PB15，因为还需保留模拟采样资源。

| 参数 | 设置 |
|---|---|
| Clock Source | Internal Clock |
| Prescaler | 0 |
| Counter Mode | Center Aligned Mode 1 |
| Counter Period / ARR | 5250 |
| Clock Division / CKD | DIV1 |
| Repetition Counter | 0 |
| Auto-reload preload | Enable |
| PWM mode | PWM mode 1，三路一致 |
| Pulse / CCR | 2625，三路一致 |
| CH Polarity | High |
| CHN Polarity | High |
| CH Idle State | Reset |
| CHN Idle State | Reset |
| Fast Mode | Disable |
| Dead Time | 84 |
| Off State Run / OSSR | Enable |
| Off State Idle / OSSI | Enable |
| Lock Level | Off |
| Break | Disable，本图未见nFAULT接入TIM1_BKIN |
| Automatic Output | Disable |
| Master Trigger | Reset，本阶段不用它触发ADC |
| TIM1 NVIC / DMA | 本阶段不启用 |
| 六个PWM引脚 | AF1、Push Pull、No Pull、High Speed |

在168MHz定时器时钟、中心对齐0→ARR→0计数方式下：

`fPWM = 168000000 / (2 × (0+1) × 5250) = 16000 Hz`

PWM周期62.5μs。这里使用中心对齐的2×ARR关系，不套用边沿对齐的ARR+1周期公式。

CKD=DIV1，DTG在线性区：`deadtime = 84 / 168000000 = 500ns`。CubeMX Dead Time填写84，不是500。本阶段测的是MCU死区，实际MOS栅极死区还受DRV8301和外部电路影响。

CHN Polarity选High并不代表它与CH同相。互补关系由定时器生成，不能再人为把CHN极性翻转来“制造互补”。

## 5. 测量顺序

先万用表检查PB8约0V，然后测PWM。示波器两个探头的地均接开发板GND，只测MCU侧3.3V逻辑引脚。

1. PA8与PB13：检查16kHz、相反的有效区间，以及切换期间两路同时为低。
2. PA9与PB14：相同方法。
3. PA10与PB15：相同方法。
4. 时基先用10～20μs/div看周期，再用约100ns/div放大看死区，按仪器采样能力调整。
5. 两个切换方向都检查：主输出下降到互补输出上升、互补输出下降到主输出上升，间隔均应约500ns。

名义50%时，三个CCR均为2625，死区会略缩短引脚实际高电平时间，典型约30.75μs，而不是严格31.25μs。不要仅因示波器显示约49.2%就修改ARR或CCR。

三路都设50%时，PA8/PA9/PA10同相是正常的：它们共用同一个载波计数器。电机三相电压关系由后续随电角度变化的三路调制值形成，本阶段不设置120°载波相移。

## 6. 串口测试命令

发送普通ASCII字符，关闭HEX发送；自动附带的CR/LF会被忽略。

| 字符 | 行为 |
|---|---|
| 1 | U/V/W名义25% |
| 2 | U/V/W名义50% |
| 3 | U/V/W名义75% |
| 4 | U25%、V50%、W75%，便于辨认三相映射 |
| 0、s或S | 停止六路PWM，MOE=0，DRV_EN低 |

停止后，重新发送1～4可恢复相应的MCU测试波形。所有命令都保持PB8低。此串口轮询用于台架测试，不是生产系统紧急停机链路。

## 7. 停止与MOE

此前示意代码中的 `__HAL_TIM_MOE_DISABLE()` 在此HAL版本中有条件：只有各路CCxE和CCxNE全部关闭，才清除MOE。不能用它单独保证运行中的紧急关闭。

本阶段的第一关断动作使用：

```c
__HAL_TIM_MOE_DISABLE_UNCONDITIONALLY(&htim1);
```

随后停止六个HAL通道并关闭计数器。空闲状态设置为Reset并开启OSSI/OSSR，停止后检查六路没有PWM且为预定低电平，同时PB8继续低。不能仅把CCR写0替代此动作：在互补模式下，CCR=0可能让下桥输入持续有效。

HAL_TIM_PWM_Start和HAL_TIMEx_PWMN_Start会自行设置MOE/CEN。本测试始终先确保DRV_EN低，再依次启动各路并统一计数相位；这套MCU测试启动流程不能原样当成功率级的生产启动流程。后续会另行设计经过采样、保护和同步条件检查的使能过程。

## 8. 调试观察与验收

可在Keil观察：

- `g_pwm_test_running`：运行时1，停止后0。
- `g_pwm_test_u/v/w`：250、500、750等千分比指令。
- TIM1 PSC=0、ARR=5250、CCR1/2/3默认2625。
- BDTR低8位DTG=84、运行时MOE=1、停止后MOE=0。
- 运行时CCER的CC1E/CC1NE、CC2E/CC2NE、CC3E/CC3NE均置位。

寄存器和串口只能验证配置与程序状态，不能代替波形测量；万用表也不能验证500ns死区。

| 检查 | 通过标准 | 实测记录 |
|---|---|---|
| 目标编译 | Keil Rebuild无错误 | 待填写 |
| PB8 | 上电、切换、停止均约0V | 待填写 |
| 三对PWM | 六路频率均约16kHz，周期62.5μs | 待填写 |
| 互补与死区 | 每对两个方向均约500ns，两路无同时高 | 待填写 |
| 25/50/75% | 指令改变后对应高电平宽度改变 | 待填写 |
| 相映射 | 命令4得到U25/V50/W75 | 待填写 |
| 停止 | 命令0后无PWM，MOE=0，六路预定低电平 | 待填写 |
| 恢复 | 命令2后恢复名义50%，PB8仍低 | 待填写 |

以上通过后进入第三步：DRV8301的SPI读写、配置读回及故障状态检查。电流采样、编码器、算法接入和实物转动在后续阶段依次完成。

## 9. 常见问题

- 六路都没有PWM：先确认新工程已Rebuild/下载且主循环运行，再查TIM1时钟、CEN、MOE、GPIO复用。
- 主通道有波形、互补通道没有：查PB13/PB14/PB15是否AF1以及PWMN启动是否成功。
- 同一对同时高：先停止，核对OC与OCN极性均High、通道与引脚对应；不能启用驱动。
- 频率约32kHz：核对中心对齐模式和ARR，勿使用向上计数替代。
- 串口无命令响应：确认USART2、TX/RX交叉、共地、115200、文本发送模式。
- DRV栅极无PWM：本阶段PB8低，因此是预期结果；请测MCU输入逻辑线。

参考：STM32F446参考手册RM0390高级定时器章节；本工程随附stm32f4xx_hal_tim.h/.c及stm32f4xx_hal_tim_ex.c。
