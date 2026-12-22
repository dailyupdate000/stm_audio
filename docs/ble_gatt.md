English | [简体中文](ble_gatt.zh-CN.md)

# BLE remote: guide for smartwatch and phone app developers

With Audio Buddy's BLE remote, a smartwatch or phone app can:

* control playback;
* read the player state;
* receive alerts (vibration timer, practice result, low battery);
* receive the **detailed practice result** (timeline, wrong parts, melody curves).

Since firmware 2.0 the Bluetooth module is the Feasycom FSC-BT1036C (no
Wi-Fi, see [`bt_module.md`](bt_module.md)). Its BLE side offers one fixed
"transparent" service: two characteristics that carry bytes in each
direction. Audio Buddy sends short **text messages** over them. This is
protocol **v3**. The authoritative definitions are in
[`shared/remote_protocol.h`](../shared/remote_protocol.h).

A ready-made client is included: `tools/ble_remote/index.html`, a
single-file Web Bluetooth page that works offline in Chrome or Edge. Use it
as the reference implementation and test tool.

## Connection

| Item | Value |
|---|---|
| Device name | `AudioBuddy` (setting `bt_name`). Scan by name: whether the module's advertising data lists the service UUID depends on its firmware |
| Service | `0000FFF0-0000-1000-8000-00805F9B34FB` (16-bit `FFF0`) |
| Write (phone → device) | `FFF2`, Write and Write Without Response |
| Notify (device → phone) | `FFF1`, Notify. Enable notifications (CCCD) after connecting |
| Connections | one phone or watch at a time |
| Security | none required (no bonding) |
| MTU | any. Messages are split and joined by the protocol, so no MTU request is needed. A larger MTU (Android `requestMtu(247)`) only makes long messages arrive faster |

## Messages

Every message is one line of ASCII text:

```
<type letter><payload, 2 hex digits per byte><checksum, 2 hex digits>;
```

* **type**: one capital letter (table below).
* **payload**: the bytes of a packed little-endian C struct, as hex.
  Upper or lower case is accepted.
* **checksum** = (ASCII code of the type letter + sum of all payload bytes) & 0xFF.
* **`;`** ends the message. A line break (`\n`) is accepted as the end too,
  which is handy when typing messages by hand in nRF Connect. The device
  always sends `;`.
* Spaces and `\r` are ignored. A message with a bad checksum or bad hex is
  dropped, and the device counts it (About screen, "app err").

A message may be **split** over several BLE writes or notifications, and
one notification may hold the end of one message and the start of the next.
Collect characters in a buffer, and cut at each `;`.

Example: set the speed to 0.75× (`RC_SPEED_SET` = 5, arg = 75 = `0x004B`):
payload `05 4B 00`. Checksum = `0x43` ('C') + 5 + 0x4B + 0 = `0x93`. Message
`C054B0093;`.

| Type | Direction | Payload | When |
|---|---|---|---|
| `C` | phone → device | `link_remote_cmd`, 3 bytes | a button in the app |
| `H` | phone → device | none (`H48;`) | right after connecting: "hello" |
| `V` | device → phone | 3 bytes: protocol version (3), firmware major, firmware minor | answer to `H` |
| `S` | device → phone | `link_status`, 48 bytes | answer to `H`, on change, every second while playing |
| `A` | device → phone | `link_alert`, 36 bytes | timer, practice result, low battery, track end |
| `R` | device → phone | `link_result`, 158 bytes | after each practice attempt, and the last one after `H` |

An app should send `H` after enabling notifications. If the `V` reply has a
protocol number other than 3, tell the user to update the app or the device.

All multi-byte fields are **little endian**, and the structs are **packed**
(no padding).

**Versions.**
* Protocol v1/v2 (firmware 1.x) used the ESP32 with a custom 128-bit service
  and one characteristic per struct.
* v3 keeps the same structs and command numbers and changes only the
  transport. Porting a v2 client means replacing "read/notify characteristic
  X" with "receive message X", and "write Control" with "send `C`".

### `C` command: `struct link_remote_cmd` (3 bytes, phone → device)

| Offset | Type | Field |
|---|---|---|
| 0 | u8 | `cmd` (see the table below) |
| 1 | i16 | `arg` (0 if unused). A 1-byte payload with only `cmd` is also accepted. |

| cmd | Name | arg |
|---|---|---|
| 1 | `RC_PLAY_PAUSE` | – |
| 2 | `RC_STOP` | – |
| 3 | `RC_NEXT` | – (next phrase/file) |
| 4 | `RC_PREV` | – |
| 5 | `RC_SPEED_SET` | speed × 100, 50..200 (pitch is kept) |
| 6 | `RC_SPEED_UP` | – (+0.05×) |
| 7 | `RC_SPEED_DOWN` | – (−0.05×) |
| 8 | `RC_VOLUME_SET` | 0..100 % |
| 9 | `RC_AB_REPEAT` | – (set A → set B → clear) |
| 10 | `RC_PRACTICE` | – start/stop shadowing practice on the current phrase |
| 11 | `RC_RECORD` | – start/stop free recording |
| 12 | `RC_VIB_TIMER` | minutes between vibrations, 0 = off |
| 13 | `RC_SEEK_REL` | seconds, signed |
| 14 | `RC_REPLAY_ERROR` | – replay the next segment marked as incorrect |
| 15 | `RC_BOOKMARK` | – save a bookmark at the current position |
| 16 | `RC_GAP_MODE` | 0 off, 1 on, 2 (or any other value) toggle |
| 17 | `RC_REVIEW` | – practise the most urgent phrase of the review list |
| 18 | `RC_PITCH_VIEW` | – on the practice result: switch the device display words ↔ melody |

Unknown `cmd` values are ignored.

### `S` status: `struct link_status` (48 bytes, device → phone)

The device sends it when something changes, about once per second while
playing, and after every `H`.

| Offset | Type | Field | Notes |
|---|---|---|---|
| 0 | u8 | `play_state` | 0 stopped, 1 playing, 2 paused, 3 recording, 4 practice |
| 1 | u8 | `battery_pct` | 0..100 |
| 2 | u16 | `speed_x100` | 50..200 |
| 4 | u16 | `volume_pct` | 0..100 |
| 6 | u32 | `position_ms` | |
| 10 | u32 | `duration_ms` | 0 if unknown |
| 14 | u8 | `last_score` | practice score 0..100, 255 = none yet |
| 15 | u8 | `vib_timer_min` | 0 = off |
| 16 | char[32] | `title` | UTF-8, NUL-terminated if shorter than 32 |

### `A` alert: `struct link_alert` (36 bytes, device → phone)

| Offset | Type | Field | Notes |
|---|---|---|---|
| 0 | u8 | `kind` | 1 timer, 2 practice result, 3 low battery, 4 track end |
| 1 | u8 | `pattern` | vibration pattern id (same ids as the device's motor) |
| 2 | u16 | `value` | e.g. score (kind 2) or minutes (kind 1) |
| 4 | char[32] | `text` | short UTF-8 message for the watch screen |

### `R` result: `struct link_result` (158 bytes, device → phone)

Sent after every practice attempt. The device keeps the last one and sends
it again after `H`, so an app that connects later still gets it. Picture of a client:
[phone_result.svg](images/phone_result.svg).

| Offset | Type | Field | Notes |
|---|---|---|---|
| 0 | u8 | `status` | 0 ok, 1 no voice heard, 2 no speech in the original. Other fields are only valid when 0 |
| 1 | u8 | `score` | word (sound) score 0..100 |
| 2 | u8 | `n_seg` | number of valid entries in `seg[]`, 0..8 |
| 3 | u8 | `pitch_score` | melody score 0..100, **255 = not measured** (switched off or too little voiced speech) |
| 4 | i8 | `end_ref` | sentence ending of the original: −1 falls, 0 flat, +1 rises |
| 5 | i8 | `end_user` | the same for the user |
| 6 | u16 | `user_speed_x100` | how fast the user spoke compared with the original, ×100 (85 = slower) |
| 8 | u32 | `phrase_start_ms` | position of the phrase in the file |
| 12 | u16 | `phrase_len_ms` | |
| 14 | u8[32] | `timeline` | 64 cells over the original phrase, 4 bits each, **low nibble first**: 0 right, 1 wrong, 2 missing, 3 extra, 4 pause |
| 46 | 8 × 6 bytes | `seg[8]` | wrong parts: u16 `ref_start_ms`, u16 `ref_end_ms` (from the phrase start), u8 `kind` (1 wrong, 2 missing, 3 extra), u8 `severity` (1 light … 3 strong) |
| 94 | i8[32] | `melody_ref` | melody of the original in **half-semitones** relative to the speaker's median pitch; −128 = unvoiced |
| 126 | i8[32] | `melody_user` | the same for the user, over the same 32 time points (already aligned to the original) |

Decoding the timeline cell *b*: `(timeline[b >> 1] >> ((b & 1) * 4)) & 15`.

To draw the melody, plot both arrays against the same x axis; ±24 (±12
semitones) is a good y range. The two curves are directly comparable even for
a man copying a woman, because each is relative to its own speaker.

A watch app should vibrate when it receives an alert. Suggested patterns
(on/off in ms), the same ones the web remote uses:

| kind | Pattern |
|---|---|
| 1 timer | 400 on, 200 off, 400 on |
| 2 practice | 150, 100, 150 |
| 3 low battery | 800 |
| 4 track end | 200 |

## Platform notes

### Message codec (any language)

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

### Wear OS (Android)

Use the standard Android BLE APIs (`BluetoothLeScanner`, `BluetoothGatt`).
On Wear OS 3+ you need:

* the runtime permissions `BLUETOOTH_SCAN` and `BLUETOOTH_CONNECT` (API 31+),
  plus `ACCESS_FINE_LOCATION` on older versions;
* `Vibrator` / `VibratorManager` with `VibrationEffect.createWaveform` for vibration;
* a foreground service (type `connectedDevice`), to keep the link alive
  while the screen is off.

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

On API levels below 33, use the older `writeDescriptor(descriptor)`,
`writeCharacteristic(characteristic)` and
`onCharacteristicChanged(gatt, characteristic)` variants.

### watchOS / iOS

Use **CoreBluetooth** (`CBCentralManager`). It is available to watchOS apps
(watchOS 4+), with limits: the connection is kept only while the app is in
the foreground, or in a background session such as a workout. For a reliable
always-on wrist alert, an iPhone app can hold the BLE connection and forward
alerts to the watch as local notifications, which vibrate the watch.

* Scan for peripherals named `AudioBuddy` (the service UUID may be missing
  from the advertising data), then discover service `FFF0`.
* Call `setNotifyValue(true, for: FFF1)`. Write `H48;` to `FFF2`.
* Join notification bytes until `;`, then decode as above.
* Haptics on the watch: `WKInterfaceDevice.current().play(.notification)`.

### Other watches (Garmin, Tizen, Zepp...)

Any platform whose SDK exposes a generic BLE central works. Garmin Connect IQ
supports this through `Toybox.BluetoothLowEnergy` with a registered profile
for service `FFF0`.

## Testing checklist

1. Open `tools/ble_remote/index.html` in Chrome (from localhost/https; desktop
   Chrome usually also allows `file://`) and press **Connect**. The status
   line shows "firmware 2.0" (from the `V` reply).
2. Status fields should update within 1 s of a change on the device.
3. Start a 1-minute vibration timer. After a minute an Alert entry appears,
   and the phone vibrates (Android).
4. With nRF Connect (Android/iOS): connect, enable notifications on `FFF1`,
   and write the **text** `H48;` to `FFF2`. Notifications with `V…;` and
   `S…;` follow. Write `C054B0093;`: the speed becomes 0.75×.
5. Practise a phrase. The *Last practice result* card fills in. Then send
   `C100200` + checksum: `C10020055;` (cmd 16, arg 2). Gap mode toggles and
   the device shows a toast.
6. On the device's About screen, "app err" counts damaged messages. Write
   `C054B0000;` (wrong checksum): the counter goes up by one and nothing else happens.
