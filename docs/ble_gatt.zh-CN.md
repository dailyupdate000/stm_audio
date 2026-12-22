[English](ble_gatt.md) | 简体中文

# <a id="ble-remote-guide-for-smartwatch-and-phone-app-developers"></a>BLE 遥控：智能手表和手机应用开发者指南

借助 Audio Buddy 的 BLE 遥控功能，智能手表或手机应用可以：

* 控制播放；
* 读取播放器状态；
* 接收提醒（振动定时器、练习结果、电量低）；
* 接收**详细练习结果**（时间轴、错误部分、旋律曲线）。

自固件 2.0 起，蓝牙模块为 Feasycom FSC-BT1036C（无 Wi-Fi，见 [`bt_module.md`](bt_module.zh-CN.md)）。它的 BLE 部分提供一个固定的“透传”服务：两个特征，分别在两个方向上传输字节。Audio Buddy 通过它们发送简短的**文本消息**。这就是协议 **v3**。权威定义见 [`shared/remote_protocol.h`](../shared/remote_protocol.h)。

仓库中附带一个现成的客户端：`tools/ble_remote/index.html`，这是一个单文件 Web Bluetooth 页面，可在 Chrome 或 Edge 中离线使用。可将其作为参考实现和测试工具。

## <a id="connection"></a>连接

| 项目 | 值 |
|---|---|
| 设备名称 | `AudioBuddy`（设置项 `bt_name`）。请按名称扫描：模块的广播数据中是否列出服务 UUID 取决于其固件 |
| 服务 | `0000FFF0-0000-1000-8000-00805F9B34FB`（16 位 `FFF0`） |
| 写入（手机 → 设备） | `FFF2`，Write 和 Write Without Response |
| 通知（设备 → 手机） | `FFF1`，Notify。连接后启用通知（CCCD） |
| 连接数 | 同一时间仅一部手机或手表 |
| 安全 | 无要求（无需绑定） |
| MTU | 任意。消息由协议拆分和拼接，因此无需请求 MTU。更大的 MTU（Android `requestMtu(247)`）只会让长消息到达得更快 |

## <a id="messages"></a>消息

每条消息都是一行 ASCII 文本：

```
<type letter><payload, 2 hex digits per byte><checksum, 2 hex digits>;
```

* **type（类型）**：一个大写字母（见下表）。
* **payload（载荷）**：紧凑排列的小端 C 结构体的字节，以十六进制表示。大小写均可。
* **checksum（校验和）** = （类型字母的 ASCII 码 + 所有载荷字节之和）& 0xFF。
* **`;`** 表示消息结束。换行符（`\n`）也可作为结束符，这在 nRF Connect 中手动输入消息时很方便。设备总是发送 `;`。
* 空格和 `\r` 会被忽略。校验和错误或十六进制格式错误的消息会被丢弃，设备会对其计数（About 界面，“app err”）。

一条消息可能被**拆分**到多次 BLE 写入或多条通知中，而一条通知也可能同时包含一条消息的结尾和下一条消息的开头。请把字符收集到缓冲区中，并在每个 `;` 处截断。

示例：将速度设为 0.75×（`RC_SPEED_SET` = 5，arg = 75 = `0x004B`）：载荷为 `05 4B 00`。校验和 = `0x43`（'C'）+ 5 + 0x4B + 0 = `0x93`。消息为 `C054B0093;`。

| 类型 | 方向 | 载荷 | 时机 |
|---|---|---|---|
| `C` | 手机 → 设备 | `link_remote_cmd`，3 字节 | 应用中按下按钮 |
| `H` | 手机 → 设备 | 无（`H48;`） | 连接后立即发送：“hello” |
| `V` | 设备 → 手机 | 3 字节：协议版本（3）、固件主版本号、固件次版本号 | 对 `H` 的应答 |
| `S` | 设备 → 手机 | `link_status`，48 字节 | 对 `H` 的应答、状态变化时、播放期间每秒一次 |
| `A` | 设备 → 手机 | `link_alert`，36 字节 | 定时器、练习结果、电量低、曲目结束 |
| `R` | 设备 → 手机 | `link_result`，158 字节 | 每次练习之后，以及在 `H` 之后发送最近一次结果 |

应用应在启用通知后发送 `H`。如果 `V` 应答中的协议号不是 3，请提示用户更新应用或设备。

所有多字节字段均为**小端**，结构体为**紧凑排列**（packed，无填充）。

**版本。**
* 协议 v1/v2（固件 1.x）使用 ESP32，采用自定义 128 位服务，每个结构体对应一个特征。
* v3 保留相同的结构体和命令编号，只改变了传输方式。移植 v2 客户端时，把“读取/通知特征 X”替换为“接收消息 X”，把“写入 Control”替换为“发送 `C`”。

### <a id="c-command-struct-link_remote_cmd-3-bytes-phone--device"></a>`C` 命令：`struct link_remote_cmd`（3 字节，手机 → 设备）

| 偏移 | 类型 | 字段 |
|---|---|---|
| 0 | u8 | `cmd`（见下表） |
| 1 | i16 | `arg`（不使用时为 0）。也接受只含 `cmd` 的 1 字节载荷。 |

| cmd | 名称 | arg |
|---|---|---|
| 1 | `RC_PLAY_PAUSE` | – |
| 2 | `RC_STOP` | – |
| 3 | `RC_NEXT` | –（下一个短语/文件） |
| 4 | `RC_PREV` | – |
| 5 | `RC_SPEED_SET` | 速度 × 100，50..200（音高保持不变） |
| 6 | `RC_SPEED_UP` | –（+0.05×） |
| 7 | `RC_SPEED_DOWN` | –（−0.05×） |
| 8 | `RC_VOLUME_SET` | 0..100 % |
| 9 | `RC_AB_REPEAT` | –（设置 A → 设置 B → 清除） |
| 10 | `RC_PRACTICE` | – 对当前短语开始/停止影子跟读练习 |
| 11 | `RC_RECORD` | – 开始/停止自由录音 |
| 12 | `RC_VIB_TIMER` | 两次振动之间的分钟数，0 = 关闭 |
| 13 | `RC_SEEK_REL` | 秒，有符号 |
| 14 | `RC_REPLAY_ERROR` | – 重放下一个标记为错误的片段 |
| 15 | `RC_BOOKMARK` | – 在当前位置保存书签 |
| 16 | `RC_GAP_MODE` | 0 关闭，1 打开，2（或其他任何值）切换 |
| 17 | `RC_REVIEW` | – 练习复习列表中最紧急的短语 |
| 18 | `RC_PITCH_VIEW` | – 在练习结果界面：切换设备显示 单词 ↔ 旋律 |

未知的 `cmd` 值会被忽略。

### <a id="s-status-struct-link_status-48-bytes-device--phone"></a>`S` 状态：`struct link_status`（48 字节，设备 → 手机）

设备在状态变化时、播放期间大约每秒一次，以及每次收到 `H` 之后发送它。

| 偏移 | 类型 | 字段 | 说明 |
|---|---|---|---|
| 0 | u8 | `play_state` | 0 停止，1 播放，2 暂停，3 录音，4 练习 |
| 1 | u8 | `battery_pct` | 0..100 |
| 2 | u16 | `speed_x100` | 50..200 |
| 4 | u16 | `volume_pct` | 0..100 |
| 6 | u32 | `position_ms` | |
| 10 | u32 | `duration_ms` | 未知时为 0 |
| 14 | u8 | `last_score` | 练习得分 0..100，255 = 尚无 |
| 15 | u8 | `vib_timer_min` | 0 = 关闭 |
| 16 | char[32] | `title` | UTF-8，短于 32 字节时以 NUL 结尾 |

### <a id="a-alert-struct-link_alert-36-bytes-device--phone"></a>`A` 提醒：`struct link_alert`（36 字节，设备 → 手机）

| 偏移 | 类型 | 字段 | 说明 |
|---|---|---|---|
| 0 | u8 | `kind` | 1 定时器，2 练习结果，3 电量低，4 曲目结束 |
| 1 | u8 | `pattern` | 振动模式 id（与设备马达使用的 id 相同） |
| 2 | u16 | `value` | 例如得分（kind 2）或分钟数（kind 1） |
| 4 | char[32] | `text` | 用于手表屏幕的简短 UTF-8 消息 |

### <a id="r-result-struct-link_result-158-bytes-device--phone"></a>`R` 结果：`struct link_result`（158 字节，设备 → 手机）

每次练习后发送。设备保留最近一次结果并在收到 `H` 后再次发送，因此稍后连接的应用也能收到。客户端示意图：[phone_result.svg](images/phone_result.svg)。

| 偏移 | 类型 | 字段 | 说明 |
|---|---|---|---|
| 0 | u8 | `status` | 0 正常，1 未听到声音，2 原声中没有语音。其他字段仅在为 0 时有效 |
| 1 | u8 | `score` | 单词（发音）得分 0..100 |
| 2 | u8 | `n_seg` | `seg[]` 中有效条目数，0..8 |
| 3 | u8 | `pitch_score` | 旋律得分 0..100，**255 = 未测量**（已关闭或浊音语音太少） |
| 4 | i8 | `end_ref` | 原声的句尾：−1 下降，0 平，+1 上扬 |
| 5 | i8 | `end_user` | 用户的句尾，含义同上 |
| 6 | u16 | `user_speed_x100` | 用户语速相对原声的比值，×100（85 = 较慢） |
| 8 | u32 | `phrase_start_ms` | 短语在文件中的位置 |
| 12 | u16 | `phrase_len_ms` | |
| 14 | u8[32] | `timeline` | 覆盖原声短语的 64 个单元，每个 4 位，**低半字节在前**：0 正确，1 错误，2 遗漏，3 多余，4 停顿 |
| 46 | 8 × 6 bytes | `seg[8]` | 错误部分：u16 `ref_start_ms`、u16 `ref_end_ms`（从短语开始算起），u8 `kind`（1 错误，2 遗漏，3 多余），u8 `severity`（1 轻 … 3 重） |
| 94 | i8[32] | `melody_ref` | 原声的旋律，单位为**半个半音**，相对于说话人的中位音高；−128 = 清音 |
| 126 | i8[32] | `melody_user` | 用户的旋律，含义同上，取相同的 32 个时间点（已与原声对齐） |

解码时间轴单元 *b*：`(timeline[b >> 1] >> ((b & 1) * 4)) & 15`。

绘制旋律时，把两个数组画在同一条 x 轴上；y 轴范围取 ±24（±12 个半音）比较合适。即使是男性模仿女性，两条曲线也可以直接比较，因为每条曲线都相对于各自的说话人。

手表应用收到提醒时应振动。建议的振动模式（开/关，单位 ms），与网页遥控器使用的相同：

| kind | 模式 |
|---|---|
| 1 定时器 | 400 开，200 关，400 开 |
| 2 练习 | 150, 100, 150 |
| 3 电量低 | 800 |
| 4 曲目结束 | 200 |

## <a id="platform-notes"></a>平台说明

### <a id="message-codec-any-language"></a>消息编解码（任何语言）

```python
def encode(t: str, payload: bytes) -> bytes:
    s = (ord(t) + sum(payload)) & 0xFF
    return (t + payload.hex().upper() + f"{s:02X};").encode()

def decode(msg: str):                    # msg without the ';'
    t, h = msg[0], msg[1:]
    data, chk = bytes.fromhex(h[:-2]), int(h[-2:], 16)
    if (ord(t) + sum(data)) & 0xFF != chk:
        return None
    return t, data
```

### <a id="wear-os-android"></a>Wear OS（Android）

使用标准的 Android BLE API（`BluetoothLeScanner`、`BluetoothGatt`）。在 Wear OS 3+ 上你需要：

* 运行时权限 `BLUETOOTH_SCAN` 和 `BLUETOOTH_CONNECT`（API 31+），在旧版本上还需要 `ACCESS_FINE_LOCATION`；
* 使用 `Vibrator` / `VibratorManager` 配合 `VibrationEffect.createWaveform` 实现振动；
* 一个前台服务（类型 `connectedDevice`），以便在屏幕关闭时保持连接。

```kotlin
import android.bluetooth.*
import android.content.Context
import android.os.VibrationEffect
import android.os.Vibrator
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.UUID

object AudioBuddy {
    private fun uuid16(id: Int) = UUID.fromString("0000%04x-0000-1000-8000-00805f9b34fb".format(id))
    val SERVICE: UUID = uuid16(0xFFF0)
    val NOTIFY:  UUID = uuid16(0xFFF1)      // device -> phone
    val WRITE:   UUID = uuid16(0xFFF2)      // phone -> device
    val CCCD:    UUID = uuid16(0x2902)

    const val RC_PLAY_PAUSE = 1
    const val RC_SPEED_SET = 5

    fun encode(type: Char, payload: ByteArray): ByteArray {
        var sum = type.code
        val sb = StringBuilder().append(type)
        for (b in payload) { sb.append("%02X".format(b.toInt() and 0xFF)); sum += b.toInt() and 0xFF }
        return sb.append("%02X;".format(sum and 0xFF)).toString().toByteArray(Charsets.US_ASCII)
    }

    fun command(cmd: Int, arg: Int = 0): ByteArray =
        encode('C', ByteBuffer.allocate(3).order(ByteOrder.LITTLE_ENDIAN)
            .put(cmd.toByte()).putShort(arg.toShort()).array())

    /** Returns (type, payload) or null if damaged. */
    fun decode(msg: String): Pair<Char, ByteArray>? {
        val m = msg.filter { !it.isWhitespace() }
        if (m.length < 3 || (m.length - 1) % 2 != 0) return null
        val n = (m.length - 3) / 2
        val data = ByteArray(n) { m.substring(1 + 2 * it, 3 + 2 * it).toInt(16).toByte() }
        val sum = (m[0].code + data.sumOf { it.toInt() and 0xFF }) and 0xFF
        return if (sum == m.substring(1 + 2 * n).toInt(16)) m[0] to data else null
    }
}

data class Status(val playState: Int, val battery: Int, val speedX100: Int, val volume: Int,
                  val positionMs: Long, val durationMs: Long, val lastScore: Int?,
                  val vibMinutes: Int, val title: String) {
    companion object {
        fun parse(b: ByteArray): Status {
            val bb = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN)
            val play = bb.get().toInt() and 0xFF
            val batt = bb.get().toInt() and 0xFF
            val speed = bb.short.toInt() and 0xFFFF
            val vol = bb.short.toInt() and 0xFFFF
            val pos = bb.int.toLong() and 0xFFFFFFFFL
            val dur = bb.int.toLong() and 0xFFFFFFFFL
            val score = (bb.get().toInt() and 0xFF).takeIf { it != 255 }
            val vib = bb.get().toInt() and 0xFF
            val raw = b.copyOfRange(16, minOf(b.size, 48))
            val end = raw.indexOf(0).let { if (it < 0) raw.size else it }
            return Status(play, batt, speed, vol, pos, dur, score, vib, String(raw, 0, end, Charsets.UTF_8))
        }
    }
}

class AudioBuddyClient(private val ctx: Context) : BluetoothGattCallback() {
    private var gatt: BluetoothGatt? = null
    private val rx = StringBuilder()
    private val tx = ArrayDeque<ByteArray>()
    private var writing = false
    var onStatus: (Status) -> Unit = {}

    fun connect(device: BluetoothDevice) {          // permission checks omitted
        gatt = device.connectGatt(ctx, false, this, BluetoothDevice.TRANSPORT_LE)
    }

    override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
        if (newState == BluetoothProfile.STATE_CONNECTED) g.discoverServices()
    }

    override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
        val ch = g.getService(AudioBuddy.SERVICE).getCharacteristic(AudioBuddy.NOTIFY)
        g.setCharacteristicNotification(ch, true)
        g.writeDescriptor(ch.getDescriptor(AudioBuddy.CCCD),
            BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE)      // API 33+ signature
    }

    override fun onDescriptorWrite(g: BluetoothGatt, d: BluetoothGattDescriptor, status: Int) {
        sendRaw(AudioBuddy.encode('H', ByteArray(0)))               // hello: get V, S and the last R
    }

    override fun onCharacteristicChanged(g: BluetoothGatt, ch: BluetoothGattCharacteristic,
                                         value: ByteArray) {         // API 33+ signature
        rx.append(String(value, Charsets.US_ASCII))
        while (true) {
            val end = rx.indexOfFirst { it == ';' || it == '\n' }
            if (end < 0) break
            val msg = AudioBuddy.decode(rx.substring(0, end))
            rx.delete(0, end + 1)
            when (msg?.first) {
                'S' -> onStatus(Status.parse(msg.second))
                'A' -> vibrate(msg.second[0].toInt())
                else -> {}                                            // 'V', 'R': see the tables
            }
        }
    }

    fun send(cmd: Int, arg: Int = 0) = sendRaw(AudioBuddy.command(cmd, arg))

    // One GATT operation at a time; 20-byte pieces fit any MTU.
    private fun sendRaw(bytes: ByteArray) {
        bytes.toList().chunked(20).forEach { tx.add(it.toByteArray()) }
        pump()
    }
    private fun pump() {
        val g = gatt ?: return
        if (writing) return
        val piece = tx.removeFirstOrNull() ?: return
        val ch = g.getService(AudioBuddy.SERVICE)?.getCharacteristic(AudioBuddy.WRITE) ?: return
        writing = true
        g.writeCharacteristic(ch, piece, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT)  // API 33+
    }
    override fun onCharacteristicWrite(g: BluetoothGatt, ch: BluetoothGattCharacteristic, status: Int) {
        writing = false; pump()
    }

    private fun vibrate(kind: Int) {
        val pattern = when (kind) {
            1 -> longArrayOf(0, 400, 200, 400)
            2 -> longArrayOf(0, 150, 100, 150)
            3 -> longArrayOf(0, 800)
            else -> longArrayOf(0, 200)
        }
        ctx.getSystemService(Vibrator::class.java).vibrate(VibrationEffect.createWaveform(pattern, -1))
    }
}

// Usage: client.send(AudioBuddy.RC_SPEED_SET, 75)   // 0.75x, pitch kept
```

在低于 33 的 API 级别上，请使用旧版的 `writeDescriptor(descriptor)`、`writeCharacteristic(characteristic)` 和 `onCharacteristicChanged(gatt, characteristic)`。

### <a id="watchos--ios"></a>watchOS / iOS

使用 **CoreBluetooth**（`CBCentralManager`）。watchOS 应用（watchOS 4+）可以使用它，但有限制：只有当应用处于前台，或处于锻炼等后台会话中时，连接才会保持。若要实现可靠的、始终在线的手腕提醒，可以由 iPhone 应用保持 BLE 连接，并把提醒作为本地通知转发到手表，从而让手表振动。

* 扫描名为 `AudioBuddy` 的外设（广播数据中可能没有服务 UUID），然后发现服务 `FFF0`。
* 调用 `setNotifyValue(true, for: FFF1)`。向 `FFF2` 写入 `H48;`。
* 将通知字节拼接到 `;` 为止，然后按上文方法解码。
* 手表上的触感反馈：`WKInterfaceDevice.current().play(.notification)`。

### <a id="other-watches-garmin-tizen-zepp"></a>其他手表（Garmin、Tizen、Zepp……）

任何 SDK 提供通用 BLE 中心设备（central）功能的平台都可以使用。Garmin Connect IQ 通过 `Toybox.BluetoothLowEnergy` 并为服务 `FFF0` 注册配置文件来支持这一点。

## <a id="testing-checklist"></a>测试清单

1. 在 Chrome 中打开 `tools/ble_remote/index.html`（通过 localhost/https；桌面版 Chrome 通常也允许 `file://`），然后按 **Connect**（连接）。状态行显示 "firmware 2.0"（来自 `V` 应答）。
2. 设备上发生变化后，状态字段应在 1 s 内更新。
3. 启动一个 1 分钟的振动定时器。一分钟后出现一条 Alert（提醒）条目，手机振动（Android）。
4. 使用 nRF Connect（Android/iOS）：连接，在 `FFF1` 上启用通知，然后向 `FFF2` 写入**文本** `H48;`。随后会收到 `V…;` 和 `S…;` 通知。写入 `C054B0093;`：速度变为 0.75×。
5. 练习一个短语。*Last practice result*（最近一次练习结果）卡片会被填充。然后发送 `C100200` + 校验和：`C10020055;`（cmd 16，arg 2）。间隔模式切换，设备显示一条提示。
6. 在设备的 About（关于）界面，“app err” 统计损坏的消息数。写入 `C054B0000;`（错误的校验和）：计数器加一，除此之外没有任何变化。
