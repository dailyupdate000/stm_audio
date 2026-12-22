[English](user_manual.md) | 简体中文

# <a id="audio-buddy-user-manual"></a>Audio Buddy：用户手册

Audio Buddy 是一款用于语言和口语练习的口袋播放器。它可以将 MP3
和 WAV 文件播放到蓝牙耳机、有线耳机或其内置扬声器。你可以
在播放时改变速度而不改变音高。它还能
听你复述一个短句，并显示哪些部分与
原音不同。

## <a id="1-quick-start"></a>1. 快速入门

1. 将 `.mp3` 或 `.wav` 文件复制到格式化为 **FAT32**（或
   FAT16）的 microSD 卡上。不支持 exFAT，因此 64 GB 及以上的卡请重新格式化为 FAT32。可以使用文件夹。
   以后你可以不取出存储卡直接复制文件：用 USB 线将设备
   连接到电脑即可（[U盘](#usb-drive)）。
2. 插入存储卡，按住 **PLAY** 1 s 开机。
3. 按 **PLAY**：开始播放第一个文件。
4. 转动**旋钮**改变速度（0.50×–2.00×）。按一下旋钮
   可在*速度*和*音量*之间切换旋钮功能。
5. **双击 PLAY**（或耳机按键）停止。

蓝牙耳机：按住 **BT** 1 s（配对），让耳机进入配对
模式，然后等待出现 "Headset connected"（耳机已连接）并伴随一次短振动。之后，
它会在开机时自动重连，或者单按一次 **BT** 即可重连。

## <a id="2-buttons"></a>2. 按键

六个按键和一个可按压旋钮。*单击* = 短按。*双击* = 在
350 ms 内按两下（设置项 `double_click_ms`）。*长按* = 按住 700 ms
（`long_press_ms`）。每次按键都会有一次轻微振动确认。

### <a id="player-screen"></a>播放器界面

| 按键 | 单击 | 双击 | 长按 |
|---|---|---|---|
| **PLAY** | 播放 / 暂停 | **停止** | 持续按住（总共约 2 s）→ 关机 |
| (PLAY) | 三击：开始练习 | | |
| **PREV** | 上一个短句（或后退 `skip_s`） | 上一个文件 | 按住时快退 |
| **NEXT** | 下一个短句（或前进 `skip_s`） | 下一个文件 | 按住时快进 |
| **PRACTICE** | 开始 / 停止练习 | A-B 复读（A、B、关闭） | 开始 / 停止语音备忘 |
| **MENU** | 打开菜单 | 添加书签 | （在列表中：返回播放器） |
| **BT** | 重连上次的耳机 | 切换*音乐音质* / *语音 + 麦克风* | 配对 |
| **旋钮**转动 | 速度或音量 | | |
| **旋钮**按下 | 切换旋钮功能 速度 ↔ 音量 | 速度复位到 1.00× | **锁定 / 解锁所有按键** |
| （旋钮） | 三击：**间隙模式**开 / 关 | | |

"短句"（phrase）指两次停顿之间的一段语音。播放器在播放时识别
短句，因此在语音录音中 PREV/NEXT 会逐句跳转。如果文件带有字幕，
它们则改为**逐行字幕**跳转。在尚未识别出短句的地方（或在音乐中），它们跳过 `skip_s`
秒。

### <a id="headset-button-bluetooth-or-wired-4-pole-headset"></a>耳机按键（蓝牙或有线 4 极耳机）

与大多数手机相同的简单映射：

| 耳机按键 | 有线 4 极耳机 | 蓝牙耳机 |
|---|---|---|
| 单击 | 播放 / 暂停 | 播放 / 暂停 |
| **双击** | **停止** | **停止** |
| 三击 | 开始 / 停止练习 | 开始 / 停止练习 |
| 长按 | 下一个短句（练习中：重放下一个错误部分） | – |
| 音量键 | – | 耳机自身的音量 |

蓝牙模块如何报告按键：它告诉 Audio Buddy 耳机
暂停或恢复了音乐，或者断开了语音链路，Audio Buddy 将
这些事件计为按键。双击时两次按下之间的间隔要比
设备按键稍长一些（双击设置值 + 0.25 s）。
有些耳机会自行把双击变成"下一曲"或语音助手。
这种情况下设备无法识别双击；请改用设备上的 PLAY
按键。见 [bt_module.md](bt_module.zh-CN.md#6-headset-buttons)。

### <a id="practice-screen"></a>练习界面

| 按键 | 单击 | 双击 | 长按 |
|---|---|---|---|
| **PLAY** | 收听时：跳到*轮到你*；在结果界面：**重试** | 停止练习 | |
| **NEXT** | 下一个短句 | | |
| **PREV** | 再听一遍原句 | 上一个短句 | |
| **PRACTICE** | 重放下一个错误部分（原音） | 听你自己的复述 | 停止练习 |
| **旋钮**转动 | 在结果界面：选择一个错误部分；其他情况：原音的速度 | | |
| **旋钮**按下 | 重放所选的错误部分 | | |
| **MENU** | 在结果界面：切换**单词 ↔ 旋律**视图；其他情况：停止练习 | | 停止练习 |

### <a id="menus-and-lists"></a>菜单和列表

PREV / NEXT 或旋钮移动光标。PLAY 或按下旋钮进行选择。MENU
返回上一级。长按 MENU 返回播放器。

## <a id="3-shadowing-practice-compare-with-the-original"></a>3. 跟读练习："与原音比较"

1. 播放一个文件，在你想练习的短句处（或稍前处）暂停。
2. 按 **PRACTICE**。Audio Buddy 会：
   * 以当前速度播放该短句（**LISTEN**，收听），
   * 蜂鸣并振动两次（**YOUR TURN**，轮到你），
   * 录下你的声音，直到你静默 `end_silence_ms`（默认 1.2 s），
   * 分析约 0.1–0.3 s，
   * 显示 **RESULT**（结果）。
3. 结果界面显示：
   * 0 到 100 的**得分**，
   * **mel NN**：旋律（语调）得分，见 3.1，
   * 该短句的**时间轴**，并标出错误部分；或者，当
     你练习的是一行字幕时，显示**句子，读错的单词以
     反白显示**（`est` = 单词位置为估计值，因为字幕
     文件没有单词时间标签；见
     [practice_features.md](practice_features.zh-CN.md#which-word-was-wrong)），
   * 错误部分列表：
     * **wrong**（错误）：你说的内容不同，或不清楚，
     * **missing**（遗漏）：原音中被你漏掉的部分，
     * **extra**（多余）：你额外加上的内容。
4. 用旋钮选择一个错误部分，按下旋钮即可听到原音中
   对应的部分。按两下 PRACTICE 可以听你自己的声音。

**你的语速不需要一致。** 比较时先将你的复述
拉伸到原音的长度，再将两者在时间上对齐
（动态时间规整）。以原音 0.6× 或 1.6× 的速度说话都没问题。
开头和结尾的停顿会被忽略。显示屏还会显示你相对于原音
说话的快慢。

提示：

* 在安静的房间中使用耳机麦克风（有线或蓝牙）。
* 使用蓝牙耳机时，Audio Buddy 会在练习期间将其切换到*语音模式*（HFP）
  以使用麦克风。在该模式下音质会降到电话音质；
  这是蓝牙的限制。练习结束后会切换回来。
* 比较检查的是*声音*，而不是语法。它能发现错误、遗漏和
  多余的语音和单词。它无法像老师那样评判
  口音的细微之处。
* 太严格还是太宽松？在设置中更改 **Strictness**（严格度，`sensitivity_x100`）。
  默认值为 100；70 为宽松，150 为严格。
* 开启 **Auto next**（自动下一句）后，得分 ≥ `pass_score` 时会自动
  进入下一个短句。

每次复述都会记录到 `/AUDIOBUDDY/stats.csv`，你可以用
电子表格打开它。开启 **Keep attempts**（保留复述录音）后，每次复述还会以 WAV 格式保存到
`/AUDIOBUDDY/PRACTICE/`。

新的学习功能在
[practice_features.md](practice_features.zh-CN.md) 中有完整的图文说明。简而言之：

### <a id="31-melody-check"></a>3.1 旋律检查

![旋律视图](images/screen_melody.svg)

在结果界面按 **MENU**，可以看到你的旋律（实线）叠加在
原音的旋律（虚线）上。最后一行说明句子**结尾**是上扬
还是下降，是否与原音一致。这就是疑问句和
陈述句的区别。两条旋律都是相对于各自说话人自己的嗓音来测量的，因此
低嗓音也能模仿高嗓音。设置 → **Melody check**（旋律检查）可将其关闭。

### <a id="32-which-phrase-is-practised"></a>3.2 练习的是哪个短句

练习界面的标题会告诉你：

* **A-B**：已设置 A-B 复读区间，练习的正是该区间
  （最长 12 s）；
* **Line**（行）：文件带有字幕，练习的是当前行。其文本
  会在你收听和说话时显示；
* **Practice**（练习）：由停顿检测器找到的短句；
* **Review**（复习）：从复习列表启动。

### <a id="33-review-list"></a>3.3 复习列表

**MENU → Review (due today)**（复习（今日到期））列出你应当再次练习的短句，
最紧急的排在最前。未通过的短句当天会再次出现；通过的短句
会在 1、2、4、8… 天后再次出现（Leitner 盒子法）。选择其中一个即可练习。该
列表由 `stats.csv` 生成，因此无需任何设置，但必须先
设置时钟。

## <a id="4-speed-control"></a>4. 速度控制

* 0.50× 到 2.00×，步进为 `speed_step`（默认 0.05）。播放时
  可随时更改；音高不变。
* 双击旋钮恢复到 1.00×。
* 速度会保留到下一个文件以及关机之后。
* 对语音效果最好。速度很快的音乐（高于 1.5×）听起来可能有
  "相位感"（phasey）；这对变速不变调来说是正常的。

## <a id="5-vibration-timer-menu--vibration-timer"></a>5. 振动定时器（菜单 → Vibration timer）

| 模式 | 作用 |
|---|---|
| **Interval**（间隔） | 每 N 分钟振动一次，例如提醒"再大声说一遍"、注意坐姿、喝水 |
| **Countdown**（倒计时） | N 分钟后振动一次（学习时段） |
| **Pomodoro**（番茄钟） | 工作 N 分钟 → 休息 5 min → ……；每完成第 4 轮后休息 15 min |
| **Alarm**（闹钟） | 每天在 HH:MM（`alarm_hour`、`alarm_min`） |

选择模式和分钟数，然后选择 *Start*（开始）。选择 *Stop*（停止）（或再次选择
该定时器）即可结束。设备关机时定时器仍会继续运行：
它会唤醒设备来振动。已连接的智能手表也会收到提醒。
请先设置时钟：设置 → *Clock hour* / *Clock min*（时钟小时 / 时钟分钟）。

## <a id="6-other-functions"></a>6. 其他功能

* **字幕**：把 `name.srt`、`name.vtt` 或 `name.lrc` 放在 `name.mp3` 旁边。
  播放器会显示当前行，PREV/NEXT 逐行跳转。
  设置 → **Subtitles**（字幕）可关闭显示。
* **间隙模式**（旋钮三击）：每个短句之后播放器都会暂停，让
  你大声复述，然后自动继续。显示屏会显示
  *Repeat now*（现在复述）及倒计时。暂停时长为短句长度 × **Gap
  length %**（间隙长度 %，默认 120 %）+ 0.5 s。按 PLAY 可跳过剩余的暂停。
* **A-B 复读**：在 A 点双击 PRACTICE，在 B 点再次双击。两点之间
  的部分循环播放；第三次双击关闭。设置了 A-B 时按 PRACTICE
  练习的正是该区间。
* **书签**：双击 MENU。列表位于菜单 → Bookmarks（书签）；选择
  其中一个即可跳转到该处。保存在 `/AUDIOBUDDY/bookmarks.csv`。
* **语音备忘**：长按 PRACTICE，或菜单 → Voice memo（语音备忘）。录音保存到
  `/RECORD/MMDD_hhmmss.WAV`。按 PLAY 或 MENU 停止。"Cannot create
  file"（无法创建文件）表示存储卡已满、写保护或未插卡。
* **断点续播**：开机后，从你上次停止的地方继续播放（`resume=1`）。
  播放停止（暂停、停止、文件结束、拔出等）约 5 s 后
  以及关机时，播放位置和所有已更改的设置会写入存储卡。
  播放音频时不会写入任何内容，这样存储卡永远不会
  打断声音：如果电池耗尽或设备在播放期间复位，
  它会从最后一次暂停处继续。
* **循环 / 随机**：设置 → Repeat（循环）：off（关）、file（单曲）、folder（文件夹）或 shuffle（随机）。
* **按键锁定**：长按旋钮，适合放在口袋里时使用。
* **自动关机**：空闲 `auto_off_min` 分钟后（默认 15；0 = 从不）。
* **统计**：菜单 → Statistics（统计）显示今天的复述次数、平均得分和
  练习分钟数，以及累计复述次数。

## <a id="7-outputs-and-inputs"></a>7. 输出和输入

| 输出 | 方式 | 备注 |
|---|---|---|
| 蓝牙耳机或音箱 | BT 按键 | *音乐音质*（A2DP，SBC）或*语音 + 麦克风*（HFP，8 或 16 kHz）。模块：FSC-BT1036C，纯蓝牙（无 Wi-Fi） |
| 有线耳机 / 带麦耳机 | 3.5 mm 插孔 | 插入即切换；4 极（CTIA）耳机可提供麦克风和一个按键 |
| 扬声器 | 内置 | 没有连接其他设备时使用 |

麦克风：蓝牙耳机麦克风（语音模式下）、有线耳机麦克风，
或板载麦克风（`mic_source`：0 自动，1 耳机，2 板载）。

如果蓝牙耳机断开，播放会**暂停**；它绝不会突然大声
切换到扬声器。

## <a id="8-smartwatch-and-phone-remote"></a>8. 智能手表和手机遥控

Audio Buddy 同时也是一个低功耗蓝牙（Bluetooth LE）设备（默认名称为 "AudioBuddy"，设置项
`bt_name`）。手表或手机可以：

* 播放 / 暂停 / 停止 / 下一个 / 上一个，更改速度和音量，
* 开始练习、重放错误部分、添加书签、启动振动定时器，
* 显示文件、位置、速度、最近一次得分和电量，
* 接收提醒（定时器、练习结果、低电量）并振动，
* 显示**完整的练习结果**：彩色时间轴、两条旋律
  曲线、句尾判断和错误部分列表，
* 切换间隙模式、启动最紧急的复习短句，以及切换
  设备的结果视图。

无需编写应用即可使用：在手机或 PC 上用
Chrome 或 Edge 打开 `tools/ble_remote/index.html`（Web Bluetooth）。手表应用开发者
（Wear OS、watchOS、Garmin...）可在
[ble_gatt.md](ble_gatt.zh-CN.md) 中找到完整协议。

## <a id="9-sd-card-layout"></a>9. SD 卡目录结构

```
/                       your audio (any folders), with optional subtitles:
                        unit3.mp3 + unit3.srt (or .vtt / .lrc) in the same folder
/AUDIOBUDDY/config.ini  settings (created on first start)
/AUDIOBUDDY/stats.csv   practice log
/AUDIOBUDDY/bookmarks.csv
/AUDIOBUDDY/PRACTICE/   attempts (ATTEMPT.WAV, or A00001.WAV... with keep_attempts=1)
/RECORD/                voice memos
```

（上表含义：`/` 为你的音频（任意文件夹），可附带字幕：同一文件夹中的 unit3.mp3 + unit3.srt（或 .vtt / .lrc）；
`config.ini` 为设置（首次启动时创建）；`stats.csv` 为练习日志；`bookmarks.csv` 为书签；
`PRACTICE/` 为复述录音（ATTEMPT.WAV，或在 keep_attempts=1 时为 A00001.WAV...）；`/RECORD/` 为语音备忘。）

支持的文件：**MP3**（MPEG-1/2/2.5 layer III，8–48 kHz，CBR 或 VBR，单声道
或立体声）和 **WAV**（PCM 8/16/24/32-bit 或浮点，任意声道数，
使用其中前两个声道）。文件名可以是长文件名并使用 UTF-8（FAT
LFN）。显示字体仅支持 ASCII，因此其他字符会显示为 `?`。每个
文件夹最多列出 64 项（按 A–Z 排序），因此大量文件请使用子文件夹。

**开机状态下更换存储卡**是允许的。拔出时设备会
停止播放、练习或录音，显示 *Card removed*（存储卡已拔出）并退出
Files（文件）界面；正在进行的录音会以已写入的内容关闭。插入
存储卡时会将其挂载（*Card inserted*（存储卡已插入），列表显示其根目录）；
*Card not readable*（存储卡无法读取）表示它不是 FAT32/FAT16 格式或接触不良。
不会自动重新打开上一个文件：请在 Files 中选择它。这需要卡座的
插卡检测开关；在使用不带该开关转接板的 Discovery 原型机上
（`board/board.h` 中的默认值 `SD_HAS_DETECT 0`），请只在关机时
更换存储卡。

### <a id="copy-files-from-a-computer-usb-drive"></a><a id="usb-drive"></a>从电脑复制文件（U盘）

设备可以作为 U盘使用，因此你无需取出存储卡即可添加、删除或重命名
文件。

![U盘界面](images/screen_usb.svg)

1. 打开设备，用 USB 数据线将其连接到电脑
   （PCB：USB-C 接口；Discovery 原型机：micro-USB 插座 **CN5**，
   而不是 ST-LINK 插座）。有些廉价线缆只能充电：如果
   没有任何反应，请换一根。
2. 1–2 秒后设备停止播放（播放位置会被保存），
   短暂振动并显示 **USB drive**（U盘）。电脑上会出现一个新驱动器
   （Windows：在资源管理器的*此电脑*下；macOS：在桌面 / 访达中；
   Linux：在文件管理器中）。无需驱动程序或应用。
3. 像使用任何 U盘一样复制文件。屏幕会显示已读取和
   写入的数据量；电脑访问存储卡时标题中的 `*` 会闪烁。
4. **在电脑上弹出该驱动器**（Windows：右键 → *弹出*；
   macOS：拖到废纸篓 / ⏏；Linux：*弹出*或*卸载*）。设备随即
   立刻收回存储卡（提示 *Ejected*（已弹出）），以暂停状态重新打开上一个文件
   并列出文件夹内容。之后随时可以拔下线缆。

电脑占用存储卡期间，设备无法播放、录音或练习
（按键和手机/手表会提示 *USB drive: eject first*（U盘：请先弹出））；音量、速度
和定时器仍然可用，电池也会充电。不弹出就拔线
同样会把存储卡交还给设备，但电脑仍在写入的文件可能
损坏，这和过早拔出 U盘是一样的。

* **不拔线退出 USB 模式**：按住 **MENU**（长按）。请先在
  电脑上弹出。在拔下线缆之前 USB 保持关闭。
* **仅充电，不作 U盘**：设置 → *USB drive* → off（`usb_drive = 0`）。
  墙插充电器本来就不会启动 USB 模式，因此用充电器充电时
  播放会继续。
* 设备必须处于开机状态。关机时，线缆只用于充电。
* 速度（估算值，尚未实测）：读取约 0.5–0.9 MB/s，写入
  更慢，取决于存储卡。一个 60 分钟 128 kbit/s 的 MP3（≈ 58 MB）大约需要
  1–2 分钟。大批量文件请用读卡器复制。
* 在电脑上编辑的 `config.ini` 设置会在下次
  启动时读取，而不是在 USB 模式结束时读取。
* 工作原理和调试方法：[usb_drive.md](usb_drive.zh-CN.md)。

### <a id="usb-keyboard-and-mouse"></a><a id="usb-keyboard"></a>USB 键盘和鼠标

普通 USB 键盘、USB 鼠标或无线键盘 /
鼠标套装的接收器可以控制播放器：通过
**OTG 转接头**将其插入 USB 接口（PCB：USB-C 公头 → USB-A 母座，即为手机出售的那种；
Discovery 原型机：插在 **CN5** 上的 micro-USB OTG 转接头）。大约半
秒后，显示屏会显示 *Keyboard ready*（键盘就绪）、*Mouse ready*（鼠标就绪）或 *Keyboard +
mouse ready*（键盘 + 鼠标就绪）。

![键盘和鼠标操作](images/usbkb_keymap.svg)

* **Space** 的作用与 PLAY 相同：单击 = 播放 / 暂停，**双击 = 停止**。
  **Left / Right** 相当于 PREV / NEXT，**Esc** 相当于 MENU，**P** 相当于
  PRACTICE，**B** 相当于 BT，**Tab** 相当于按下旋钮。单击、双击
  和按住的含义与按键上的相同（第 2 节）。
* **Up / Down** 或 **[ / ]**：速度。**− / +**：音量。**1**：正常速度。
  **PgUp / PgDn**：上一个 / 下一个文件。**Home**：回到开头。
  **Shift + Left / Right**：向后 / 向前跳转。**S** 停止，**R** 录音，
  **A** A-B 复读，**K** 书签，**G** 间隙模式。
* 在菜单中：方向键移动或更改数值，**Enter** = 确定，**Esc** = 返回。
* 鼠标：左键 = PLAY，右键 = MENU，滚轮单击 = PRACTICE，侧
  键 = PREV / NEXT，**滚轮转动相当于旋钮**。
* 插着键盘时，由电池为其供电：设备**不会
  充电**，U盘功能也关闭。键盘从电池消耗的电流约为其自身电流的
  1.5×；不需要时请拔下。
* 不支持：蓝牙键盘（蓝牙模块无法连接
  键盘）、USB 集线器或内置集线器的键盘、多媒体键、Caps Lock
  指示灯。
* 关闭：设置 → *USB keyboard*（USB 键盘）（`usb_keys = 0`）。
* 完整的按键表、提示信息和故障排除：
  [usb_keyboard.md](usb_keyboard.zh-CN.md)。

## <a id="10-configini"></a>10. config.ini

可在 PC 上编辑，或在串口控制台上用 `set <key> <value>` 修改。未知的
键会被忽略；超出范围的值会被钳位到范围内。以 `;` 或
`#` 开头的行是注释。

| 键 | 范围 | 默认值 | 含义 |
|---|---|---|---|
| `speed_x100` | 50–200 | 100 | 播放速度 ×100，音高不变 |
| `speed_step` | 1–25 | 5 | 旋钮每格的速度变化量 |
| `volume` | 0–100 | 60 | 音量 % |
| `repeat_mode` | 0–3 | 0 | 0 关，1 单曲，2 文件夹，3 随机 |
| `resume` | 0/1 | 1 | 从上次停止处继续 |
| `skip_s` | 1–60 | 5 | 快退 / 快进步长，单位为秒 |
| `double_click_ms` | 150–800 | 350 | 双击两次单击之间的最大间隔 |
| `long_press_ms` | 300–2000 | 700 | 长按的按住时间 |
| `vib_enabled` | 0/1 | 1 | 振动开/关 |
| `vib_strength` | 30–100 | 80 | 振动强度 % |
| `vib_mode` | 0–4 | 0 | 定时器：0 关，1 间隔，2 倒计时，3 番茄钟，4 每日闹钟 |
| `vib_minutes` | 1–600 | 25 | 定时器分钟数（间隔 / 倒计时 / 番茄钟工作时长） |
| `alarm_hour`, `alarm_min` | 0–23, 0–59 | 7, 0 | 每日闹钟时间 |
| `sensitivity_x100` | 50–200 | 100 | 练习严格度（50 宽松 … 200 严格） |
| `end_silence_ms` | 500–4000 | 1200 | 静默达到该时长后结束你的复述 |
| `practice_auto_next` | 0/1 | 0 | 得分及格后进入下一个短句 |
| `pass_score` | 0–100 | 80 | 及格所需得分 |
| `keep_attempts` | 0/1 | 0 | 将每次复述保存为 WAV |
| `mic_source` | 0–2 | 0 | 有线麦克风：0 自动，1 耳机，2 板载 |
| `mic_gain_db` | 0–29 | 20 | 麦克风增益 dB：0、13、20 或 29（其他值向下取整） |
| `beep` | 0/1 | 1 | 录音前蜂鸣 |
| `pitch_feedback` | 0/1 | 1 | 同时评判旋律（语调） |
| `gap_mode` | 0/1 | 0 | 每个短句后暂停，以便你复述 |
| `gap_percent` | 50–300 | 120 | 间隙长度，占短句长度的 %（+0.5 s） |
| `subtitles` | 0/1 | 1 | 显示与音频同名的 .srt/.vtt/.lrc 文件 |
| `bt_auto_connect` | 0/1 | 1 | 开机时重连上次的耳机 |
| `bt_name` | 文本 | AudioBuddy | 蓝牙 / BLE 名称 |
| `auto_off_min` | 0–120 | 15 | 空闲 N 分钟后关机（0 = 从不） |
| `contrast` | 1–255 | 143 | 显示对比度 |
| `usb_drive` | 0/1 | 1 | 通过 USB 线连接的电脑可将存储卡作为 U盘打开（0 = 仅充电） |
| `usb_keys` | 0/1 | 1 | 通过 OTG 转接头连接的 USB 键盘 / 鼠标可控制播放器（[详情](usb_keyboard.zh-CN.md)） |
| `last_file`, `last_pos_ms` | | | 状态，由设备写入 |

确切的默认值见 `firmware/stm32/src/app/settings.c` 中的
`settings_defaults()`。删除 `config.ini` 即可恢复默认值。

## <a id="11-lights-and-vibration"></a>11. 指示灯和振动

| LED | 含义 |
|---|---|
| 绿色 | 正在播放或录音 |
| 蓝色 | 蓝牙耳机已连接（另外：启动过程中蓝灯常亮） |
| 红色 | 电量低于 10 % |

| 振动 | 含义 |
|---|---|
| 轻触 | 按键按下 |
| 两次短振 | 已停止 / 轮到你说话 / 耳机已断开 |
| 长–短 | 练习得分良好 |
| 五次快振 | 发现错误部分 |
| 三次长振 | 定时器或闹钟结束 |
| 轻柔双脉冲 | 电量低 |

## <a id="12-battery"></a>12. 电池

* 电量显示在状态栏中。电压降到 3.55 V 时显示 "Battery low"（电量低），
  并通知手表。降到 3.40 V 时设备保存状态并关机。
* 通过 USB-C 充电，可使用充电器或电脑（使用电脑时，存储卡
  也会变成 U盘，见 [U盘](#usb-drive)）。
* 续航时间尚未实测。请在你制作的设备上测量并记录在此处。

## <a id="13-serial-console-for-developers-and-power-users"></a><a id="serial-console"></a>13. 串口控制台（面向开发者和高级用户）

在调试接口（PCB 上为 J2，Discovery 原型机上为 PB6/PB7）上使用 115200 8N1 的终端。
输入 `help`。

```
ls [dir]            list audio files          play <path>   open + play
p                   play/pause                stop          stop
next | prev         next/prev phrase          seek <s>      jump to second
speed <50..200>     speed x100                vol <0..100>  volume
ab                  A-B repeat                bm            bookmark
practice            start/stop practice       err           replay next wrong part
rec                 voice memo start/stop     status        state dump
timer <mode> <min>  mode: off|interval|countdown|pomodoro; timer alarm [hh:mm]
vib <0..8>          test a vibration pattern  time [YYYY-MM-DD hh:mm]
bt pair|last|off|forget|a2dp|hfp              set <key> <value> / config
bt at <command>     send an AT command to the Bluetooth module (answer in the log)
bt log on|off       print every line the module sends
bt bridge           PC <-> module UART (Feasycom tools; reset to leave)
gap [on|off]        pause after each phrase   review        practise the most urgent phrase
range <a_s> <b_s>   practise a..b seconds     sub           subtitle status / current line
melody              result: words <-> melody view
i2c                 scan the I2C bus
reboot
```

（命令说明：`ls` 列出音频文件；`play` 打开并播放；`p` 播放/暂停；`stop` 停止；`next | prev` 下一个/上一个短句；
`seek` 跳到指定秒；`speed` 速度 ×100；`vol` 音量；`ab` A-B 复读；`bm` 书签；`practice` 开始/停止练习；
`err` 重放下一个错误部分；`rec` 开始/停止语音备忘；`status` 输出状态；`timer` 定时器模式与分钟数，`timer alarm` 设置闹钟；
`vib` 测试振动模式；`time` 设置时间；`bt pair|last|off|forget|a2dp|hfp` 蓝牙配对/重连上次/关闭/清除配对/切换 A2DP/HFP；
`set` / `config` 修改或查看设置；`bt at` 向蓝牙模块发送 AT 命令（应答见日志）；`bt log` 打印模块发送的每一行；
`bt bridge` PC <-> 模块 UART 透传（用于 Feasycom 工具；复位即可退出）；`gap` 每个短句后暂停；`review` 练习最紧急的短句；
`range` 练习 a..b 秒；`sub` 字幕状态 / 当前行；`melody` 结果视图 单词 <-> 旋律；`i2c` 扫描 I2C 总线；`reboot` 重启。）
