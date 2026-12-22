[English](CONTRIBUTING.md) | 简体中文

# <a id="contributing"></a>贡献指南

## <a id="workflow"></a>工作流程

1. 从 `main` 创建分支：`git switch -c feature/short-name`。
2. 进行修改。每个提交只涉及一个主题。
3. 提交前运行：
   ```powershell
   powershell -ExecutionPolicy Bypass -File tests\host\build.ps1
   powershell -ExecutionPolicy Bypass -File tests\target\compile_check.ps1
   powershell -ExecutionPolicy Bypass -File tests\target\compile_check.ps1 -Discovery
   ```
   全部必须通过，且**没有任何警告**。如果改动涉及启动代码、链接器或内存布局，还需在 Keil 中构建一次。
4. 提交信息：第一行写 `area: what changed`（领域：改了什么），然后说明原因
   （模板：`.gitmessage`，由 `tools/setup_git.ps1` 启用）。
   领域（area）取值：`audio`、`practice`、`app`、`ui`、`drv`、`bsp`、`board`、`bt`、
   `protocol`、`hw`、`docs`、`tools`、`tests`。示例：
   `practice: ignore bands above 3.8 kHz for CVSD headsets`。
5. 如果修改了用户可见的行为，请更新 `docs/user_manual.md`。如果新增或移动了模块，请更新 `docs/architecture.md`。

## <a id="code-style-c"></a>代码风格（C）

* C11，4 个空格缩进，不用制表符，LF 换行符（由 `.editorconfig` 和
  `.gitattributes` 强制执行）。
* 每行不超过约 110 个字符。
* 函数和变量使用 `snake_case`。函数名以模块名为前缀：`engine_`、`rec_`、`vt_`、`oled_`。
* 凡是不在头文件中声明的都用 `static`。文件作用域的静态变量以 `s_` 开头，常量表以 `k_` 开头。全局变量（`g_app`、`g_set`）尽量少用，并在头文件中声明。
* 不使用动态内存（`malloc`）。所有缓冲区都是静态的，这样链接器映射文件（map）就能显示完整的内存预算。
* **DMA 缓冲区只能放在 SRAM 中。** 仅由 CPU 访问的大缓冲区标记为 `AB_CCM`。
* 主循环中不得有可能超过约 20 ms 的阻塞调用（参见
  `docs/architecture.md` 中的 "Execution model"（执行模型）一节）。中断处理函数只负责复制数据和设置标志。
* 硬件访问只允许出现在 `drv/`、`bsp/`、`sys/` 和 `board/` 中。`audio/` 和 `practice/` 中的代码必须保持与硬件无关，以便能在 PC 上构建（`HOST_BUILD`）。
* 所有引脚和时钟常量都放在 `board/board.h` 中。
* 注释要说明*为什么*，寄存器相关代码要引用参考手册的章节（例如 `RM0090 28.4.4`）。
* 新算法需要在 `tests/host/test_main.c` 中添加 PC 测试。

## <a id="protocol-changes-sharedremote_protocolh"></a>协议修改（`shared/remote_protocol.h`）

* 新的远程命令和消息类型一律追加在末尾。绝不重新编号。
* 修改结构体布局就要修改 `REMOTE_PROTOCOL_VERSION`。手机和手表应用从 `V` 消息中读取该版本号。请在同一个提交中更新 `tools/ble_remote/index.html`
  和 `docs/ble_gatt.md`。
* PC 测试 `test_remote_protocol` 固定了结构体的大小和偏移量。修改它必须是有意为之，绝不能只为了让测试通过。

## <a id="bluetooth-module-drvbt_modulec"></a>蓝牙模块（`drv/bt_module.c`）

* 每个新命令或事件都要引用 AT 手册的章节
  （`docs/datasheets/FSC-BT1036_AT_command_set_r6.2.pdf`，例如 `AT 3.1.30`）。
* 手册没有承诺的行为应写入 `docs/bt_module.md` 第 7 节的检查清单，而不是悄悄写进代码。
* 将对话过程加入 `test_bt_module()`（输入模拟的模块输出行，检查输出的命令）。

## <a id="keil-project"></a>Keil 工程

`.uvprojx` 由 `tools/keil/gen_keil_project.py` 生成。添加或删除源文件后，运行该脚本，或在 µVision 中手动添加文件。需要提交
`.uvprojx`、`.uvoptx`（其中保存调试器设置，例如 ST-Link）以及
`keil/RTE/Device/`（包含 Stack_Size = 0x6000 的启动文件；若其被修改，编译检查会失败）。窗口布局文件
（`*.uvguix.*`）、`RTE/_<target>/` 以及构建输出都被 git 忽略。

## <a id="third-party-code"></a>第三方代码

引入的第三方库连同其许可证放在 `firmware/stm32/third_party/` 中。
不要修改它们，配置头文件（`ffconf.h`）除外。任何修改都要记录在
`docs/design_decisions.md` 中。
