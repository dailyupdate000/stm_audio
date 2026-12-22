[English](roadmap.md) | 简体中文

# <a id="roadmap-and-feature-ideas"></a>路线图与功能设想

v1.0 已完成：[用户手册](user_manual.zh-CN.md)中的全部内容。

v2.0 已完成：ESP32（Wi-Fi + 蓝牙）被纯蓝牙模块 FSC-BT1036C 取代，不再有 Wi-Fi，也不再需要第二套固件
（[bt_module.md](bt_module.zh-CN.md)）。该版本增加了远程协议 v3（通过模块的 BLE 服务传输文本消息），以及用于蓝牙跟读练习的 16 ↔ 48 kHz 采样率转换。

v1.1 已完成，参见 [practice_features.md](practice_features.zh-CN.md)：

| 功能 | 位置 |
|---|---|
| 在 A-B 区间（以及单条字幕行）上练习 | `app/practice.c` `practice_start()` |
| 间隔模式（听 – 暂停 – 跟读） | `app/app.c` `gap_process()` |
| 间隔重复：采用 Leitner 盒子的复习列表 | `practice/review.c`、`ui.c` `draw_review()` |
| 字幕 / 文稿（.srt、.vtt、.lrc） | `audio/subtitle.c` |
| 音高 / 语调曲线，句尾语调检查 | `practice/features.c`（YIN）、`practice/intonation.c` |
| 在手机上查看详细结果（自 2.0 起使用 `R` 消息） | `shared/remote_protocol.h`、`app/practice.c` `send_result()`、`tools/ble_remote/index.html` |

以下是其余的建议，按"对语言和口语学习者的价值与所需工作量之比"排序。每一项都注明了在代码中应放在哪里。

## <a id="first-confirm-the-bluetooth-module-on-real-hardware"></a>首先：在真实硬件上验证蓝牙模块

在开发任何新功能之前，先在 FSC-BT1036 评估板或第一块样机上完成 [bt_module.md](bt_module.zh-CN.md)
第 7 节的 7 项检查：

* 以 I2S 输入作为发送音源；
* 麦克风输出到 I2S；
* 不建立通话时的语音通路；
* 耳机按键事件；
* 编解码器；
* 两条通路中的 48 kHz 格式。

如果 I2S 通路无法按需要工作，备选方案是：用 WM8960 的线路输出驱动模块的模拟线路输入，再把模块的模拟输出接回来
（需要修改硬件；会损失一些音质）。请先咨询 Feasycom：也许一个固件设置就能解决问题。

## <a id="next-small-effort-high-value"></a>下一步（工作量小，价值高）

| 功能 | 原因 | 做法 / 位置 |
|---|---|---|
| **蓝牙 CVSD 麦克风的窄带模式** | 使用 8 kHz HFP 时，较高的 mel 频带是空的，可能导致误报 | `compare.c`：当耳机使用 CVSD 时跳过 3.8 kHz 以上的频带。模块的 `+CODEC=` 事件（AT 手册 4.1.5）应能指明当前使用的语音编解码器：在 `bt_module.c` 中将其解析到 `link_bt_state.codec`（保存在 `g_app.bt_codec` 中，目前始终为 0） |
| **按文件记忆播放速度** | 播客放慢听，有声书正常速度听 | 将 `speed_x100` 与 `last_pos_ms` 一起存入一个小文件 `/AUDIOBUDDY/files.csv` |
| **睡眠定时器** | 躺在床上听 | 复用振动定时器的 COUNTDOWN（倒计时）：淡出并关机 |
| **在手表上显示电池百分比** | 已经在 `link_status` 中发送，只需显示出来 | 只需修改手表应用 |

## <a id="later-medium-effort"></a>以后（中等工作量）

| 功能 | 原因 | 做法 / 位置 |
|---|---|---|
| **声调语言反馈** | 中文、越南语、泰语：每个音节的声调都承载意义 | 音高曲线已经实现（v1.1）。增加音节切分（能量峰值），并逐音节比较声调形状，而不是比较整个短语 |
| **在复习列表和手机上显示字幕文本** | 看到薄弱短语对应的是哪一句 | 显示列表时按 `start_ms` 查找对应的字幕条目；在 `link_result` 中增加一个短文本字段（协议 v3） |
| **Unicode 字幕** | 西里尔字母、希腊字母、中日韩文字 | 需要在闪存中放入更大的字库（12×12 的 CJK 子集约 200 KB），并在 `oled.c` 中实现 UTF-8 渲染 |
| **流利度指标** | 停顿、语速、犹豫 | 基于本次跟读的 VAD：统计 > 300 ms 的停顿，并根据能量峰值估计音节速率 |
| **均衡器 / 人声增强** | 在廉价耳塞上让语音更清晰 | WM8960 有 5 段 EQ；或在 `audio_engine.c` 中实现一个 biquad 搁架滤波器 |
| **响度归一化** | 文件音量差异很大 | 使用 MP3 中的 ReplayGain 标签（ID3 TXXX），或测量开头几秒的 RMS |
| **文件夹播放列表 / M3U** | 课程结构 | 在 `files.c` 中解析 `.m3u` |
| **AAC / Opus / FLAC** | 其他格式 | FLAC：dr_flac 放得下（RAM 约 10 KB）。AAC：授权和 RAM 都是问题（在 PCB 所用的 F429 上问题小一些，它还有 65 KB 空闲 SRAM）。 |

## <a id="bigger-needs-hardware-or-a-lot-of-work"></a>更大的项目（需要硬件改动或大量工作）

| 功能 | 原因 | 备注 |
|---|---|---|
| **单词级反馈**（"你说的是 X 而不是 Y"） | 学习者真正想要的反馈 | 需要音素识别器；对 STM32F4 来说太大。可选方案：由手机应用通过 BLE 完成识别，Audio Buddy 负责计时和界面。 |
| **手机应用**（Android） | 同步统计数据，历史图表 | BLE 消息（包括练习结果）已在 [ble_gatt.md](ble_gatt.zh-CN.md) 中定义；网页已能显示结果。原生应用可以增加历史记录和图表 |
| **LE Audio（LC3）** | 延迟更低，麦克风音质优于 HFP | 需要支持 BLE 音频的射频芯片（nRF5340；FSC-BT1036C 是蓝牙 5.2 经典蓝牙 + BLE，不支持 LE Audio） |
| **双向"对话"模式** | 练习对话：设备播放角色 A，用户说角色 B | 需要一种对话文件格式（双轨 WAV 或提示点列表） |
| **听力保护限制器** | 儿童、长时间使用 | WHO 安全聆听标准：限制 dB × 时间；需要针对每副耳机进行校准 |

## <a id="engineering-backlog"></a>工程待办事项

* 在硬件上测量：各流水线阶段的 CPU 负载（在
  `engine_process` 前后读取 DWT 周期计数器）、STOP 模式电流以及电池续航时间。将结果写入 [architecture.md](architecture.zh-CN.md)。
* 用真人语音调整语调检查参数（`practice/intonation.h` 中的 `INTO_GOOD_DEV_ST`、`INTO_BAD_DEV_ST`、`INTO_END_CHANGE_ST`）；目前只用合成语音调过。
* 在硬件上测量 YIN 每帧的开销（在
  `yin_pitch()` 前后读取 DWT 周期计数器）。
* 用真人语音调整比较算法：设置
  `keep_attempts=1` 收集 20–50 次跟读，然后在这些数据上重新进行参数扫描（扫描方法见 `tests/host/test_main.c` / `abtool compare`）。
* CI：每次 push 时运行 `tests/host/build.ps1` 和两项编译检查
  （GitHub Actions `windows-latest`，`pip install ziglang`）。
* 测量蓝牙模块在 RESET（断电）状态和音频流传输时的电流；更新 `hardware/README.md` 中的功耗预算。
* 在 Discovery 板上做一个不依赖 HAL 的 I2S + DMA 单元测试：用跳线将 I2S2 TX → RX 环回，并检查数据是否逐位一致（可发现时隙和格式错误）。
