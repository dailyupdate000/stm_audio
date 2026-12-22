[English](practice_features.md) | 简体中文

# <a id="learning-features-subtitles-gap-mode-a-b-practice-melody-check-review-list-phone-results"></a>学习功能：字幕、间隔模式（gap mode）、A-B 练习、旋律检查、复习列表、手机端结果

本指南介绍固件 1.1 新增的六项学习功能（自 2.0 起，手机端结果通过远程协议 v3、经纯蓝牙模块传输）：每项功能的作用、使用方法、内部原理以及代码位置。所有图片都在 `docs/images/` 中，由 `tools/docs/gen_pictures.py` 绘制。OLED 图片使用设备自身的 5×7 字体和 `app/ui.c` 中的坐标，因此与真实显示一致。

| 功能 | 一句话概述 | 主要代码 |
|---|---|---|
| [字幕](#1-subtitles) | 在显示屏上显示正在朗读的那一行 | `audio/subtitle.c` |
| [读错的单词](#which-word-was-wrong) | 结果中指出你读错的单词 | `audio/subtitle.c`（`sub_words`）、`app/practice.c`（`map_words`） |
| [间隔模式](#2-gap-mode-listen--pause--repeat) | 播放器在每个短语后暂停，让你跟读 | `app/app.c`（`gap_process`） |
| [A-B 与字幕行练习](#3-which-phrase-is-practised) | 精确练习你选定的区间，或某一行字幕 | `app/practice.c`（`practice_start`） |
| [旋律检查](#4-melody-intonation-check) | 将你的音高曲线与原声进行比较 | `practice/features.c`（YIN）、`practice/intonation.c` |
| [复习列表](#5-review-list-spaced-repetition) | 薄弱短语按逐渐增长的间隔再次出现 | `practice/review.c` |
| [手机端结果](#6-detailed-results-on-the-phone) | 在手机上查看完整结果，包括时间轴和旋律 | BLE 消息 `R`（协议 v3）、`tools/ble_remote/index.html` |

---

## <a id="1-subtitles"></a>1. 字幕（Subtitles）

![带字幕的播放器](images/screen_player_subtitles.svg)

### <a id="use"></a>使用方法

将与音频文件**同名**的字幕文件复制到同一文件夹：

```
/ENGLISH/unit3.mp3
/ENGLISH/unit3.srt      <- or unit3.vtt, or unit3.lrc
```

打开该音频文件后，播放器会显示当前行（三行，每行 21 个字符，自动按单词换行；末尾的 `~` 表示该行更长、未显示完）。两行字幕之间则显示文件名。设置 → **Subtitles**（`subtitles=1`）用于打开或关闭字幕显示。

有字幕时，**PREV / NEXT 按行跳转**，这比停顿检测器更精确。PREV 的行为与 CD 播放器相同：按一次回到当前行的开头；1.5 s 内再按一次则跳到上一行。

支持的格式：

| 格式 | 示例 | 说明 |
|---|---|---|
| SRT | `00:01:02,500 --> 00:01:05,000` + 文本 | 电影和课程字幕的常用格式 |
| WebVTT | `00:01:02.500 --> 00:01:05.000` | 带 `WEBVTT` 文件头，时间后面的 cue 设置会被忽略 |
| LRC | `[01:02.50]text` | 歌词格式；支持每行多个时间标签以及 `[offset:+300]`。一行持续到下一行开始，最长 10 s |

UTF-8（带或不带 BOM）和 Latin-1 文件都可以使用。显示屏只能显示 ASCII，因此重音符号会被去掉（`é` → `e`），排版引号会变成普通引号。`<i>` 之类的 HTML 标签和 `{\an8}` 之类的 ASS 标签会被删除。

### <a id="which-word-was-wrong"></a>哪个单词读错了

![标出读错单词的结果界面](images/screen_practice_words.svg)

练习一行字幕时，结果界面显示的是**句子本身**，而不是时间轴。你读错或漏读的单词以**反色**显示；用旋钮选中的错误所对应的单词带有**下划线**。手机或手表上的提醒也会列出这些单词，例如 `Score 74 - check: station?, bank.`。

精确程度取决于字幕文件：

| 字幕文件 | 单词时间 | 屏幕显示 |
|---|---|---|
| 带**单词时间标签**（卡拉 OK 风格） | 精确 | — |
| 只有普通行 | 估算 | 在你的语速旁显示 `est` |

单词时间标签的格式如下：

```
enhanced LRC:  [00:12.00]<00:12.00>Where <00:12.40>is <00:12.55>the <00:12.80>station?
WebVTT:        00:00:12.000 --> 00:00:14.000
               Where <00:00:12.400>is <00:00:12.550>the <00:00:12.800>station?
```

你不必手动输入这些标签。免费的“强制对齐”（forced alignment）工具可以在 PC 上找出每个单词的时间，而 `tools/subtitles/words_to_lrc.py`（标准 Python，可离线运行）会把它们输出的 JSON 转换成增强型 LRC 文件：

```
whisperx lesson.mp3 --output_format json          # -> lesson.json (segments with words)
python tools/subtitles/words_to_lrc.py lesson.json lesson.lrc
```

或者，如果你已经有准确的文本，可以使用 aeneas（`lesson.txt` 中每行一个单词；脚本会在 `. ! ?` 处把单词拼接成行）：

```
python -m aeneas.tools.execute_task lesson.mp3 lesson.txt "task_language=eng|is_text_type=plain|os_task_file_format=json" lesson.json
python tools/subtitles/words_to_lrc.py lesson.json lesson.lrc
```

把 `lesson.lrc` 复制到 `lesson.mp3` 旁边。对齐工具无法确定时间的单词（WhisperX 会跳过一些数字和符号）不带标签，由设备进行估算。请查阅该工具自身的文档以了解其当前选项。

没有标签的行同样可用：其中的单词会按长度比例分布在该行原声实际朗读的那一段上，并在逗号或句号之后稍加一点时间。通常误差在一个单词以内；短行比长行更精确。只有部分单词带标签也没问题：标签之间的单词会在两个标签之间估算。

限制：

* 仅当所练习的短语恰好是**一行字幕**时有效（通过该行、NEXT/PREV 选中的短语，或恰好包含一行的 A-B 区间）。否则仍像以前一样显示时间轴；
* 它指出的是哪个**单词**听起来不同，而不是单词中的哪个音（例如把 “th” 读成 “s”）：设备比较的是声音，不做语音识别；
* 每行最多 24 个单词可分别标记；更长行的其余部分都计入最后一个单词。

工作原理：

1. `compare_run()` 像以前一样，以原声中的时间找出错误部分，并且还会报告原声语音的开始位置（`ref_speech_start_ms`）。
2. `sub_words()` 从文件中读取该行一次，去掉标签的同时记录每个 `<time>` 标签及其所属单词，并把文本拆分为单词（不含字母或数字的记号，例如 `-`，会被跳过）。
3. 没有标签的单词获得估算的开始时间（权重：字母数 + 2，在 `, ; :` 之后 +3，在 `. ! ?` 之后 +5）；每个单词在下一个单词开始处结束。
4. 当某个错误部分覆盖一个单词的至少一半、或至少 100 ms，或者该单词包含错误部分的中点时，`sub_words_in_range()` 就标记该单词。一个单词取标记它的各错误部分中最严重的等级。
5. `ui.c` 中的 `draw_result_words()` 以与播放器相同的换行方式绘制该行，并保证选中的错误始终可见（3 行，每行 21 个字符）。

### <a id="how-it-works"></a>工作原理

![字幕索引](images/subtitle_index.svg)

一小时的课程很容易就有 1000 行、60 KB 的文本，但可用的 RAM 只有大约 5 KB。因此文本留在 SD 卡上，设备只保存一个**索引**：每行的开始时间、长度以及其文本在文件中的起始位置。每行 8 字节，4 KB 可容纳最多 512 行。

* `sub_open()` 只打开文件。播放立即开始。
* 主循环每执行一遍都会调用 `sub_process()`。它读取 256 字节，把找到的行加入索引，因此建立索引永远不会阻塞音频。一小时的 SRT 大约一秒即可完成索引。
* `sub_text_at(pos)` 在索引中二分查找 `pos` 处的行，从文件中读取这一行并进行清理。结果会被缓存，因此每行只读一次文件，而不是每秒读十次。
* LRC 的行可能是乱序的（重复的副歌带有多个时间标签），因此新条目按排序位置插入。

限制：每个文件 512 行（会弹出提示 *Subtitles: first 512 lines*（字幕：仅前 512 行）；之后的行被忽略）；每行文本 120 个字符。非有效 UTF-8 的文件按 Windows-1252 / Latin-1 读取，每个字母一个字节。

---

## <a id="2-gap-mode-listen--pause--repeat"></a>2. 间隔模式（Gap mode）：听 – 暂停 – 跟读

![间隔模式时间线](images/gap_mode.svg)

![显示屏上的间隔模式](images/screen_gap.svg)

### <a id="use-1"></a>使用方法

**三击旋钮**（或设置 → Gap mode、手机按钮 *Gap mode*，或在控制台输入 `gap on`）。每个短语结束后播放器都会暂停，显示 **Repeat now**（现在跟读）和倒计时条，并短暂振动一下（设备放在口袋里时很方便）。大声跟读该短语（*影子跟读*，shadowing）；之后播放器会自动继续。

* 暂停时长 = 短语时长 × **Gap length %**（间隔长度百分比）+ 0.5 s。默认 120 %，因此 2 s 的短语对应 2.9 s 的暂停。范围 50–300 %；暂停时长始终在 1–20 s 之间。
* PLAY 跳过剩余的暂停。PREV / NEXT 跳转后继续播放。
* 在练习或录制语音备忘时，间隔模式不起作用，因此它不会造成干扰。

间隔模式用于快速、轻松、不打分的重复练习。PRACTICE 则用于仔细检查某一个短语。

### <a id="how-it-works-1"></a>工作原理

`app/app.c` 中的 `gap_process()` 在主循环中运行。

* **有字幕时**，短语在其字幕行的结束时间处结束。该函数记住正在播放行的结束位置，当播放位置到达时暂停。边界是精确的。
* **没有字幕时**，它使用播放期间本来就在运行的停顿检测器（`practice/vad.c`，PREV/NEXT 也使用它）。当检测器报告 `PH_END`（语音之后安静 300 ms）时，播放器暂停。也就是说暂停发生在说话人停下 300 ms 之后，感觉很自然。短语时长根据检测器保存的短语开始位置计算。

---

## <a id="3-which-phrase-is-practised"></a>3. 练习的是哪个短语？

![短语选择](images/phrase_choice.svg)

PRACTICE 现在按以下顺序选择短语。练习界面的标题会显示采用了哪种选择：

| 标题 | 来源 | 条件 |
|---|---|---|
| `A-B 12.3s` | A-B 复读区间 | 已设置 A 和 B（双击 PRACTICE 两次）。更长的区间会截断为 12 s，即录音上限 |
| `Line 12.3s` | 一行字幕 | 文件带字幕，且某行正在朗读或结束不到 3 s。会在该行前加 120 ms、后加 200 ms，因为字幕时间往往略紧 |
| `Practice 12.3s` | 停顿检测器 | 其他情况，与以前相同 |
| `Review 12.3s` | 复习列表 | 从复习列表启动；使用保存的开始位置和时长 |

练习期间 A-B 循环会关闭，否则它会与练习播放器冲突。离开练习后它会恢复。练习期间，如果有字幕，NEXT / PREV 会跳到下一行或上一行字幕（A-B 区间除外，它没有“下一个”）。

![练习一行字幕](images/screen_practice_line.svg)

当短语是一行字幕时，在你收听和说话期间，该行文本都显示在练习界面底部。

控制台命令 `range 12.5 15.0` 可以练习任意以秒为单位的区间。

---

## <a id="4-melody-intonation-check"></a>4. 旋律（语调）检查

![结果界面，单词视图](images/screen_practice_result.svg)
![结果界面，旋律视图](images/screen_melody.svg)

### <a id="use-2"></a>使用方法

结果界面仍然显示**单词得分**（发音）。如果旋律检查已打开（设置 → **Melody check**，`pitch_feedback=1`，默认打开），右上角还会显示 **mel NN**。在结果界面按 **MENU** 可切换到**旋律视图**：

* 虚线：原声的旋律；
* 实线：你的旋律；
* 图下方的刻度：你偏差超过 3 个半音的位置；
* 最后一行：**句尾**是否按应有的方式上扬或下降。

句尾最为重要：在许多语言中，正是它决定一句话是疑问句（↗）还是陈述句（↘）。“Ending: should rise”（句尾：应上扬）表示你把疑问句读成了陈述句。

再按一次 MENU 回到单词视图。长按 MENU 退出练习。如果有声语音太少，无法测量旋律（耳语、短语过短），会弹出提示说明，视图不会切换。

### <a id="how-it-works-2"></a>工作原理

![语调处理流程](images/intonation.svg)

1. **音高（YIN）。** 对每个特征帧（每 20 ms 一个 25 ms 的窗口，与单词比较使用相同的帧），`features.c` 运行 YIN 音高检测器：
   * *差分函数* d(τ) 将该帧与其自身平移 τ 个采样后的结果进行比较；
   * *累积均值归一化* d′(τ) 使判决与响度无关；
   * 取 d′ 首次低于 0.15 的 τ，并用抛物线插值进行细化。

   搜索范围为 70–400 Hz，因此男性、女性和儿童都能覆盖。安静帧（低于 −50 dB）以及没有明确周期的帧被视为**清音**（unvoiced）。结果以每帧一个字节存储，单位为 50 Hz 以上的四分之一半音（0 = 清音），从而保持很低的开销：每帧 1 字节，总共约 1.4 KB。
2. **以你自己为基准。** 男性模仿女性时会低一个八度，这是正确的。因此每条曲线都换算成相对于*该说话人自身中位音高*的半音数。与中位数相差超过 9 个半音的值属于音高跟踪错误（八度跳变），会被丢弃。
3. **对齐。** 单词检查已经找出你的每一帧对应原声的哪一帧（DTW 路径）。旋律检查复用这条路径，因此说得快或慢都没有影响。
4. **比较。** 对两个声音都是浊音的每对帧，计算以半音为单位的距离。平均距离给出旋律得分：≤ 1 个半音 = 100，≥ 5 个半音 = 0，中间线性变化。至少需要 10 对浊音帧；否则旋律为“未测量”。
5. **句尾。** 句尾是原声语音的最后 35 %。在这一段对原声旋律拟合一条直线（最小二乘），并在对齐路径的相同时刻（两个声音均为浊音处）对你的旋律拟合另一条直线，因此两个句尾覆盖相同的单词。在这一段内变化超过 1.5 个半音算作*上扬*或*下降*；小于此值为*平*。如果原声上扬或下降而你的不同，旋律得分扣 25 分（总是扣满 25 分：扣分发生在得分被限制为 100 之后）。

这些数值是 `practice/intonation.h` 中的常量，其取值理由写在旁边。主机测试 `test_intonation` 检查：相同旋律得分高；在上扬的疑问句上用下降句尾得分低；单调的声音得分居中。

限制：音高跟踪需要浊音，因此无法评判耳语。旋律得分衡量的是*起伏变化*，而不是口音或精确音高。它是在合成语音上调校的；对于真实人声，你可能需要调整 `INTO_GOOD_DEV_ST` 和 `INTO_BAD_DEV_ST`。

---

## <a id="5-review-list-spaced-repetition"></a>5. 复习列表（间隔重复）

![复习列表](images/screen_review.svg)

### <a id="use-3"></a>使用方法

**MENU → Review (due today)**（复习（今日到期））列出今天应再次练习的短语，最紧急的排在最前：

```
unit3     1:12  41 B0      file, position, last score, box
```

选中一项，Audio Buddy 会打开该文件并从这个短语开始练习。手机按钮 **Review due**（或控制台命令 `review`）会立即开始最紧急的那一项。

无需任何设置。列表根据练习日志 `/AUDIOBUDDY/stats.csv` 构建，每次练习都会写入该日志。必须设置时钟（设置 → Clock hour / Clock min，或在控制台输入 `time`），“今日到期”才真正指今天。

### <a id="how-it-works-3"></a>工作原理

![Leitner 盒子](images/review_leitner.svg)

这就是闪卡应用所使用的 **Leitner 系统**。

* 每个短语（同一文件、同一开始时间）有一个**盒子**（box）编号：连续通过的次数。当一次练习的得分 ≥ **Pass score**（及格分，`pass_score`，默认 80）*并且*没有发现错误部分时，即算通过；这与设备触发成功振动的规则相同（日志中的 `score` 和 `wrong_parts` 列）。
* 位于盒子 *b* 的短语在 0、1、2、4、8、16、32、64 天后再次到期（盒子 0 = 今天）。一次未通过会让它回到盒子 0。
* 到期列表的排序：盒子编号最低者优先，其次是上次得分最低者，再次是最久未练习的短语。

`review.c` 分小步读取 `stats.csv`（主循环每遍读四个 128 字节的块），同时屏幕显示 *Reading history…*（正在读取历史…），因此再长的日志也不会阻塞音频。它最多保存 32 个不同的短语，通过文件名加开始时间的哈希来识别。如果日志中的短语更多，则由你掌握得最好的短语（盒子编号最高，其次得分最高）腾出位置，因为它最不紧急。所有到期短语都会排序，列出最紧急的 16 个。

日志行从两端解析：开头是日期和时间，末尾是 6 或 7 个数字，中间是文件名。因此带逗号的文件名也能正常工作，旧固件写入的日志（没有 `pitch_score` 列）同样可以读取。

---

## <a id="6-detailed-results-on-the-phone"></a>6. 手机上的详细结果

![手机结果页面](images/phone_result.svg)

在 Chrome 或 Edge（Android、Windows、macOS、ChromeOS）中打开 `tools/ble_remote/index.html` 并连接。每次练习后 **Last practice result**（最近一次练习结果）卡片都会更新：

* 单词得分、旋律得分和你的语速；
* 彩色时间轴：正确、错误、遗漏、多余、停顿；
* 两条旋律曲线，比 128×64 显示屏上的更大；
* 用一句话描述的句尾情况；
* 错误部分列表，以及它们在短语中的时间。

*Practice* 下方的按钮发送新的遥控命令：**Gap mode**（切换）、**Review due**、**Words / melody**（切换设备上的结果视图）。

### <a id="how-it-works-4"></a>工作原理

每次分析后，STM32 把结果打包进 `struct link_result`（158 字节，`shared/remote_protocol.h`）。它通过蓝牙模块的 BLE 透传服务（`AT+GATTSEND`，见 [ble_gatt.zh-CN.md](ble_gatt.zh-CN.md)）以 `R` 消息发送到手机。最近一次结果会被保留，在应用连接并发送 hello（`H`）时再次发送。为了装进 158 字节：

* 64 个时间轴单元各占 4 位（32 字节）；
* 旋律以 32 个点而不是 64 个点发送，单位为半个半音（每点一个有符号字节，−128 = 清音）；
* 最多发送 8 个错误部分，时间以从短语开始算起的毫秒表示。

以文本表示时，结果是一条 321 个字符的消息（`R`、316 个十六进制数字、2 位校验和以及 `;`）。模块会按 MTU 需要将其拆分为若干条通知，网页再把它们拼接到 `;` 为止。字节布局见 [ble_gatt.zh-CN.md](ble_gatt.zh-CN.md#r-result-struct-link_result-158-bytes-device--phone)。

---

## <a id="7-memory-and-cost"></a>7. 内存与开销

| 项目 | RAM | 位置 |
|---|---|---|
| 特征帧中的音高字节（600 个参考帧 + 850 个练习帧） | 1.4 KB | CCM（`s_ref`、`s_user`） |
| 所练习行的单词及其标记（`s_words`、`s_word_bad`） | 0.4 KB | CCM |
| 字幕索引 + 文件对象 + 行缓存（`sub_t`） | 5.2 KB | SRAM |
| 复习表 + 文件对象（`review_t`） | 2.1 KB | CCM |
| 发送时位于栈上的结果数据包 | 158 B | 栈 |

加入这些功能后根据目标文件测得（`tests/target/compile_check.ps1`，固件 2.0，含蓝牙模块驱动；最终的 Keil 链接结果可能相差几百字节）：SRAM 131 072 字节中用了 126 587 字节（约 4.4 KB 空闲；加入 U 盘功能后为 128 860），CCM 65 536 字节中用了 39 100 字节 + 24 576 字节栈（约 1.8 KB 空闲），闪存 1 MB 中用了约 191 KB。完整的表格以及继续添加功能时应迁移哪些内容，见 [architecture.zh-CN.md](architecture.zh-CN.md#6-memory)。

CPU：YIN 处理 400 个采样，延迟最多 229，每帧约 65 000 次乘加（τ = 1…229 时 400 − τ 之和）。在 168 MHz、使用 FPU 的情况下，每 25 ms 帧应远低于 1 ms；这是估算值，尚未在硬件上实测。分析在你停止说话之后进行，所以只会让结果稍晚一点出现。字幕索引每遍循环读取 256 字节；复习扫描每遍读取 512 字节。

## <a id="8-testing-these-features"></a>8. 测试这些功能

| 内容 | 方法 |
|---|---|
| 音高、语调、字幕、复习、结果布局 | `tests\host\build.ps1`：`test_pitch`、`test_intonation`、`test_subtitles`、`test_subtitle_words`、`test_review`、`test_remote_protocol`（整个测试套件共 246 项检查） |
| 固件可为两种板子编译 | `tests\target\compile_check.ps1` 以及 `-Discovery` |
| 屏幕画面 | `python tools/docs/gen_pictures.py`，然后查看 `docs/images/screen_*.svg` |
| 在设备上 | [testing.zh-CN.md](testing.zh-CN.md#3-on-hardware-bring-up-checklist) 中的检查清单，第 21–26 项 |
