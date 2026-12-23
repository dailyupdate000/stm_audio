/* console.c -- see console.h
 * console.c —— 参见 console.h */
/*
 * Text command console on the debug UART (USART1, 115200 8N1).
 * 调试 UART（USART1，115200 8N1）上的文本命令控制台。
 *
 * Flow: USART1 RX interrupt (sys/debug.c) collects one line -> app_loop()
 * calls console_poll() every pass -> debug_poll_line() returns the line ->
 * console_exec() splits it into "cmd a1 a2" and dispatches.
 * Everything runs in the main loop, so commands may call any app function,
 * but they must be quick: a slow command stalls audio like any other step.
 * 流程：USART1 RX 中断（sys/debug.c）收集一行 -> app_loop() 每一轮调用 console_poll()
 * -> debug_poll_line() 返回该行 -> console_exec() 把它拆分成 "cmd a1 a2" 并分派。
 * 一切都在主循环中运行，因此命令可以调用任何应用函数，但必须很快：慢命令会像其他
 * 任何步骤一样让音频卡顿。
 *
 * Most commands just call app_remote(RC_xxx), the same path the buttons and
 * the smartwatch use, so the console is also a test tool for those actions
 * (see docs/testing.md).
 * 大多数命令只是调用 app_remote(RC_xxx)，与按键和智能手表走的是同一路径，所以控制台
 * 也是测试这些操作的工具（见 docs/testing.md）。
 *
 * Output goes through debug_printf() (max 159 chars per call) into the 2 KB
 * non-blocking TX ring of debug.c: very long output (ls of a big folder,
 * 'config') can be cut if the ring fills faster than 115200 baud drains it.
 * 输出经由 debug_printf()（每次调用最多 159 个字符）进入 debug.c 的 2 KB 非阻塞
 * TX 环形缓冲区：很长的输出（大文件夹的 ls、'config'）在环形缓冲区填充速度快于
 * 115200 波特率的发送速度时可能会被截断。
 *
 * HINT: to add a command:
 *         1. add an else-if line in console_exec() (keep it short, or write
 *            a static cmd_xxx() helper like cmd_status()),
 *         2. add a line to k_help so 'help' shows it.
 *       Prefer app_remote() for user actions so buttons/watch get it too.
 * 提示：添加一条命令：
 *         1. 在 console_exec() 中加一行 else-if（保持简短，或者像 cmd_status() 那样
 *            写一个 static cmd_xxx() 辅助函数），
 *         2. 在 k_help 中加一行，使 'help' 能显示它。
 *       用户操作优先使用 app_remote()，这样按键/手表也能用上。
 */
#include "console.h"
#include "app.h"
#include "settings.h"
#include "files.h"
#include "practice.h"
#include "vibtimer.h"
#include "audio_engine.h"
#include "debug.h"
#include "bt_module.h"
#include "i2s_audio.h"
#include "i2c.h"
#include "rtc.h"
#include "vibra.h"
#include "board.h"
#include "remote_protocol.h"
#include "subtitle.h"
#include "usb_otg.h"
#include "usb_msc.h"
#include "usb_port.h"
#include "usb_host.h"
#include "usb_hid.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Help text, sent with one debug_write() (it is ~1.5 KB, close to the
 * 2 KB TX ring size: keep it compact when adding lines). Two columns.
 * 帮助文本，用一次 debug_write() 发出（约 1.5 KB，接近 2 KB 的 TX 环形缓冲区大小：
 * 添加行时保持紧凑）。两栏排版。 */
static const char k_help[] =
    "\r\nAudio Buddy console\r\n"
    "  ls [dir]            list audio files          play <path>   open + play\r\n"
    "  p                   play/pause                stop          stop\r\n"
    "  next | prev         next/prev phrase          seek <s>      jump to second\r\n"
    "  speed <50..200>     speed x100                vol <0..100>  volume\r\n"
    "  ab                  A-B repeat                bm            bookmark\r\n"
    "  practice            start/stop practice       err           replay next wrong part\r\n"
    "  rec                 voice memo start/stop     status        state dump\r\n"
    "  timer <mode> <min>  mode: off|interval|countdown|pomodoro; timer alarm [hh:mm]\r\n"
    "  vib <0..8>          test a vibration pattern  time [YYYY-MM-DD hh:mm]\r\n"
    "  bt pair|last|off|forget|a2dp|hfp              set <key> <value> / config\r\n"
    "  bt at <command>     send an AT command to the Bluetooth module (answer in the log)\r\n"
    "  bt log on|off       print every line the module sends\r\n"
    "  bt bridge           PC <-> module UART (Feasycom tools; reset to leave)\r\n"
    "  gap [on|off]        pause after each phrase   review        practise the most urgent phrase\r\n"
    "  range <a_s> <b_s>   practise a..b seconds     sub           subtitle status / current line\r\n"
    "  melody              result: words <-> melody view\r\n"
    "  i2c                 scan the I2C bus\r\n"
    "  reboot\r\n";

/* Banner at the end of app_init(): firmware name, version, board and MCU
 * (MCU_NAME from board.h), e.g. "Audio Buddy v2.0 (Audio Buddy PCB, STM32F429VIT6)".
 * app_init() 末尾打印的横幅：固件名称、版本、板子和 MCU（MCU_NAME 来自 board.h），
 * 例如 "Audio Buddy v2.0 (Audio Buddy PCB, STM32F429VIT6)"。 */
void console_init(void)
{
    debug_printf("\r\n%s v%u.%u (%s, %s) - type 'help'\r\n", FW_NAME, FW_VERSION_MAJOR, FW_VERSION_MINOR,
                 BOARD_DISCOVERY ? "STM32F407G-DISC1" : "Audio Buddy PCB", MCU_NAME);
}

/*
 * "status": one-screen state dump, the first thing to ask for in a bug report.
 *   state     : eng_state_t number (audio_engine.h)
 *   underruns : output FIFO ran empty (audio glitch) - something in the main
 *               loop blocked too long; mic overruns = mic FIFO overflowed
 *   bt        : conn = bt state enum, mode = LINK_MODE_xxx, app = BLE
 *               phone/watch connected, errors = AT errors / bad BLE messages
 * HINT: if underruns grow while doing X, X blocks the loop too long.
 * "status"：一屏状态转储，是 bug 报告中首先要索取的信息。
 *   state     ：eng_state_t 数值（audio_engine.h）
 *   underruns ：输出 FIFO 被取空（音频毛刺）——主循环中有东西阻塞太久；
 *               mic overruns = 麦克风 FIFO 溢出
 *   bt        ：conn = 蓝牙状态枚举，mode = LINK_MODE_xxx，app = BLE 手机/手表已连接，
 *               errors = AT 错误 / 错误的 BLE 消息
 * 提示：如果在做 X 时 underruns 增长，说明 X 阻塞主循环太久。
 */
static void cmd_status(void)
{
    rtc_time_t t;
    char vt[32];
    rtc_get(&t);
    vt_status(vt, sizeof vt);
    debug_printf("file   : %s\r\n", engine_path()[0] ? engine_path() : "-");
    debug_printf("state  : %d  pos %lu / %lu ms  speed %u  vol %u\r\n", engine_state(),
                 (unsigned long)engine_pos_ms(), (unsigned long)engine_duration_ms(), g_set.speed_x100, g_set.volume);
    debug_printf("audio  : engine %lu Hz, I2S %lu Hz, route %s  underruns %lu  mic overruns %lu\r\n",
                 (unsigned long)engine_out_rate(), (unsigned long)i2s_audio_rate(),
                 engine_route() == ROUTE_BT ? "BT" : "wired", (unsigned long)engine_underruns(), (unsigned long)engine_mic_overruns());
    debug_printf("bt     : conn %u mode %u peer '%s' app %u module %s '%s' errors %lu/%lu\r\n", g_app.bt_conn, g_app.bt_mode,
                 g_app.bt_peer, g_app.ble_connected, g_app.bt_ok ? "ok" : "NO ANSWER", bt_version(),
                 (unsigned long)bt_errors(), (unsigned long)bt_remote_errors());
    debug_printf("power  : %u mV %u%% charging %u jack %u\r\n", g_app.battery_mv, g_app.battery_pct, g_app.charging, g_app.jack);
    debug_printf("timer  : %s   practice state %d   last score %u\r\n", vt, practice_state(), g_app.last_score);
    debug_printf("clock  : %04u-%02u-%02u %02u:%02u:%02u%s\r\n", t.year, t.month, t.day, t.hour, t.min, t.sec, rtc_using_lsi() ? " (LSI)" : "");
    /* usb: vbus = cable with 5 V, link = pull-up on, conf = a computer set us
     * up, drive = it owns the card now; KiB moved since it got the card
     * usb：vbus = 有 5 V 线缆，link = 上拉已开，conf = 电脑已完成配置，drive = 卡现在归电脑；
     * KiB 为电脑拿到卡以来传输的数据量 */
    debug_printf("usb    : vbus %d link %d conf %d suspended %d drive %d  read %lu KiB  wrote %lu KiB  cmds %lu\r\n",
                 usb_vbus(), usb_connected(), usb_configured(), usb_suspended(), app_usb_mode(),
                 (unsigned long)msc_kib_read(), (unsigned long)msc_kib_written(), (unsigned long)msc_commands());
    /* usb host (keyboard / mouse): role, TUSB320 (PCB), port, device, reports
     * (grows while you type), transfer errors, why a device was refused
     * usb 主机（键盘 / 鼠标）：角色、TUSB320（PCB）、端口、设备、报告数（打字时会增长）、
     * 传输错误、设备被拒绝的原因 */
    static const char *const k_role[] = { "device", "HOST", "FAULT (over-current)" };
    static const char *const k_hid[] = { "none", "enumerating", "ready", "failed" };
    debug_printf("usbhost: role %s%s  tc %s  port %s %s  dev %04X:%04X %s kbd %d mouse %d  reports %lu  errors %lu  %s\r\n",
                 k_role[usb_port_role()], usb_port_ext_vbus() ? " (ext 5V)" : "", usb_port_tc_state(),
                 usbh_device_ready() ? "ready" : usbh_running() ? "waiting" : "off", usbh_low_speed() ? "LS" : "FS",
                 hid_vid(), hid_pid(), k_hid[hid_state()], hid_has_keyboard(), hid_has_mouse(),
                 (unsigned long)hid_reports(), (unsigned long)usbh_errors(), hid_error());
}

/* "ls [dir]": change the browser folder (same state as the Files screen)
 * and list it: display name, then the full path or <dir>.
 * "ls [dir]"：切换浏览器文件夹（与 Files 界面共用状态）并列出内容：
 * 显示名，然后是完整路径或 <dir>。 */
static void cmd_ls(const char *dir)
{
    if (dir && *dir) files_open_dir(dir);
    debug_printf("%s\r\n", files_dir());
    for (uint32_t i = 0; i < files_count(); i++) {
        char p[128];
        const file_entry_t *e = files_get(i);
        files_path(i, p, sizeof p);
        debug_printf("  %-28s %s\r\n", e->show, e->is_dir ? "<dir>" : p);
    }
}

/* "time [YYYY-MM-DD hh:mm]": set the RTC (seconds = 0) if a valid date is
 * given, then print the current time. Values are not range-checked here.
 * weekday is set to 1 (Monday) as a placeholder; nothing here computes it.
 * "time [YYYY-MM-DD hh:mm]"：若给出有效日期则设置 RTC（秒 = 0），然后打印当前时间。
 * 这里不检查数值范围。weekday 设为 1（星期一）作为占位；这里没有计算它。 */
static void cmd_time(char *arg)
{
    rtc_time_t t;
    unsigned y, mo, d, h, mi;
    if (arg && sscanf(arg, "%u-%u-%u %u:%u", &y, &mo, &d, &h, &mi) == 5) {
        t.year = (uint16_t)y; t.month = (uint8_t)mo; t.day = (uint8_t)d; t.hour = (uint8_t)h; t.min = (uint8_t)mi; t.sec = 0; t.weekday = 1;
        rtc_set(&t);
    }
    rtc_get(&t);
    debug_printf("%04u-%02u-%02u %02u:%02u:%02u\r\n", t.year, t.month, t.day, t.hour, t.min, t.sec);
}

/* a = first word, rest = everything after it (for "bt at AT+VER")
 * a = 第一个词，rest = 其后的全部内容（用于 "bt at AT+VER"） */
/* Bluetooth module commands (drv/bt_module.c). Commands are queued; results
 * arrive later as BT events / log lines, not as a return value here.
 * "bt at" also turns on the line log so the module's answer is visible.
 * "bt bridge" never returns (raw UART pass-through until reset).
 * HINT: "bt at AT+VER" is the quickest check that the module answers.
 * 蓝牙模块命令（drv/bt_module.c）。命令会排队；结果稍后以蓝牙事件 / 日志行的形式到达，
 * 而不是这里的返回值。"bt at" 还会打开行日志，使模块的应答可见。
 * "bt bridge" 永不返回（原始 UART 透传，直到复位）。
 * 提示："bt at AT+VER" 是检查模块是否应答的最快方法。 */
static void cmd_bt(const char *a, const char *rest)
{
    if (!a) a = "";
    if (!strcmp(a, "pair"))        bt_pair();
    else if (!strcmp(a, "last"))   bt_connect_last();
    else if (!strcmp(a, "off"))    bt_disconnect();
    else if (!strcmp(a, "forget")) bt_forget_all();
    else if (!strcmp(a, "a2dp"))   app_bt_set_mode(LINK_MODE_A2DP);
    else if (!strcmp(a, "hfp"))    app_bt_set_mode(LINK_MODE_HFP);
    else if (!strcmp(a, "at") && rest && rest[0]) { bt_log_lines(1); bt_raw(rest); debug_printf("sent; 'bt log off' to stop the log\r\n"); }
    /* "bt log" alone or "bt log on" -> on; only "bt log off" -> off
     * 单独 "bt log" 或 "bt log on" -> 打开；只有 "bt log off" -> 关闭 */
    else if (!strcmp(a, "log"))    { int on = !rest || strcmp(rest, "off"); bt_log_lines(on); debug_printf("module log %s\r\n", on ? "on" : "off"); }
    else if (!strcmp(a, "bridge")) bt_bridge();
    else debug_printf("bt pair|last|off|forget|a2dp|hfp|at <cmd>|log on|off|bridge\r\n");
}

/* "sub": is a subtitle file loaded, how far is the index, what is shown now
 * "sub"：是否加载了字幕文件，索引建到了哪里，当前显示的是什么 */
static void cmd_sub(void)
{
    struct sub_s *s = app_subtitles();
    if (!s) { debug_printf("no subtitles (setting %s)\r\n", g_set.subtitles ? "on" : "off"); return; }
    uint32_t a, b, pos = engine_pos_ms();
    const char *txt = sub_text_at(s, pos);
    debug_printf("%lu cues indexed%s\r\n", (unsigned long)sub_count(s), s->overflow ? " (index full, later lines ignored)" : "");
    if (sub_cue_at(s, pos, &a, &b)) debug_printf("now %lu..%lu ms: %s\r\n", (unsigned long)a, (unsigned long)b, txt ? txt : "");
    else debug_printf("between lines\r\n");
}

/* "timer <mode> [min]": the index in names[] is the vt_mode_t value, so the
 * order must match vibtimer.h. Minutes default to 25 (a pomodoro) and are
 * limited to 1..600 like on the Timer screen. "timer alarm hh:mm" sets the
 * alarm time (alarm_hour / alarm_min) and starts the daily alarm; without
 * hh:mm the stored time is used.
 * "timer <mode> [min]"：names[] 中的下标就是 vt_mode_t 的值，因此顺序必须与 vibtimer.h
 * 一致。分钟数默认为 25（一个番茄钟），与 Timer 界面一样限制在 1..600。
 * "timer alarm hh:mm" 设置闹钟时间（alarm_hour / alarm_min）并启动每日闹钟；
 * 不带 hh:mm 时使用已保存的时间。 */
static void cmd_timer(const char *mode, const char *min)
{
    static const char *const names[] = { "off", "interval", "countdown", "pomodoro", "alarm" };
    for (int i = 0; i < 5; i++)
        if (mode && !strcmp(mode, names[i])) {
            if (i == VT_ALARM) {
                /* "timer alarm hh:mm": the alarm has a time, not minutes
                 * "timer alarm hh:mm"：闹钟用的是时刻，而不是分钟数 */
                unsigned h = 0, m = 0;
                if (min && (sscanf(min, "%u:%u", &h, &m) != 2 || h > 23u || m > 59u)) {
                    debug_printf("timer alarm [hh:mm]\r\n");
                    return;
                }
                if (min) { g_set.alarm_hour = (uint8_t)h; g_set.alarm_min = (uint8_t)m; settings_changed(); }
                vt_start(VT_ALARM, 0);
            } else if (i == 0) {
                vt_stop();
            } else {
                /* same range as the Timer screen; also stops "-5" from
                 * wrapping to 65531 minutes in the uint16_t cast
                 * 与 Timer 界面范围相同；同时防止 "-5" 在 uint16_t 强制转换中回绕成 65531 分钟 */
                int n = min ? atoi(min) : 25;
                vt_start((vt_mode_t)i, (uint16_t)(n < 1 ? 1 : n > 600 ? 600 : n));
            }
            char b[32]; vt_status(b, sizeof b); debug_printf("%s\r\n", b);
            return;
        }
    debug_printf("timer off | interval|countdown|pomodoro <minutes> | alarm [hh:mm]\r\n");
}

/*
 * Parse and run one command line. 'line' is modified (strtok writes 0s).
 * Split: cmd = first word, a1 = second word, a2 = the REST of the line
 * (strtok with an empty delimiter set returns everything left), so
 * "bt at AT+NAME=x y" gives a1 = "at", a2 = "AT+NAME=x y".
 * Not reentrant (strtok keeps static state); fine in the single main loop.
 * Commands with a missing required argument fall through to "unknown".
 * 解析并执行一行命令。'line' 会被修改（strtok 会写入 0）。
 * 拆分：cmd = 第一个词，a1 = 第二个词，a2 = 该行的剩余部分（使用空分隔符集合的 strtok
 * 会返回剩下的全部内容），因此 "bt at AT+NAME=x y" 得到 a1 = "at"，a2 = "AT+NAME=x y"。
 * 不可重入（strtok 保存静态状态）；在单一主循环中没问题。
 * 缺少必需参数的命令会落到 "unknown"。
 */
void console_exec(char *line)
{
    char *cmd = strtok(line, " ");
    char *a1 = strtok(0, " ");
    char *a2 = strtok(0, "");
    if (!cmd) return;                       /* empty or spaces only / 空行或只有空格 */

    if (!strcmp(cmd, "help") || !strcmp(cmd, "?")) debug_write(k_help, sizeof k_help - 1u);
    else if (!strcmp(cmd, "status"))   cmd_status();
    else if (!strcmp(cmd, "ls"))       cmd_ls(a1);
    else if (!strcmp(cmd, "play"))     { if (a1) app_open_file(a1, 0, 1); else app_remote(RC_PLAY_PAUSE, 0); }
    else if (!strcmp(cmd, "p"))        app_remote(RC_PLAY_PAUSE, 0);
    else if (!strcmp(cmd, "stop"))     app_remote(RC_STOP, 0);
    else if (!strcmp(cmd, "next"))     app_remote(RC_NEXT, 0);
    else if (!strcmp(cmd, "prev"))     app_remote(RC_PREV, 0);
    /* seconds may have decimals ("seek 12.5"). Negative values go to 0:
     * casting a negative double to uint32_t is undefined behaviour.
     * 秒数可以带小数（"seek 12.5"）。负值按 0 处理：把负的 double 转为 uint32_t 是未定义行为。 */
    else if (!strcmp(cmd, "seek") && a1) { double s = atof(a1); engine_seek_ms(s > 0.0 ? (uint32_t)(s * 1000.0) : 0u); }
    else if (!strcmp(cmd, "speed") && a1) app_remote(RC_SPEED_SET, (int16_t)atoi(a1));
    else if (!strcmp(cmd, "vol") && a1)   app_remote(RC_VOLUME_SET, (int16_t)atoi(a1));
    else if (!strcmp(cmd, "ab"))       app_remote(RC_AB_REPEAT, 0);
    else if (!strcmp(cmd, "bm"))       app_remote(RC_BOOKMARK, 0);
    else if (!strcmp(cmd, "practice")) app_remote(RC_PRACTICE, 0);
    else if (!strcmp(cmd, "err"))      app_remote(RC_REPLAY_ERROR, 0);
    else if (!strcmp(cmd, "rec"))      app_remote(RC_RECORD, 0);
    else if (!strcmp(cmd, "timer"))    cmd_timer(a1, a2);
    /* gap: no arg = toggle (2), "on" = 1, anything else = off (0)
     * gap：无参数 = 切换（2），"on" = 1，其他 = 关闭（0） */
    else if (!strcmp(cmd, "gap"))      app_remote(RC_GAP_MODE, (int16_t)(!a1 ? 2 : !strcmp(a1, "on") ? 1 : 0));
    else if (!strcmp(cmd, "review"))   app_remote(RC_REVIEW, 0);
    else if (!strcmp(cmd, "melody"))   app_remote(RC_PITCH_VIEW, 0);
    else if (!strcmp(cmd, "sub"))      cmd_sub();
    /* range a b: practise seconds a..b as if it were an A-B selection;
     * note a2 is the rest of the line, atof stops at the first non-number
     * range a b：把 a..b 秒当作 A-B 选区来练习；注意 a2 是该行的剩余部分，
     * atof 在遇到第一个非数字处停止 */
    else if (!strcmp(cmd, "range") && a1 && a2)
    {   /* negative seconds clamp to 0 (a negative double -> uint32_t cast is undefined) / 负秒数钳为 0（负 double -> uint32_t 的强制转换是未定义的） */
        double sa = atof(a1), sb = atof(a2);
        practice_start_range(sa > 0.0 ? (uint32_t)(sa * 1000.0) : 0u,
                             sb > 0.0 ? (uint32_t)(sb * 1000.0) : 0u, PHRASE_AB);
    }
    else if (!strcmp(cmd, "vib") && a1) { vibra_play((vib_pattern_t)atoi(a1)); debug_printf("%s\r\n", vibra_name((vib_pattern_t)atoi(a1))); }
    /* time: date (a1) and clock (a2) are re-joined for cmd_time's sscanf
     * time：日期（a1）和时刻（a2）重新拼接，供 cmd_time 的 sscanf 使用 */
    else if (!strcmp(cmd, "time"))     { if (a1 && a2) { char b[40]; snprintf(b, sizeof b, "%s %s", a1, a2); cmd_time(b); } else cmd_time(0); }
    else if (!strcmp(cmd, "bt"))       cmd_bt(a1, a2);
    /* set key value: same keys as config.ini (k_keys[] in settings.c);
     * returns nonzero for an unknown key
     * set key value：键与 config.ini 相同（settings.c 中的 k_keys[]）；未知键返回非零 */
    else if (!strcmp(cmd, "set") && a1 && a2) debug_printf(settings_set_by_name(a1, a2) ? "unknown key\r\n" : "ok\r\n");
    /* config: static 1.8 KB buffer (not on the stack); docs/architecture.md
     * lists it as a RAM saving candidate (print line by line instead)
     * config：静态 1.8 KB 缓冲区（不在栈上）；docs/architecture.md 把它列为可节省 RAM 的
     * 候选项（改为逐行打印） */
    else if (!strcmp(cmd, "config")) {
        /* One line at a time from a stack buffer: a static 1800-byte buffer
         * here cost SRAM the HAL handles need on the STM32F407 board.
         * 每次从栈上缓冲区输出一行：此处原来 1800 字节的静态缓冲区占用了
         * STM32F407 板上 HAL 句柄所需的 SRAM。 */
        char line[160];
        int n;
        for (unsigned i = 0; (n = settings_print_line(i, line, sizeof line)) >= 0; i++) debug_write(line, (uint32_t)n);
    }
    /* i2c: probe every valid 7-bit address (0x08..0x77; the rest are
     * reserved). Expect the WM8960 codec (0x1A) and the OLED (0x3C/0x3D).
     * i2c：探测每个有效的 7 位地址（0x08..0x77；其余为保留地址）。
     * 应能看到 WM8960 编解码器（0x1A）和 OLED（0x3C/0x3D）。 */
    else if (!strcmp(cmd, "i2c"))      { for (uint8_t a = 0x08; a < 0x78; a++) if (i2c_probe(a) == 0) debug_printf("  device at 0x%02X\r\n", a); }
    else if (!strcmp(cmd, "reboot"))   HAL_NVIC_SystemReset();    /* HAL reset, stm32f4xx_hal_cortex.c / HAL 复位，stm32f4xx_hal_cortex.c */
    else debug_printf("unknown command '%s' - type help\r\n", cmd);
}

/* Called every app_loop() pass. Copies the line to a local buffer (the debug
 * module's copy is reused on the next poll), echoes it with "> " because
 * the UART driver does not echo typed characters, then runs it.
 * 每一轮 app_loop() 调用。把该行复制到本地缓冲区（debug 模块的副本在下次轮询时会被复用），
 * 由于 UART 驱动不回显键入的字符，这里用 "> " 回显该行，然后执行它。 */
void console_poll(void)
{
    const char *l = debug_poll_line();
    if (!l) return;
    char buf[96];
    strncpy(buf, l, sizeof buf - 1u);
    buf[sizeof buf - 1u] = 0;
    debug_printf("> %s\r\n", buf);
    console_exec(buf);
}
