/*
 * board.h -- every pin and hardware constant in ONE place.
 * board.h —— 所有引脚和硬件常量集中在一个地方。
 *
 * Two boards are supported, each with its own MCU:
 *   BOARD_DISCOVERY = 0  Custom Audio Buddy PCB, STM32F429VIT6   (hardware/pinout.csv)
 *   BOARD_DISCOVERY = 1  STM32F407G-DISC1 + modules, STM32F407VGT6 (hardware/README.md, "Prototype")
 * Select it in Keil: Project > Options > C/C++ > Define, or with the two
 * targets already set up in keil/AudioBuddy.uvprojx (each target also picks
 * the matching device, STM32F429xx / STM32F407xx define and scatter file).
 * 支持两块板子，各自使用不同的 MCU：
 *   BOARD_DISCOVERY = 0  自制 Audio Buddy PCB，STM32F429VIT6（hardware/pinout.csv）
 *   BOARD_DISCOVERY = 1  STM32F407G-DISC1 + 模块，STM32F407VGT6（hardware/README.md，"Prototype"）
 * 在 Keil 中选择：Project > Options > C/C++ > Define，或者使用
 * keil/AudioBuddy.uvprojx 中已经配置好的两个目标（target）（每个目标同时
 * 选好对应的器件、STM32F429xx / STM32F407xx 宏定义和分散加载文件）。
 *
 * Why two chips work with one source: the STM32F429 and STM32F407 share the
 * reference manual (RM0090) and, in LQFP-100, every pin number and every
 * alternate function this firmware uses (STM32F429 datasheet DS9405 figure 11,
 * tables 10 and 12, compared pin by pin with hardware/netlist.csv). The F429
 * adds 1 MB of flash and 64 KB of SRAM; the only register difference that
 * matters here is the PLLI2SQ field in sys/clock.c.
 * 为什么一份源码能用于两种芯片：STM32F429 和 STM32F407 共用同一本参考手册
 * （RM0090），并且在 LQFP-100 封装下，本固件用到的每个引脚编号和每个复用
 * 功能都相同（STM32F429 数据手册 DS9405 figure 11、tables 10 和 12，已与
 * hardware/netlist.csv 逐引脚核对）。F429 多了 1 MB 闪存和 64 KB SRAM；
 * 这里唯一需要注意的寄存器差异是 sys/clock.c 中的 PLLI2SQ 字段。
 *
 * Pin macros are (PORT, PIN number) pairs. The drivers pass them to the
 * STM32Cube HAL through AB_GPIO_PORT / AB_GPIO_MASK (below), e.g.
 *     HAL_GPIO_WritePin(AB_GPIO_PORT(PIN_SD_CS), AB_GPIO_MASK(PIN_SD_CS), GPIO_PIN_SET);
 * 引脚宏是 (端口, 引脚号) 对。驱动通过下面的 AB_GPIO_PORT / AB_GPIO_MASK 把它们
 * 传给 STM32Cube HAL，例如上面一行。
 */
#ifndef BOARD_H
#define BOARD_H

#include "stm32f4xx_hal.h"   /* STM32Cube HAL v1.8.6 (includes stm32f4xx.h) / STM32Cube HAL v1.8.6（包含 stm32f4xx.h） */

#ifndef BOARD_DISCOVERY
#define BOARD_DISCOVERY 0
#endif

/* The device define (set by the Keil target or compile_check.ps1) must match
 * the board: a wrong pair still compiles, but links for the wrong memory size.
 * 器件宏定义（由 Keil 目标或 compile_check.ps1 设置）必须与板子匹配：配错了
 * 仍能编译，但会按错误的存储器大小链接。
 * HINT: this error means the Keil target's C/C++ Define and the board do not
 *       agree -- regenerate the project with tools/keil/gen_keil_project.py.
 * 提示：出现这个错误说明 Keil 目标的 C/C++ Define 与板子不一致 —— 请用
 *       tools/keil/gen_keil_project.py 重新生成工程。 */
#if BOARD_DISCOVERY
  #if !defined(STM32F407xx)
    #error "Discovery board (STM32F407G-DISC1) needs the STM32F407xx define"
  #endif
  #define MCU_NAME          "STM32F407VGT6"
#else
  #if !defined(STM32F429xx)
    #error "Audio Buddy PCB needs the STM32F429xx define (U1 = STM32F429VIT6)"
  #endif
  #define MCU_NAME          "STM32F429VIT6"
#endif

/* ---------------- Clocks (sys/clock.c) ---------------------------------- */
/* 时钟（sys/clock.c） */
#define HSE_HZ              8000000u
#define SYSCLK_HZ           168000000u
#define HCLK_HZ             SYSCLK_HZ
#define PCLK1_HZ            42000000u   /* APB1, timers x2 = 84 MHz / APB1，定时器时钟 x2 = 84 MHz */
#define PCLK2_HZ            84000000u   /* APB2, timers x2 = 168 MHz / APB2，定时器时钟 x2 = 168 MHz */
#define TIM_APB1_HZ         84000000u

/* ---------------- Pins: "GPIOx, n" -> HAL arguments ---------------------- */
/* Every PIN_xxx below is "port, pin number" (as in hardware/pinout.csv).
 * The HAL wants the port and a bit mask (GPIO_PIN_n), so:
 *   HAL_GPIO_WritePin(AB_GPIO_PORT(PIN_LED_R), AB_GPIO_MASK(PIN_LED_R), GPIO_PIN_SET);
 *   init.Pin = AB_GPIO_MASK(PIN_SD_CS); HAL_GPIO_Init(AB_GPIO_PORT(PIN_SD_CS), &init);
 * The extra macro level lets "PIN_xxx" expand to its two parts first.
 * 引脚："GPIOx, n" -> HAL 参数。下面每个 PIN_xxx 都是 "端口, 引脚号"（与
 * hardware/pinout.csv 相同）。HAL 需要端口和位掩码（GPIO_PIN_n），用法见上。
 * 多一层宏是为了先把 "PIN_xxx" 展开成两个部分。 */
#define AB_GPIO_PORT_(port, n)  (port)
#define AB_GPIO_MASK_(port, n)  ((uint16_t)(1u << (n)))
#define AB_GPIO_NUM_(port, n)   (n)
#define AB_GPIO_PORT(pin)       AB_GPIO_PORT_(pin)
#define AB_GPIO_MASK(pin)       AB_GPIO_MASK_(pin)
#define AB_GPIO_NUM(pin)        AB_GPIO_NUM_(pin)

/* ---------------- Audio codec WM8960 on I2S2 (full duplex) -------------- */
/* 音频编解码器 WM8960，接在 I2S2 上（全双工） */
#define PIN_I2S2_WS         GPIOB, 12   /* AF5 */
#define PIN_I2S2_CK         GPIOB, 13   /* AF5 */
#define PIN_I2S2_SD         GPIOB, 15   /* AF5  DAC data -> codec / DAC 数据 -> 编解码器 */
#define PIN_I2S2EXT_SD      GPIOB, 14   /* AF6  ADC data <- codec / ADC 数据 <- 编解码器 */
#define PIN_I2S2_MCK        GPIOC, 6    /* AF5  256 fs                  */

/* ---------------- Bluetooth module FSC-BT1036C audio on I2S3 ------------
 * STM32 = I2S master, module = slave (AT+I2SCFG=3), always 48 kHz.
 * 蓝牙模块 FSC-BT1036C 的音频接在 I2S3 上。
 * STM32 = I2S 主机，模块 = 从机（AT+I2SCFG=3），固定 48 kHz。 */
#define PIN_I2S3_WS         GPIOA, 15   /* AF6 */
#define PIN_I2S3_CK         GPIOC, 10   /* AF6 */
#define PIN_I2S3_SD         GPIOC, 12   /* AF6  audio -> module I2S_IN (pin 5) -> headset / 音频 -> 模块 I2S_IN（引脚 5）-> 耳机 */
#define PIN_I2S3EXT_SD      GPIOC, 11   /* AF5  module I2S_OUT (pin 6) -> STM32: headset mic / 模块 I2S_OUT（引脚 6）-> STM32：耳机麦克风 */

/* ---------------- I2C1: WM8960 (0x1A) + SSD1306 OLED (0x3C) ------------- */
#define PIN_I2C1_SCL        GPIOB, 8    /* AF4 */
#define PIN_I2C1_SDA        GPIOB, 9    /* AF4 */
#define I2C_ADDR_WM8960     0x1Au
#define I2C_ADDR_SSD1306    0x3Cu

/* ---------------- SPI1: microSD ----------------------------------------- */
#define PIN_SPI1_SCK        GPIOA, 5    /* AF5 */
#define PIN_SPI1_MISO       GPIOA, 6    /* AF5 */
#define PIN_SPI1_MOSI       GPIOA, 7    /* AF5 */
#define PIN_SD_DETECT       GPIOC, 4    /* low = card present / 低电平 = 卡已插入 */

/* ---------------- USB OTG_FS: USB drive (drv/usb_otg.c, device) and
 *                  USB keyboard / mouse (drv/usb_host.c, host) -----------
 * USB OTG_FS：U盘（drv/usb_otg.c，设备模式）和 USB 键盘/鼠标
 * （drv/usb_host.c，主机模式） */
#define PIN_USB_DM          GPIOA, 11   /* AF10 */
#define PIN_USB_DP          GPIOA, 12   /* AF10 (1.5k pull-up inside the STM32) / AF10（STM32 内部有 1.5k 上拉） */
/* Which side we are and the 5 V for a keyboard: drv/usb_port.c, pins per
 * board below (PIN_OTG_*, PIN_TC_*, PIN_VBUS_OUT_EN, PIN_BOOST_EN).
 * 我们处于哪一端以及给键盘供 5 V：见 drv/usb_port.c，各板的引脚定义在下面
 * （PIN_OTG_*、PIN_TC_*、PIN_VBUS_OUT_EN、PIN_BOOST_EN）。 */

/* ---------------- USART2: AT commands to the Bluetooth module ------------ */
/* USART2：发给蓝牙模块的 AT 命令 */
#define PIN_BT_TX           GPIOA, 2    /* AF7 -> module UART_RX (pin 14) / AF7 -> 模块 UART_RX（引脚 14） */
#define PIN_BT_RX           GPIOA, 3    /* AF7 <- module UART_TX (pin 13) / AF7 <- 模块 UART_TX（引脚 13） */
#define PIN_BT_CTS          GPIOA, 0    /* AF7 <- module UART_RTS (pin 16) / AF7 <- 模块 UART_RTS（引脚 16） */
#define PIN_BT_RTS          GPIOA, 1    /* AF7 -> module UART_CTS (pin 15) / AF7 -> 模块 UART_CTS（引脚 15） */

/* ---------------- Vibration motor: TIM3_CH4 PWM -------------------------- */
/* 振动马达：TIM3_CH4 PWM */
#define PIN_VIB_PWM         GPIOB, 1    /* AF2 */

/* ---------------- Analog --------------------------------------------------*/
/* 模拟量 */
#define PIN_VBAT_SENSE      GPIOC, 2    /* ADC123_IN12 */
#define ADC_CH_VBAT         12u
#define PIN_JACK_DETECT     GPIOC, 5    /* low = plug inserted / 低电平 = 插头已插入 */

#if BOARD_DISCOVERY
/* ===== STM32F407G-DISC1 prototype ======================================= */
/* STM32F407G-DISC1 原型 */
#define PIN_SD_CS           GPIOE, 7
#define PIN_HS_BTN_SENSE    GPIOB, 0    /* ADC12_IN8 (PC3 = on-board MEMS mic) / ADC12_IN8（PC3 = 板载 MEMS 麦克风） */
#define ADC_CH_HS_BTN       8u
#define PIN_BT_RESET        GPIOD, 8    /* -> module RESET (pin 8), low = reset / -> 模块 RESET（引脚 8），低电平 = 复位 */
#define BT_FLOW_CONTROL     0           /* PA0 is the blue user button on DISC1: no RTS/CTS / PA0 是 DISC1 上的蓝色用户按键：不用 RTS/CTS */
#define SD_HAS_DETECT       0           /* many microSD breakouts have no CD pin: card is assumed
                                         * present. Set 1 if CD is wired to PC4 (low = card in).
                                         * 很多 microSD 转接板没有 CD 引脚：假定卡总是在位。
                                         * 如果 CD 接到了 PC4（低电平 = 有卡），请设为 1。 */
#define PIN_DBG_TX          GPIOB, 6    /* USART1 AF7 (PA9 = USB VBUS on DISC1) / USART1 AF7（DISC1 上 PA9 = USB VBUS） */
#define PIN_USB_VBUS        GPIOA, 9    /* CN5 micro-USB VBUS, direct (5 V tolerant pin) / CN5 micro-USB VBUS，直连（耐 5 V 引脚） */
#define USB_VBUS_PULL       GPIO_PULLDOWN
#define PIN_OTG_VBUS_SW     GPIOC, 0    /* STMPS2141 VBUS power switch, active low: drive HIGH (off) / STMPS2141 VBUS 电源开关，低电平有效：驱动为高（关断） */
#define PIN_DBG_RX          GPIOB, 7
#define PIN_BTN_PLAY        GPIOD, 1
#define PIN_BTN_PREV        GPIOD, 2
#define PIN_BTN_NEXT        GPIOD, 3
#define PIN_BTN_PRACTICE    GPIOD, 6
#define PIN_BTN_MENU        GPIOD, 7
#define PIN_BTN_BT          GPIOE, 8
#define ENC_TIM             TIM1
#define PIN_ENC_A           GPIOE, 9    /* TIM1_CH1 AF1 */
#define PIN_ENC_B           GPIOE, 11   /* TIM1_CH2 AF1 */
#define ENC_AF              1u
#define PIN_ENC_SW          GPIOE, 10
#define PIN_LED_R           GPIOD, 14
#define PIN_LED_G           GPIOD, 12
#define PIN_LED_B           GPIOD, 15
#define PIN_CHG_STAT        0           /* not present / 不存在 */
/* USB host on CN5 (MB997 E01 schematic sheet 6): an OTG adapter grounds ID */
/* CN5 上的 USB 主机（MB997 E01 原理图第 6 页）：OTG 转接头会把 ID 接地 */
#define PIN_OTG_ID          GPIOA, 10   /* OTG_FS_ID: low = OTG adapter (keyboard side) / OTG_FS_ID：低电平 = 接了 OTG 转接头（键盘一侧） */
#define PIN_OTG_OC          GPIOD, 5    /* OTG_FS_OverCurrent = U6 STMPS2141 FAULT, R51 47k pull-up, LD8 red: low = over-current / OTG_FS_OverCurrent = U6 STMPS2141 FAULT，R51 47k 上拉，LD8 红灯：低电平 = 过流 */
/* (5 V out: PIN_OTG_VBUS_SW above, low = on) */
/* （5 V 输出：见上面的 PIN_OTG_VBUS_SW，低电平 = 开） */
/* on-board parts that must be parked */
/* 必须置于空闲状态的板载器件 */
#define PIN_CS43L22_RESET   GPIOD, 4    /* drive LOW: on-board DAC off I2S3 / 驱动为低：让板载 DAC 脱离 I2S3 */
#define PIN_LIS3DSH_CS      GPIOE, 3    /* drive HIGH: accelerometer off SPI1 / 驱动为高：让加速度计脱离 SPI1 */
/* Scope test points (sys/testpoint.h, docs/testpoints.md): both on header P1,
 * no on-board use (MB997 E01 schematic: only the MCU and P1 connect to them).
 * 示波器测试点（sys/testpoint.h，docs/testpoints.zh-CN.md）：都在插针 P1 上，
 * 板上没有其他用途（MB997 E01 原理图：只连到 MCU 和 P1）。 */
#define PIN_TP1             GPIOE, 13   /* MCU pin 44 */
#define PIN_TP2             GPIOE, 14   /* MCU pin 45 */
#define TP1_WHERE           "PE13 (P1)"
#define TP2_WHERE           "PE14 (P1)"
#else
/* ===== Custom Audio Buddy PCB ============================================ */
/* 自制 Audio Buddy PCB */
#define PIN_SD_CS           GPIOA, 4
#define PIN_HS_BTN_SENSE    GPIOC, 3    /* ADC123_IN13 */
#define ADC_CH_HS_BTN       13u
#define PIN_BT_RESET        GPIOC, 0    /* -> module RESET (pin 8), low = reset / -> 模块 RESET（引脚 8），低电平 = 复位 */
#define BT_FLOW_CONTROL     1           /* RTS/CTS wired (datasheet: recommended) / 已连接 RTS/CTS（数据手册推荐） */
#define SD_HAS_DETECT       1           /* microSD socket card-detect switch on PC4 / microSD 卡座的插卡检测开关接在 PC4 */
#define PIN_DBG_TX          GPIOA, 9    /* USART1 AF7 */
#define PIN_DBG_RX          GPIOA, 10
#define PIN_USB_VBUS        GPIOA, 8    /* VBUS via R35/R36 33k/82k (3.6 V): high = cable / VBUS 经 R35/R36 33k/82k 分压（3.6 V）：高电平 = 已接线 */
#define USB_VBUS_PULL       0           /* no internal pull: it would load the divider / 不用内部上下拉：它会给分压器加负载 */
#define PIN_BTN_PLAY        GPIOE, 0
#define PIN_BTN_PREV        GPIOE, 1
#define PIN_BTN_NEXT        GPIOE, 2
#define PIN_BTN_PRACTICE    GPIOE, 3
#define PIN_BTN_MENU        GPIOE, 4
#define PIN_BTN_BT          GPIOE, 5
#define ENC_TIM             TIM4
#define PIN_ENC_A           GPIOD, 12   /* TIM4_CH1 AF2 */
#define PIN_ENC_B           GPIOD, 13   /* TIM4_CH2 AF2 */
#define ENC_AF              2u
#define PIN_ENC_SW          GPIOD, 14
#define PIN_LED_R           GPIOD, 8
#define PIN_LED_G           GPIOD, 9
#define PIN_LED_B           GPIOD, 10
#define PIN_CHG_STAT        GPIOD, 0    /* low = charging / 低电平 = 正在充电 */
#define HAS_CHG_STAT        1
/* USB-C role + 5 V for a keyboard / mouse (hardware/netlist.csv "USB host",
 * docs/usb_keyboard.md section 3). Every default (pin floating at reset) is
 * the safe old behaviour: sink only, charger on, no 5 V out.
 * USB-C 角色 + 给键盘/鼠标供 5 V（hardware/netlist.csv "USB host"，
 * docs/usb_keyboard.md 第 3 节）。每个默认状态（复位时引脚浮空）都是安全的
 * 旧行为：只作为受电端（sink），充电器开启，不输出 5 V。 */
#define PIN_TC_INT          GPIOD, 1    /* U10 TUSB320 INT_N, 200k pull-up: low = CC state changed / U10 TUSB320 INT_N，200k 上拉：低电平 = CC 状态改变 */
#define PIN_VBUS_OUT_EN     GPIOD, 2    /* U12 STMPS2141 EN (active low), R43 100k pull-up: low = 5 V to the port / U12 STMPS2141 EN（低电平有效），R43 100k 上拉：低电平 = 向端口输出 5 V */
#define PIN_BOOST_EN        GPIOD, 3    /* U11 TPS61023 EN, R44 100k pull-down: high = 5 V boost on / U11 TPS61023 EN，R44 100k 下拉：高电平 = 开启 5 V 升压 */
#define PIN_CHG_DIS         GPIOD, 4    /* Q3 2N7002 gate, R46 100k pull-down: high = charger off / Q3 2N7002 栅极，R46 100k 下拉：高电平 = 关闭充电器 */
#define PIN_OTG_OC          GPIOD, 5    /* U12 STMPS2141 FAULT (open drain), R45 10k pull-up: low = over-current / U12 STMPS2141 FAULT（开漏），R45 10k 上拉：低电平 = 过流 */
#define PIN_TC_EN           GPIOD, 6    /* U10 TUSB320 EN_N, internal pull-up: low = chip on (DRP), high = Rd only / U10 TUSB320 EN_N，内部上拉：低电平 = 芯片工作（DRP），高电平 = 仅 Rd */
#define PIN_TC_ID           GPIOD, 7    /* U10 TUSB320 ID (open drain), 200k pull-up: low = we are the host (DFP) / U10 TUSB320 ID（开漏），200k 上拉：低电平 = 我们是主机（DFP） */
#define TUSB320_ADDR        0x60u       /* ADDR pin to GND (TUSB320 datasheet pin table, p. 4) / ADDR 引脚接 GND（TUSB320 数据手册引脚表，p. 4） */
/* Scope test points (sys/testpoint.h, docs/testpoints.md). TP1 = PB3, the SWO
 * line, reachable on J1 pin 6 (netlist: SWO = U1.89(PB3), J1.6); while the test
 * points are on, SWO trace cannot be used (SWD debugging still works: it uses
 * PA13/PA14). TP2 = PE13: unused, no pad; probe IC pin 44 or solder a wire.
 * 示波器测试点（sys/testpoint.h，docs/testpoints.zh-CN.md）。TP1 = PB3，即 SWO
 * 线，可在 J1 第 6 脚测量（网表：SWO = U1.89(PB3)，J1.6）；测试点打开时不能使用
 * SWO 跟踪（SWD 调试仍可用：它用的是 PA13/PA14）。TP2 = PE13：未使用，没有焊盘；
 * 直接测芯片第 44 脚，或焊一根细导线。 */
#define PIN_TP1             GPIOB, 3    /* MCU pin 89, J1.6 */
#define PIN_TP2             GPIOE, 13   /* MCU pin 44 */
#define TP1_WHERE           "PB3 (J1 pin 6)"
#define TP2_WHERE           "PE13 (IC pin 44)"
#endif

/* ---------------- Scope test points -------------------------------------- */
/* 1 = TP1/TP2 driven (sys/testpoint.h). Default 0: no code, pins untouched.
 * Set it in Keil (Options for Target -> C/C++ -> Define: AB_TESTPOINTS=1) or here.
 * 示波器测试点。1 = 驱动 TP1/TP2（sys/testpoint.h）。默认 0：不产生代码，不动引脚。
 * 可在 Keil 中设置（Options for Target -> C/C++ -> Define：AB_TESTPOINTS=1）或在此处修改。 */
#ifndef AB_TESTPOINTS
#define AB_TESTPOINTS       0
#endif

/* ---------------- Battery ------------------------------------------------ */
/* 电池 */
#define VBAT_DIVIDER        2.0f        /* 100k / 100k */
#define VBAT_FULL_MV        4150
#define VBAT_EMPTY_MV       3350
#define VBAT_CUTOFF_MV      3300        /* save state and power down / 保存状态并关机 */

/* ---------------- Firmware identity --------------------------------------*/
/* 固件标识 */
#define FW_VERSION_MAJOR    2
#define FW_VERSION_MINOR    0           /* 2.0: Bluetooth-only module FSC-BT1036C (no Wi-Fi) replaces the ESP32; 1.1: subtitles, gap mode, melody check, review list, result over BLE / 2.0：纯蓝牙模块 FSC-BT1036C（无 Wi-Fi）取代 ESP32；1.1：字幕、间隙模式、旋律检查、复习列表、通过 BLE 发送结果 */
#define FW_NAME             "AudioBuddy"

void board_init(void);          /* clocks, GPIO parking, SysTick / 时钟、GPIO 置于空闲状态、SysTick */

#endif /* BOARD_H */
