# AGENTS.md

本文件为在此仓库工作的 AI 编码代理（以及未来的协作者）提供上下文、约定和关键实现细节。
先读 README.md 了解项目用途，再读本文件了解"怎么改、改哪里"。

## 文档同步规则

- `README.md` 与 `README.zh-CN.md` 是成对维护的项目说明文档。
- 修改任一 README 的功能说明、使用流程、构建命令、限制、章节标题或链接时，必须在同一轮修改中同步更新另一份 README。
- 两份文档应保持章节结构、示例命令和链接目标一致；英文版使用英文，中文版使用中文，不得只修改其中一份后结束任务。
- `docs/USER_GUIDE.md` 与 `docs/USER_GUIDE.zh-CN.md` 是面向普通用户、成对维护的使用指南。
- 每次修改项目时，必须评估是否影响用户使用。新增、调整或移除功能，改变安装方式、连接流程、GUI 控件名称或位置、默认设置、权限要求、平台支持、使用限制或故障处理方法时，必须在同一轮修改中同步更新两份使用指南的相关内容；不能只更新技术文档。纯内部重构等不影响用户使用的修改，无需机械更新使用指南。
- 使用指南应保持中英文章节、操作步骤和功能说明对应，采用普通用户能理解的语言，并与实际界面文字和行为一致。
- GUI 变化导致现有截图不再准确时，须同步更新 `docs/screenshots/` 中对应的中英文实际界面截图及截图来源说明；按需更新两份 README 的指南入口、预览和链接，并检查文档链接与图片引用有效。

## 项目是什么

`deskflow-bridge` 是一个把 **Deskflow**（键盘鼠标共享）和 **scrcpy 的 OTG 模式**（USB AOA HID）
桥接起来的独立 C 程序。

数据流：

```
主机键盘鼠标 → deskflow server → (TCP, Deskflow 协议) → deskflow-bridge → (USB AOA HID) → 安卓手机
```

手机在 Deskflow 里表现为一块普通的 secondary screen，鼠标滑进去即可用主机键鼠操控手机，
**不需要 adb、不需要 USB 调试**。

## 构建与运行

- CLI/GUI 版本统一来自根目录 `VERSION`，由 `cmake/Version.cmake` 配置生成 `build_version.h`。
  开发版追加 Git 提交与 tracked dirty 状态，正式版通过 `OTG_RELEASE_TAG` 校验标签与基础版本。
  修改提交/源码后重新配置 CMake 更新版本。安装 `BUILD_VERSION.txt` 供 DEB/Windows 打包默认读取，
  手动 `--version` 必须与已安装构建一致。CLI/GUI 均支持 `--version`，GUI 有双语「关于」。

```bash
# 依赖：gcc/clang (C11)、cmake、libusb-1.0（开发包）
sudo apt install build-essential cmake libusb-1.0-0-dev
# macOS（Intel / Apple Silicon）
# xcode-select --install
# brew install cmake libusb

cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
# 产物 build/deskflow-bridge

# 运行（USB 需 root 或 udev 规则）
sudo ./build/deskflow-bridge --host 127.0.0.1 --port 24800 --name android \
    --width 1080 --height 1920 -s <手机序列号>
```

CMakeLists.txt 用 `find_path`/`find_library` 直接找 libusb，**不依赖 pkg-config**。
支持 Linux 和 macOS；macOS 默认查找 `/opt/homebrew`、`/usr/local` 及 libusb opt 前缀，
自定义路径可用 `-DCMAKE_PREFIX_PATH=...`。macOS 通常不需要 sudo，也不使用 udev。

## 跨平台开发规则

- 开发新功能时必须同时评估并兼顾 **Linux、Windows、macOS** 三个平台，不能只实现当前开发环境的平台。
- 各平台应保持统一的公共接口和生命周期语义；平台差异通过 `platform/linux/`、`platform/windows/`、`platform/posix/` 或对应的条件编译隔离。
- 如果某个平台暂时无法实现，应先提供可编译的空实现、stub 或明确的占位接口，并保留后续实现所需的调用边界；不得因此破坏该平台的构建。
- 修改完成后至少验证当前平台构建，并检查另外两个平台的条件编译、源文件纳入和接口声明；能运行跨平台 CI 或对应构建时应一并验证。

共享程序源码在 `src/*.c`，POSIX 会话源码在 `platform/posix/`，Linux 专用源码与头文件在 `platform/linux/`，
Windows 后端在 `platform/windows/`，回归测试在 `tests/`，没有第三方 vendored 代码。

## 源码结构（每个文件干什么）

| 文件 | 职责 | 对应上游出处 |
|---|---|---|
| `src/main.c` | 入口、参数解析、把 deskflow 回调接到 bridge | — |
| `src/deskflow_client.c/.h` | 极简 Deskflow 客户端协议（TCP + 握手 + 消息循环） | deskflow `ProtocolTypes.h` + `PacketStreamFilter` |
| `src/aoa_hid.c/.h` | libusb 枚举/打开设备、注册 HID、发送报告 | scrcpy `usb/aoa_hid.c` + `usb/usb.c` |
| `src/bridge.c/.h` | 键鼠状态机 + HID 报告生成 | scrcpy `hid/hid_keyboard.c` + `hid/hid_mouse.c` |
| `src/keymap.c/.h` | deskflow KeyID → USB HID usage 映射 | deskflow `KeyTypes.h` |

## 关键实现细节（改代码前必读）

### 1. Deskflow 协议有 4 字节长度前缀

deskflow 的 `PacketStreamFilter` 给**每条消息**都加一个 4 字节大端长度前缀：

```
[uint32 length][payload]
```

- 发送：`send_packet(fd, payload, len)`（见 `deskflow_client.c`）。
- 接收：`recv_packet(fd, &out)` 先读长度再读 payload，一次读完整包。

**payload 内部**才是 `ProtocolTypes.h` 定义的格式：
整数大端 1/2/4 字节（`%i`/`%2i`/`%4i`），字符串是 4 字节长度前缀 + 数据（`%s`）。
这是**两层**长度前缀：外层是包帧，内层是字段里的字符串长度，别搞混。

### 2. 握手流程（客户端视角）

1. server → hello 包：`协议名(7字节) + major(2) + minor(2)`，协议名是 `Barrier` 或 `Synergy`。
2. client → hello back 包：`协议名(7) + major(2) + minor(2) + 屏幕名(%s)`，回显 server 的协议名。
3. server → `QINF` → client 回 `DINF`（x,y,w,h,warp,mx,my 各 2 字节）。
4. server → `CIAK`。
5. server → `DSOP`（`%4I` = 4 字节 count + count×4 字节）。
6. 之后是事件流，client **对每条消息回 `CNOP`**，收到 `CALV` 要**原样回显 `CALV`**。

### 3. 未知消息必须忽略，不能断连

server 会发 `SECN`（安全输入通知）、`DFTR`、`DDRG` 等，
这些对本程序无用，**忽略并回 CNOP 即可**。`handle_message` 的 default 分支已按此处理。
协议 1.8 的 `LSYN` 可以在握手时到达；兼容连续语言码和逗号分隔两种格式，记录可用语言但不猜当前布局，坏列表不影响连接。
`EICV`/`EBSY`/`EBAD` 是错误。首次 `DSOP` 前的 `EUNK` 表示服务端尚未添加此屏幕，服务端弹窗后关闭当前 TCP；各传输保留手机会话，间隔重试新握手，等待期间 GUI 可取消。已接受会话中的 `EUNK` 仍按错误处理。

### 4. AOA HID 控制请求

AOAv2 HID（无 adb、无 accessory-mode 握手，直接对已打开设备发 vendor 控制请求）：

- `ACCESSORY_REGISTER_HID` = 54（wValue=HID id，wIndex=report desc 长度）
- `ACCESSORY_UNREGISTER_HID` = 55
- `ACCESSORY_SET_HID_REPORT_DESC` = 56
- `ACCESSORY_SEND_HID_EVENT` = 57

键盘 id=1，指针 id=2（`aoa_hid.h`）。键盘和相对鼠标描述符来自 scrcpy；默认绝对指针
使用 `bridge.c` 中的 `ABSOLUTE_MOUSE_REPORT_DESC`，不能按 scrcpy 的 5 字节相对报告解码。

### 5. 键盘模型

- 修饰键（0xE0–0xE7）进报告的 **modifier 字节**，不进按键数组。
- 非修饰键（0x00–0x65）进 `keys[0x66]` 数组，报告格式 `[mod][reserved=0][6 个 key]`。
- 修饰键状态 `hid_mods` 从 `CINN` 的 mask 初始化，之后靠显式的修饰键 key 事件更新。
- `keymap.c` 按 **US 布局**把 deskflow KeyID（ASCII 或 0xEFxx）映射到 HID usage。
- `DKDL` 带有效语言码时，按 KeyID 修正常见 ASCII 符号/数字所需的 Shift/AltGr，不改真实修饰键状态或 Ctrl/Alt/GUI 快捷键。`DKUP` 优先按物理 KeyButton 释放，避免修饰键或布局变化后按键卡住。
- key repeat（`DKRP`）被忽略（HID 键盘会自动重复）。

### 6. 鼠标模型

**默认 `--mouse-mode absolute`**，通过 AOA 注册绝对坐标数位板，不是简单地把普通鼠标
的 `Input(Relative)` 改成 `Input(Absolute)`：Android 普通鼠标 mapper 只处理 REL_X/Y。

- USB/UHID 绝对指针的顶层 Application 使用 **Digitizer (0x0D/0x01)**，让 Android
  17 使用绝对坐标的 `TouchInputMapper`。不能声明相对 X/Y，否则 Android 会创建
  `CursorInputMapper` 并按加速相对位移处理光标。Android 17 实测中，绝对 Puck 即使在
  evdev 产生 `REL_WHEEL`，该 Mapper 也不向应用提供滚动；仅补回相对 X/Y 同样无效。
  UHID 非相对模式首次滚动时另建 ID=5 的标准 Mouse，原指针清除 Wheel/Pan 后保留坐标，
  独立鼠标以零 X/Y 位移发送原始 Wheel/AC Pan，交给 `CursorInputMapper`。实验模式切出时
  一并销毁，普通绝对模式随会话保留，相对模式不增加该设备。BLE（Linux/Windows）同样追加
  Report ID 5（5 字节相对鼠标，Consumer Control Application + Pointer Physical Collection 以通过
  `hid-multitouch` 并靠 `HID_QUIRK_MULTI_INPUT` 取得独立 evdev 节点），滚动时原指针清除
  Wheel/Pan 并在坐标变化时先更新位置，独立通道发送零 X/Y 位移和原始 Wheel/AC Pan；同时修复
  `pointer_header` 缺少嵌套物理集合开项导致的 HID 描述符集合栈下溢。BLE 真机 Android 17 滚动仍需
  实测确认；USB AOA 未采用此独立路径，Android 17 滚轮仍需另行验证。BLE Report Map 再改成 Consumer Control (0x0C/0x01) 并补充兼容字段，
  兼容旧版 `hid-multitouch`。
- Stylus Physical Collection 中的 **Tip Switch + In Range** 产生 `BTN_TOUCH + BTN_TOOL_PEN`，
  让 Android `TouchInputMapper::dispatchPointerStylus()` 按绝对坐标定位并支持悬停。
  默认保留 Stylus 以兼容旧系统。UHID 可选 `--mouse-mode absolute-mouse`，把该集合改为 Puck，
  `In Range` 映射为 `BTN_TOOL_MOUSE`。K20 Pro 的 Android 15 已验证只登记键盘和鼠标且绝对定位；
  旧系统仍可能用相对位移处理 Puck。BLE 固定使用 `absolute-touch`，包括显式传入 `absolute` 的旧命令。
  `src/ble_reports.h` 将键盘、兼容笔悬停的 Puck、触屏和独立滚轮鼠标（Report ID 5）合并成一份 HOGP Report Map。指针和滚轮均使用 Consumer Control Application，
  Report ID 2 后显式切回 Digitizers 页。`hid-multitouch` 会过滤通用 Digitizer 和 Generic Desktop Mouse，4.14 又会把 Touch Pad Application 的
  Puck 当作手指，丢失 `BTN_TOOL_MOUSE`、悬停和滚轮。K20 Pro 实际 BLE 复现后，用手机 `hid` 回放修复后的完整描述符，
  在所有按钮松开时记录到 `HOVER_MOVE`。Linux 6.12 虚拟机验证了三个独立节点、滚轮与触点释放。
  触屏 USB 局部 Report ID 1 替换为 4，GATT 输入值去掉 ID（7 字节），桥接和私有 IPC 保留原始 8 字节；滚轮鼠标 Report ID 5 通知值为 5 字节。
  Linux 新客户端在状态查询和接入时核对 `wheelMouse` 布局，旧服务须显式停止。手机可能需要重新发现 HID 描述符。
  两种 UHID Puck 模式仅在鼠标进入时创建独立身份的鼠标，切出在释放、结束范围后销毁鼠标。
  scrcpy 无 CREATE ACK。首次输入紧随 CREATE 会在 K20 Pro 丢失，控制 FIFO 等待 40ms 再继续保序发送。
  `absolute-touch` 额外注册单指 HID 触屏，左键按下、拖动与释放使用按轴绝对坐标的触屏报告。
  USB AOA 的两种实验模式在打开会话时注册键盘、指针和可选触屏，会话关闭时统一注销。
  切出释放按键、按钮和触点并结束悬停，光标隐藏由 Android 决定。K20 Pro 的系统日志显示，
  切屏时反复移除和添加整组 HID 会改变外接键盘配置（0x30），导致微信主界面重建。
  注册后首条报告等待 40ms 供 Android 建立输入节点。
  启动报告遇到 EP0 stall 时有限重试，libusb-win32 也可能将 stall 报为 I/O 错误。
  单独使用 AOA 时触屏点击采用手机自然方向，配置了明确 ADB 目标时可读取旋转。
- 按钮置于嵌套的 **Pointer Physical Collection** 中，让 Linux 把 Button usages 映射为
  `BTN_LEFT/RIGHT/...`，而不是 `BTN_0/...`；按钮和坐标在同一个输入设备、同一条报告中。
- 10 字节报告：`[flags][buttons][X LE16][Y LE16][padding 2][wheel i8][pan i8]`。
  flags bit0=Tip Switch，bit1=默认工具 In Range，BLE bit2=兼容模式 Stylus In Range。X/Y 逻辑范围 0..32767。
- 绝对模式默认用虚拟屏幕长边作为两轴的共同缩放基准。Android 指针配置由 `--android-profile auto|legacy-pointer|standard-pointer`
  选择，GUI 按设备保存。自动模式在有 ADB 目标时读取 `ro.build.version.sdk`，API 1～29 使用旧版 profile，
  采用逐轴缩放和 Stylus 悬停；API 30 及更高版本使用标准 profile，采用共同缩放和 Puck 悬停。没有 ADB 时使用标准 profile。
  profile 由 `src/android_compat.c` 的 API 范围表解析，后续 Android 版本可以增加独立范围和特性集合。
  BLE resume/attach 传递 profile 名称，BLE 描述符共用两种悬停工具，单个会话可以改变 profile。
  切换单个设备的选项不重注册 GATT。按键、滚轮报告携带当前位置，下一条报告可恢复丢失的一次移动。
  2026-11-24 在 Android 10 的 OPPO R17 对照验证。1080×2340 竖屏下，默认横向右端只到约 x=498，
  开启兼容选项后 USB AOA 和 Linux 仅 BLE 均到达 x≈1080、y≈2340，以手机 InputReader 坐标确认。
  新版三路描述符及实际桥接报告由 ADB `hid` 回放到 R17，验证光标和触点都在 x≈684，横向到达 x=1079。
  2026-12-01，R17 刷新描述符后建立了键盘、鼠标和触屏三路 BLE 订阅，系统识别出笔和鼠标工具，用户确认修复可用。
- enter 只发悬停（不带按键）；leave/close 先松开按键，再结束 In Range。
  `DMRM` 累积并钳位到虚拟屏幕，下一条 `DMMV` 重新给出权威位置。

**`--mouse-mode relative` 兼容模式**保留 scrcpy 的 5 字节鼠标报告：进入时
`mouse_warp()` 先撞左上边界再移动到目标；`mouse_travel()` 将超过 ±127 的位移拆分。
这只能在“相同显示尺寸、无加速的 1:1 位移”模型中保持同步，**不能保证真机准确**。
Android `CursorInputMapper` 会做速度缩放/加速；即使起点校准、尺寸一致，依然可能出现
server 到达 y=0 而手机指针还在屏幕中间的情况。AOA 本身并不限制只能相对定位。

- 滚轮 delta 以 120/格 为单位（`WHEEL_DELTA`），除以 120 后累加、凑整再发。
- 按钮映射（deskflow ButtonID → HID bit）：1=左(bit0) 2=中(bit2) 3=右(bit1) 4=bit3 5=bit4。
- `active` 标志（enter→leave 之间为真）用来丢弃窗口外的 move/wheel/button 事件。
- `--width/--height` 范围 1..32767（协议坐标按 int16 解析）；建议与手机当前方向分辨率
  一致以获得自然移动比例。绝对模式不依赖设备实际像素数相等。

## 如何验证（无需真机/真 server）

`tests/test_socket.c` 验证协议包帧、EOF、断连写入不会触发 SIGPIPE；Darwin 使用
`SO_NOSIGPIPE`，Linux 使用 `MSG_NOSIGNAL`。执行 `ctest --test-dir build --output-on-failure`。
`.github/workflows/build.yml` 覆盖 Linux、Intel macOS 和 Apple Silicon macOS 的构建与测试。

鼠标本地验证用 `/tmp/opencode/mouse-regression/` 中的临时文件（未入库）：

1. `test_mouse.c` stub AOA 层，解析实际注册的 HID 描述符，再按字段回放报告。
   相对模式施加随位移变化的速度增益；绝对模式按 Android 数位板轴范围缩放。
2. 覆盖四角、大跳跃、连续拖拽、悬停、按钮/滚轮、离开后事件、重入、不同设备分辨率、
   丢包后点击恢复、DMRM 边界反向、极限尺寸与相对兼容模式。ASan/UBSan 检查通过。
3. 修复前版本的相同加速模型复现：server y=0，手机指针 y=1050，无法继续向上。

```bash
sh /tmp/opencode/mouse-regression/run.sh
# 期望: "PASS: 2729 pointer samples ..." + 旧版 "REPRODUCED ... y=1050"
# 修复前基线固定为 0e6a97e。
```

这些是主机仿真，不代表 Android 真机兼容性已验证。绝对模式 enter 只需一条指针报告。

所有源文件应保持 `-Wall -Wextra -Werror` 干净：

```bash
for f in src/*.c; do gcc -std=c11 -Wall -Wextra -Werror -fsyntax-only -Isrc -Ibuild/generated "$f"; done
# Linux BLE 后端（需要 GLib/GIO 开发包）
for f in platform/linux/*.c; do gcc -std=c11 -Wall -Wextra -Werror -fsyntax-only -Isrc $(pkg-config --cflags gio-2.0) "$f"; done
```

## 约束与已知限制

- Windows 原生 BLE 为显式开启的实验选项 `-DBUILD_BLE_WIN=ON`，不等同 Linux
  `BUILD_BLE`；同时开启 `BUILD_GUI` 时提供 Windows GUI 连接选项。`platform/windows/ble_win.cpp` 使用 C++20/WinRT；
  `platform/windows/ble_win.h` 暴露 C ABI，桥接核心保持 C11。专用线程管理 GATT/身份核对和单条
  在途通知，64 条有界队列仅合并相邻纯移动，按钮/范围/滚轮/键盘保持屏障。
  使用 `--transport ble`、默认适配器和 `absolute-touch`。`--ble-peer MAC` 选填，省略时由同一已配对在线
  设备的键盘、鼠标、触屏和滚轮四路唯一订阅确定目标，目标在 provider 生命周期内固定。不支持 Linux 服务、隔离选项。
  GUI 以 `--gui --gui-ble-control --transport ble` 管理前台桥接，不传 Linux
  `--adapter/--ble-session`，不与 `--background` 合用；隐藏托盘保留进程，退出停止
  自己的 GATT。断开使用有界 stdin `pause`，停止 TCP、丢弃待发动作，等待在途通知与释放报告
  处理完才回 `ble-idle`；空闲保留原 provider/订阅，下次 `resume` 更新 host/port/name/尺寸。
  `src/ble_control.c` 统一校验 Linux/Windows 的发现接入参数与 Windows 暂停/恢复状态。端点和描述符固定；Windows 换址通过独立的新端点核验和旧会话释放交接。
  USB 会话可并存一个空闲 provider；GUI 退出/EOF 才停止，8 秒释放超时失败关闭并提示连续性丢失。
  不保留独立常驻服务、不触碰其他 CLI 实例。`test_ble_win_control` 测试解析，GUI 用真实
  main/bridge + fake BLE/Deskflow 验证创建次数、重复连接、更新参数、释放确认、超时及 EOF，均不访问硬件。
  身份读取在线 BluetoothLEDevice 地址及已配对状态，通知定向发送；
  失联/订阅变化清队列并断开 Deskflow，恢复先释放输入；退出释放为尽力而为。
  Windows GUI 默认使用实验性多机服务，由 ConnectionManager 创建唯一
  `--ble-win-multi-service TOKEN` 子进程，手机桥接以 `--ble-win-session TOKEN` 接入。
  `ble_win_pipe.h`/`ble_win_multi.inc` 提供同用户 ACL、进程用户核对、版本/长度/描述符校验的
  私有命名管道。共享一份 GATT，每台手机独立 worker/64条队列/epoch/通知，最多8个名额，
  包括保留的空闲会话。订阅增减仅撤销相关手机，通知再次核对实时订阅并指定该客户端。
  不可放宽原单机路径的唯一订阅门控，不可改成无目标 NotifyValueAsync。
  停止服务/退出先收完各手机释放，再结束共享进程；stdin EOF 也关闭它自己的会话。
  `ble_win_multi` 使用真实管道/进程加 fake GATT，验证身份互斥、隔离、掉线、超时和EOF；
  Qt覆盖多机发现/参数/退出，仍不代表多手机真机验收。
  多机身份查询不得阻塞发送线程：已选手机复用在线对象，新发现跳过已归属订阅；
  `ble_win_metadata.h` 约束单条在途核对、取消完成后重试和3秒配对核验有效期。
  元数据超时保留 IPC/GATT，核验过期暂停输入并尽力释放，恢复时先释放；就绪变化期间的
  在途IPC旧报告丢弃并回not-ready，不能按协议错误关闭。真实通知超时仍须失败隔离。
  WinRT 等待按会话 epoch 取消并记录操作名；断线取消不算致命超时。Cancel 不等于完成，
  旧通知真正完成/取消前不得恢复 ready 或发送新通知；5 秒仍未结束则失败退出。
  Windows 无法读取链路参数时采用状态屏障30ms、纯指针移动15ms的回退间隔；
  Windows 11 可读取时两者跟随实测协商间隔，纯移动按提交时间计时，状态屏障按完成时间计时。
  致命通知超时先关闭ready再释放/注销，日志含发送计数/队列/在线及session状态。
  Windows 11 在在线配对与四路订阅核验后按手机持有 `ThroughputOptimized` 参数请求，
  单机/多机共用，接受请求后每秒核对实际间隔；连续3秒高于15ms则释放该手机参数请求，
  退避1秒重新申请，每条物理连接最多3次重试，初始未生效与后续回退共用预算。15ms或更快保持，
  未知读数不触发重试，接口不可用/请求拒绝不循环重试；耗尽保留最后请求、键鼠和实测pacing并记录建议。
  Deskflow暂停与元数据核验不重置预算；断线/设备替换/服务销毁关闭，快速重连由独立link_generation识别。失败保留键鼠连接，
  不把请求Success当成15ms：始终按读回值/参数事件更新pacing，日志含手机地址。
  `ble_win_preference` 假时钟覆盖实测重试/退避/上限/回退/未知值及持有/重连/隔离/拒绝与异常；R17独立探针已验证45→15ms，
  关闭请求后恢复45ms，不外推正式后端完整输入或重连验收。
  nova 9 的独立原型键盘/悬停/点击/拖拽/滚轮已过，不能等同连续 Deskflow 输入、
  重连/休眠/进程重启已验收。Redmi Android14 ROM 的 LHDC 白名单超91字节导致
  配对时蓝牙崩溃，未修改手机配置。用法与限制见 `docs/WINDOWS_BLE.md`。

- Linux BLE 共享服务由 GUI 通过监督器原生启动，不依赖 Python。`platform/linux/ble_supervisor.c` 使用 Linux MGMT API 快照/切换/核对恢复，
  通过 `/usr/sbin/runuser` 降权运行自己的桥接子进程；父进程用 `platform/linux/ble_link.c` 监控 HCI。
  桥接通过继承的 Unix datagram FD（`OTG_BLE_LATENCY_FD`）传递订阅就绪
  与实测连接间隔。对每条已加密、本机为 peripheral 的已观测 LE 连接请求 7.5～15ms；
  HCI Command Status 成功不等于参数已更新，必须等待 LE Connection Update Complete。
  0x23 冲突、请求超时或实际间隔回退按 1 秒退避最多重试 3 次；失败仍保留连接并按实际间隔节流，
  重连后重新判断，不接受子进程指定 HCI 命令或句柄。
  `/run/deskflow-bridge-ble-hciN.state` 保存 root 专用、绑定适配器地址的原始快照；失败不覆盖，
  `--ble-restore --adapter hciN` 恢复，只有核对成功才删除；不要与历史 Python 隔离脚本并行。
  普通 `--transport ble` 不切换模式。手机掉线不注销 GATT：BlueZ 5.72 对 bonded peer 可能
  保留 CCC 而不调用 StopNotify，因此就绪还须 Device1 Connected/Paired。断线断开 Deskflow
  TCP、清空输入，原手机回来后重新握手；不能以重新删除配对作为正常重连方案。
  GATT 默认固定 `0x0100..0x0119`（兼容低句柄 `0x0040..0x0059`，characteristic Handle 为 value handle），含 LED 输出、
  Control Point；长读处理 offset。`test_ble_gatt.c` 使用私有 D-Bus，不访问系统蓝牙；
  常驻会话的 REPORT/POLL 为非阻塞、单请求在途（仍兼容 IPC v2），状态查询间隔 5ms。
  最多排队 64 条报告，只替换相邻纯移动；按下位置、松键、滚轮、键盘及范围变化必须保序。
  溢出/回复超时关闭 IPC 触发释放，断线清空待发输入；退出先收完在途回复再请求 DETACH。
  服务等待 socket 可读，活动期间用最多 1ms 超时驱动 BlueZ/末条移动，不得恢复每请求固定休眠。
  指针默认 15ms pacing，收到实测连接间隔后直接跟随，不再另加 60Hz 上限。
  `test_ble_supervisor.c` mock MGMT 验证恢复，`test_ble_link.c` 验证实际 HCI 确认，
  `test_ble_pointer.c` 验证坐标/状态屏障与已配对 CCC 保留重连。历史 Python 仅作回归参考。
  构建/模拟不等于真机免重配或硬件恢复验证完成，仍需用户实测确认。
  共享服务由普通用户 `--ble-service` 保持 GATT 注册，桥接通过
  `--transport ble --ble-session --ble-directed-session` 接入。独立单机隔离入口已移除。
  `platform/linux/ble_session.c` 使用私有 Unix seqpacket、双方 UID/版本/包长核对和独占会话；
  断开/EOF/5 秒无 IPC 释放输入、停广告、恢复名称，不注销 GATT。父进程在模式恢复前
  通过只读状态检查空闲；失败保留快照。固定使用 `absolute-touch` 描述符，禁止伪造 CCC。
  服务终止/BlueZ 或主机重启后不保证 CCC 连续性，不能声称任意重启已免重配。
  `test_ble_session.c` 用真实 socket/fork + fake HID 测试会话；`test_ble_gatt.c` 用私有
  D-Bus 模拟 BlueZ 管理器测试停广告但保留注册、会话复用和失败清理，不访问系统蓝牙。
  当前单组真机（AX210/BlueZ 5.72、Redmi K20 Pro Android 14）已过原生隔离、会话正常重启、
  两次手机断线重连、普通桥接子进程 SIGKILL 后自动恢复及再次接入；实际 interval 12.5～15ms。
  首次缓存迁移仍需切过一次手机蓝牙；常驻服务/BlueZ/主机重启和持键强杀未验收。
  详细证据和仍运行的服务/会话见 `docs/LINUX_BLE_HANDOVER.md` 第 7 节，勿擅自停止用户连接。

- 支持 deskflow 的 TLS；使用 `--tls` 并配置服务端 SHA-256 指纹，服务端要求客户端认证时再提供 `--tls-cert`。
  GUI 的「生成客户端证书」生成包含私钥的 PEM，回填客户端证书栏；外部服务模式同样可用。
  客户端指纹供 Deskflow 信任，绝不能覆盖服务端指纹或指纹数据库。证书生成只在空闲时可用，
  覆盖已有文件须确认，写入使用私有权限与原子替换。Windows `/MT` 桥接配合 `/MD` Qt 时，
  GUI 单独链接 `openssl:x64-windows-static-md`，不要把 `/MT` libcrypto 直接链接到 Qt GUI。
- Android 物理键盘使用 **US 布局**；桥接不自动切换 Android 布局，不转换重音字母或死键。
- 支持键盘 + 鼠标；可选 `BUILD_CLIPBOARD` 通过 ADB/scrcpy 共享纯文本，不支持游戏手柄、文件拖放、视频。
- Linux 需要 root 或 udev 规则才能访问 USB；macOS 需允许配件连接，Deskflow 需辅助功能权限。

## 当前状态 / 待办

- ✅ TLS 客户端连接、服务端 SHA-256 指纹校验及 GUI 客户端证书生成已完成。
  Linux GUI 严格构建及全部 20 项测试通过；2026-11-03 用户通过新版 Linux DEB 确认客户端证书流程可用。
- ✅ 协议握手 + 消息流 + HID 报告，mock 验证通过。
- ✅ 真机环境下已连上 deskflow server（`connected ... as "android"`）。
- ✅ 已复现相对模式加速漂移，并加入默认绝对数位板指针；主机仿真与构建通过。
- ⏳ **待真机实测**：绝对模式在用户手机上的悬停、全屏到达、拖拽、滚轮与切屏兼容性。
- 潜在后续项：游戏手柄支持、多键盘布局、udev 规则/systemd 示例。

## 代码风格约定

- 桥接核心 `src/` 保持纯 C11，无 Qt/FFmpeg/SDL 依赖。可选 `gui/` 使用 C++17、Qt 6.8+。
- 日志用 `LOG_ERR/LOG_WARN/LOG_INFO/LOG_DBG` 宏（各文件自行 `#define`，输出到 stderr）。
- 每个 `.c` 顶部注明其对应的 scrcpy/deskflow 上游出处。
- License：Apache-2.0（HID/AOA 逻辑移植自 scrcpy，同为 Apache-2.0）。

## Git 提交约定

- Git 提交消息统一使用英文。

## 可选桌面 GUI

- `BUILD_UHID=ON` 默认提供 `--transport uhid --adb-serial TARGET`（三平台），GUI Windows 新配置
  优先选择，旧 AOA/BLE 配置保留。`src/uhid.c` 复用 bridge 描述符/报告，以 scrcpy 12/13/14
  创建/发送/销毁设备，不使用 SDK 输入注入。仅显式 ADB 目标，UHID 不接受 USB serial/BLE 参数。
  `scrcpy_session` 的 control 由 UHID 或 clipboard 开启；两者与可选音频复用 server/forward。
  `clipboard.c` 单读写器处理有界64条 HID FIFO、完整消息、部分写入与LED输出；不要另开读写线程
  争用同一 socket。共享剪贴板 ACK 失败只禁用其策略，socket/背压失败终止 UHID/Deskflow。
  先 bridge close（范围结束、键盘释放、DESTROY）再 session stop（有界排空、关闭、清理）。
  启动检查 /dev/uhid 的实际打开权限且响应取消；官方无 CREATE ACK，不能把描述符已发送视为
  真机成功。GUI UHID 用 ADB 发现，目标栏必填，不回退 AOA serial。有线 UHID 插线自动连接独立 opt-in，
  通过 `adb devices -l` 识别已成功连接过且在线的 USB ADB 序列号，按 transport_id 去重，不走 libusb。
  UHID 单独注册 ID=3 的 Generic Desktop/System Control/System Wake Up（usage0x83）设备。
  每次 CINN 先发送唤醒按下/释放，再走 bridge enter 和 GUI 的 ADB 锁屏检测；注册本身不唤醒。
  BUS_VIRTUAL 键鼠在 Android 被视为内部设备，不能依靠普通 Enter/移动唤醒。只发 KEY_WAKEUP，
  不发会切换亮灭的 Power/Sleep，不使用 SDK 输入注入；关闭释放唤醒键并销毁全部UHID设备。
  2026-11-16 用户确认当前 Linux 真机 UHID 息屏切入的唤醒和自动解锁均正常，
  不外推为所有 ROM 或 Windows/macOS 验收。
  `uhid_protocol`/`uhid_cli`/Qt 为离线测试，详见 `docs/UHID.md`。
  2026-12-08，独立模拟 Deskflow＋真实新二进制验证 Android 17 API 37：Pixel 10 设置页面
  在绝对悬停和独立标准滚轮设备并存时实际滚动；K20 Pro 的滚轮节点上报纵横 REL_WHEEL，
  EventHub 为 CURSOR，InputReader 登记 VSCROLL/HSCROLL 并使用 CursorInputMapper。
  仅覆盖 Linux 主机 ADB＋UHID，不外推 AOA/BLE、其他桌面系统或 ROM。

- **所有下拉框禁止通过鼠标滚轮修改值**，无论是否获得焦点；新增下拉框也必须遵守。
  复用 `gui/main_window.cpp` 的 `NoWheelWidget<QComboBox>`（其他窗口应复用或提取同等公共实现），
  在 `wheelEvent()` 中调用 `event->ignore()`，让父级滚动区域仍可滚动；保留点击选择和键盘切换。
  修改或新增下拉框时，须在 `tests/test_window.cpp` 或对应窗口测试中覆盖有/无焦点、双向滚轮不改值及键盘切换。

- 鼠标中键 Home 与右键 Back 为独立、默认 normal 的按设备配置，CLI 分别为
  `--middle-button-action normal|home`、`--right-button-action normal|back`。
  当前 `bridge.c` 通过 HID 发送 Home 组合键，并将 Back 映射为标准鼠标侧键，无需伴侣、无障碍或ADB。
  首次鼠标按下发完整的 Meta-down / chord-down / chord-up / Meta-up，长按与重复不补发，
  组合报告不修改真实键盘状态，保留已有键与修饰键。右键 Back 使用 HID 鼠标侧键，Android 输入层
  将其映射为 `KEYCODE_BACK`。绝对指针不额外声明相对 X/Y；UHID 与 BLE 的 Android 17 滚轮使用
  上述独立 ID=5 标准相对鼠标，USB AOA 仍保留原绝对报告布局，不能混称均已真机验收。
  切出、重置、键盘屏障取消、关闭须清除映射按下标记。Windows BLE resume 同步两项映射，
  旧七字段命令将右键重置为 normal，不注销 provider。离线 fake 回归不代表真机 ROM 兼容性。
  2026-11-05 用户确认旧版系统快捷键路径使用正常；本次 Android 17 兼容报告仍需用户在 K20 Pro 上实测，
  不外推为所有ROM、macOS/Windows或BLE完整验收。
  旧版桌面的F13/F14路径保留在伴侣0.1.8作兼容，当前桌面不再发送这些导航快捷键。
  Android F13/F14 KeyCode 是 API 36 新增，旧路径不能只按新 KeyCode 判断：0.1.8 对
  KEYCODE_UNKNOWN + Linux evdev 扫描码183/184兼容 Home/Back，已知其他 KeyCode 不回退。
  Android14 真机已确认 HID 键盘能力包含 F13/F14，但 Generic.kl 对183/184的映射为注释；
  0.1.8新增旧系统回归和仅快捷键诊断日志，不记录普通键盘输入；实际返回仍需安装后验证。

- Android 伴侣应用通过 `gui/companion_app.cpp` 独立接入，只在 USB 页由用户主动安装/打开/检查。
  所有 ADB 命令固定 `-s` 目标，优先设备 `adbSerial`、否则 USB serial；先核对在线，禁止自动
  pair/connect、无目标回退、静默授予通知使用权或签名失败时卸载。`COMPANION_APK` 可选附带
  已签名 APK，安装在 GUI 可执行文件旁；桌面构建不要求 Android SDK，不自动选择 debug/unsigned。
  桌面0.1.7起发布CI在独立Linux job构建伴侣release并使用固定Actions Secrets签名/验签，
  同一APK供四个平台GUI包复用；缺签名凭据失败，不降级为debug或省略APK。PR不读取签名secrets，
  仅测试unsigned release且不分发它。GUI默认包内APK，空/失效旧配置回退，有效自选路径保留；
  包内默认不保存安装绝对路径，以兼容AppImage重挂载。安装仍必须用户主动点击。
  权限检查不是服务或 ROM 广播验收，AOA HID-only 路径不保证发出 accessory-detached。
  手机端 `USB_STATE`/connected 转换由 `UsbDisconnectMonitor` 纯 Java 状态机处理。
  0.1.3 按用户要求移除 1.5 秒去抖和定时器，广播回调内立即请求暂停；保留首次 sticky 基线、
  重复去重及服务解绑清理。重连只重新启用检测，不撤销已发暂停请求或恢复播放。
  监听所有 USB 数据连接，不限 Deskflow；不支持 BLE，短暂重新枚举也会触发暂停。
  `android_usb_disconnect` 主机测试有 JDK 才运行，不得等同覆盖安装后的真机拔线验收。
  手机端 0.1.2 用 `PlaybackPauser` 遍历所有活动媒体会话，播放/缓冲才发 pause；
  单会话读取/暂停失败继续，不能处理第一个会话后 return。日志请求成功不等于播放器确认。
  fake ADB 测试覆盖目标、错误、国际化和退出等待，详见 `docs/ANDROID_COMPANION.md`。
  0.1.4 新增实际 Deskflow 状态：`gui/companion_status_sync.cpp` 按 Session 真实状态转换，
  经已有已授权 ADB 上报固定显式广播（接收器要求发送者 DUMP 权限），不自动连接/配对或启动应用。
  优先显式 ADB 目标，仅 USB 可回退 USB serial；BLE MAC 不作 ADB 目标。每5秒续报、
  单命令2秒、单管线在途并合并最新状态；手机以单调时钟/启动次数判定15秒租约，过期未知，
  已断开只发一次也过期。CLI 暂无同步；不依赖通知使用权、不改变拔线暂停。
  0.1.5 手机增加默认关闭的连接自动播放，仅指定播放器活动会话、STATE_PAUSED + ACTION_PLAY，
  不启动播放器、不回退、不用切换键。桌面状态 v2 每次真实连接生成 UUID，play_event 仅一次，
  心跳不带播放请求；离线消耗不补播，排队超4秒丢弃。音频开启时须 RAW 头 + ALSA/AudioQueue/WASAPI
  输出就绪（audio_player_ready 原子快照，经 main 线程 audio-ready/unavailable），不等首帧 PCM。
  手机先持久化最近64个已消耗ID，再检查开关/绑定中监听服务/目标会话；失败、重绑、重启、
  手动暂停与租约续报不重试。v1只显示状态；旧APK不识别v2，需同时更新。macOS 有/无音频
  均支持自动播放，开启音频时同样等输出就绪；BLE仍须显式已有ADB。主机策略/fake ADB/ALSA null不等于真机验收。
  `companion_status` fake ADB 和 Java 状态策略回归不等于真机广播投递验收。

- GUI 的「复制手机截图」由 `gui/phone_screenshot.cpp` 对点击时的明确目标执行 `adb -s TARGET exec-out screencap -p`。单次操作，不经 Deskflow 文本协议；标准输出保留原始 PNG，验证/解码成功后才写 GUI 主机系统剪贴板。托盘按设备选择，退出取消，不自动配对/连接 ADB。
- 文本剪贴板共享用 `--clipboard` / `-DBUILD_CLIPBOARD=ON` 独立开启，默认关闭、按设备保存。
  Android 0.1.6 / GUI「文件与分享」是独立通道，不是图片剪贴板：`TransferProvider` 以 DUMP
  保护读写且不授予 URI 权限；`ShareActivity` 仅用户确认后读取分享 content URI，文本暂存为
  UTF-8 文件。`gui/companion_transfer.cpp` 固定 `adb -s`，仅 USB 回退 USB serial，BLE 需显式
  ADB。`am get-current-user` 解析数字用户，content CLI 不支持 `--user current`。
  v1上传含长度/EOF/SHA-256；64KiB分块、约256KiB背压，手机私有暂存32个/2GiB、单文件1GiB。
  上传须用 `adb shell -T base64 -d | content write`（管道在手机执行），完整v1流分块Base64编码，
  保留最多2字节跨块余数，仅末尾补padding；三平台共用，进度/哈希按原始文件计算。
  Windows adb shell 的stdin文本模式会把0x1A当EOF并转换CRLF，`-T`不能解决本机转换；
  由 shell v2 独立传 stdin EOF 并等待远端退出；
  不用无法半关闭 stdin 的 raw `exec-in`（真机复现退出0但无回执）。手机回执确认前进度最多99%。
  手机上传回执确认提交，电脑接收临时文件校验后不覆盖改名，再清手机 outbox 并重读列表确认；
  content delete 无成功计数且错误可能退出0，不得只信退出码。手机另存走 SAF，接收不自动打开。
  主动刷新/接收、不后台轮询、不自动连接/安装/授权/启动界面、不改剪贴板或桥接；取消只处理
  自己子进程，退出等待其结束。`android_transfer`/`companion_transfer`/窗口测试均离线，非真机验收。
  细节和信任边界见 `docs/FILE_SHARING.md`。
  `src/deskflow_client.c` 实现主剪贴板 CCLP/DCLP 分块、所有权、活动时离开上传/后台立即上传，
  服从 CLPS/CLSZ；不直接读 GUI 本机剪贴板，外部 Deskflow server/CLI 沿用同一协议。
  `src/clipboard.c` 是独立协议实现，负责 UTF-8/大小校验和非阻塞 scrcpy 控制通道。
  `platform/posix/scrcpy_session.c` / Windows 对应实现负责 ADB/server/forward 和音频、控制 socket 的
  共享生命周期；`audio_player.c` 仅负责平台音频播放。音频与剪贴板复用一个 ADB/server/forward，按音频、控制顺序
  连接独立 socket，先读首 socket dummy，再接控制；不等待音频头来接控制。
  纯剪贴板无音频后端依赖，POSIX 会话复用于 macOS 音频和剪贴板。
  macOS `platform/macos/audio_player.c` 用 AudioToolbox AudioQueue 的 C 接口播放 RAW PCM，
  100ms 有界环形缓冲、3个10ms输出缓冲，欠载补静音；满缓冲等候可取消且1秒超时。
  RAW头+输出初始化即ready，不等首帧；停止先唤醒工作线程，再同步Dispose以结束回调。
  `full`和两种macOS发布架构启用音频，手动构建仍默认关闭；`test_audio_macos`用SDK类型和
  fake AudioQueue/socketpair验证，不访问声卡。模拟与构建不等同Android/耳机切换真机验收。
  显式无线 ADB `host:port` / `[IPv6]:port` 由 `src/adb_target.c` 共享启动策略先查状态，
  未在线时执行一次 `adb connect` 并核对 `get-state=device` 后才 push；平台子进程命令均有界。
  不自动 pair、不回退 USB、不 disconnect/kill-server；USB/mDNS 序列号不走自动连接。
  音频成功启动后的断开，先对同一 ADB 目标执行 `shell cmd media_session dispatch pause`，
  最多等待2秒再继续清理；只暂停，不使用 play-pause 切换。该路径由 MediaSessionService
  分发，不依赖 SDK 注入的 INJECT_EVENTS 权限；命令返回成功不等于播放器已确认暂停。
  纯音频不创建 control socket；辅助 server 使用 `power_on=false`，避免自动 SDK 电源键注入。
  不要恢复 `adb shell input` 或 scrcpy INJECT_KEYCODE 作为暂停路径；它们仍受手机安全调试开关限制。
  HID 前以 SET_CLIPBOARD ACK 做键盘屏障，最多64条/2秒；失败松开键盘但保留指针与键鼠连接，
  切出不向下次切屏重放。后台手机复制可能覆盖当前共享剪贴板；不记录正文。
  Windows 空闲 provider 的附加功能参数固定，修改前显式停止服务，不能擅自注销 GATT。
  `clipboard_protocol/clipboard_bridge/clipboard_auxiliary` 与 Qt 用 fake socket/ADB/AOA 验证，
  不访问硬件，不代表 Android ROM、Windows/macOS 真机兼容性已验收。详见 `docs/CLIPBOARD.md`。

- Linux BLE 正式接入在同一 `deskflow-bridge` 中分为 `--ble-service` 常驻进程与
  `--transport ble --ble-session` 桥接会话。`--ble-peer MAC` 选填，省略时仅当四路订阅都可
  关联到同一个唯一在线、已配对的设备才记录其身份。Linux 用只读 HCI 链路快照区分 LE 和
  BR/EDR，并核对本机的 peripheral 角色。经典蓝牙共存时须由 BlueZ `AcquireNotify` 核对
  四路订阅的设备和 bearer。用 `NotSupported` 回退到 `StartNotify` 保持已有订阅连续性。
  本地 IPC 仍为 v2，空 `SELECT_PEER` 由新版服务支持，服务生命周期内固定目标。迁移必须显式停止
  旧服务，不得擅自杀掉正在使用的连接。`--ble-status` 只读，`--ble-stop-service` 仅同 UID
  且空闲/清理成功时停止（会注销 GATT，丢失 CCC 连续性）。GATT 方法仅允许 BlueZ 调用，
  键鼠 Value 信号定向发送给 BlueZ。多条 LE 链路、链路不可核对，或经典蓝牙在线但订阅无法
  归属时关闭输入。
  GUI 蓝牙模式不扫描 ADB/USB，不使用 USB 自动连接；后台启动/复用普通用户服务，退出保留服务。
  共享 Linux 服务启动须确认全适配器断连影响，再用 `/usr/bin/pkexec` 认证；监督器识别
  PKEXEC_UID/SUDO_UID，继承桥接 stdin，实现取消/EOF 优雅恢复；GUI 不强杀特权恢复进程。
  DEB 根据 BUILD_FEATURES.json 添加运行依赖和可选用户 systemd 单元，但安装不自动启动服务。
  GUI/新身份门控的离线通过不代表提权、缓存迁移、系统重启或完整真机输入验收完成。
  身份比较必须读取在线 Device1 的 `Address`，不能把身份 MAC 拼成固定 D-Bus 路径：
  BlueZ 解析隐私地址后可能保留原 `dev_随机地址` 路径。授权仍要求该在线对象本身 Paired；
  另一个同 Address、离线且已配对的对象不能替它提供授权。GATT device 选项核对当前已认证
  在线对象路径，多连接继续关闭输入。服务日志的 `BLE waiting:` 会区分身份、配对和订阅等待。
  旧版 AOSP HID Host 会将 CCCD 查找用的特征句柄截成 8 位。Linux `--ble-legacy-handles` 使用
  `0x0040..0x0059`，默认布局为 `0x0100..0x0119`。常驻服务和桥接会话须使用相同布局，IPC v2
  用新的触屏接入操作核对兼容模式，保留旧版状态查询与显式停止。GUI 在「设置 → 共享服务…」的「蓝牙服务」中
  统一设置适配器、低句柄布局，切换前显式停止空闲服务。连接方式和手机地址按设备保存。
  共享服务在启动时统一使用仅 BLE 模式。2026-11-24，OPPO R17 在 BlueZ 5.72、低句柄
  与仅 BLE 模式组合下，已由用户确认键盘和鼠标工作正常。

- `-DBUILD_GUI=ON` 启用 Qt Widgets 桌面端；默认 OFF 保留纯 C 构建。GUI 支持 Linux、macOS、Windows。
- `gui/main_window.cpp` 管理界面、ADB 异步查询和 QSettings；`device_info.cpp` 解析设备/尺寸/方向并生成布局。
- GUI 的可选 AOA、USB＋UHID 自动连接默认分别关闭；成功 Connected 后按传输类型和对应序列号保存独立配置。以下为 AOA 检测：
  `usb_auto_connect.cpp` 优先启动桥接 `--usb-watch`（`src/usb_scan.c`），运行时检查 libusb
  hotplug 能力并注册回调；不支持、启动超时、监听错误/退出时回退到每 2 秒异步 `--usb-scan`。
  事件模式只在启动、热插拔、就绪/配置变化时扫描，合并通知并有限次重试权限就绪，不做周期枚举。
  不依赖 ADB、不注册 HID。按 bus/address 记录本次插入是否已尝试，失败/手动断开不重试，拔插后重置；
  拔出事件立即重置该地址并丢弃旧扫描结果，防止快速同地址重插与扫描竞态。
  不可读序列号不等于拔出。多设备 GUI 逐台接入已启用自动连接的已知手机；USB 快照或配置中的
  重复序列号不自动选择。`UsbAutoConnect` 默认仍为单候选策略，GUI 显式开启多设备调度。桥接 `usb-ready` 携带
  `usb-id`，避免独占 USB 驱动下手动断开立即重连；退出禁用检测并清理扫描子进程。
  `test_usb_auto_connect.cpp` 和 `test_window.cpp` 覆盖策略、无 ADB、托盘自动连接及配置恢复。
- GUI 提供系统托盘：关闭窗口只隐藏并保留连接，菜单可恢复窗口、断开或退出；无托盘时关闭仍退出。
  退出沿用 Session 异步停止流程，Idle 后发出 `MainWindow::exitReady`，由入口退出应用；
  `quitOnLastWindowClosed` 关闭以支持后台运行。托盘菜单与状态提示支持实时语言切换。
  `test_window.cpp` 模拟托盘可用/不可用，覆盖隐藏、恢复、断开及连接中优雅退出。
  托盘与窗口统一使用嵌入 Qt 资源的 `packaging/deskflow-bridge.svg`，DEB 与 AppImage 桌面入口也使用此图。
- 多设备 GUI：`gui/connection_manager.cpp` 管理按稳定 ID 保存的独立 `Session`，由
  `gui/deskflow_server.cpp` 管理唯一共享 Deskflow；子会话以 external-server 模式启动桥接，
  单设备断开/失败不得停止其他桥接。最后一个会话完成释放后停止自建服务；退出等待全部会话
  和 Windows provider 结束。共享服务失败终止其所有会话；绝不接管外部 Deskflow。
  单设备 `Session` 仍支持独立管理 server，以复用相同生命周期测试。
  GUI 左侧是设备列表，右侧是所选设备的配置。「设置 → 共享服务…」打开独立的非模态窗口，关闭它后服务继续运行。
  所有屏幕位置由 Deskflow 管理，输入参数按设备隔离，日志可筛选。
  活动会话期间可新增设备、移除空闲且未保留 Windows BLE provider 的设备，或编辑其他空闲设备的尺寸和连接身份。
  列表至少保留一台设备。修改共享服务设置前须结束所有活动会话。
  连接方式在添加或发现时确定。AOA 与 UHID 可作为两条配置复用屏幕名，同名屏幕的连接和插线自动连接互斥。
  UHID 独立保存 USB ADB 序列号、无线目标与手动接入选择。USB 自动连接固定使用保存的 USB 目标，保留手动选择。
  UHID 首次经 USB ADB 到达 Deskflow Connected 后锁定该配置的序列号。旧配置仅在存在对应的成功 USB UHID 记录时迁移为只读。
  AOA/UHID 的「添加设备」窗口负责刷新、选择目标和首次连接。等待或失败时保留窗口供重试，取消只停止该窗口发起的会话。
  首次 Deskflow Connected 后才加入设备列表和保存。蓝牙仍由共享服务发现，首次接入 Deskflow 后保存配置。
  多 USB 可与 BLE 共存。Linux 和 Windows BLE 服务默认使用共享多设备 provider 模式。
  Linux 多机 BLE 使用 `ATTACH_TOUCH_DIRECTED` 接入，软件上限 8 台。
  GUI Linux 默认有空位就启动一个 `ATTACH_TOUCH_DISCOVERY` 监听会话，通过真实的四路订阅认领配对手机。
  每个会话保留唯一身份和屏幕名。`ble_directed.inc` 仅经当前已核验的 BlueZ 实例、在线已配对的 LE 对象和
  该连接的四条通知 FD 发送。不能将未重建的 FD 当作已恢复的 CCC，不能回退全局 Value 广播。
  隔离由共享服务监督器持有。GUI 共用一次启动确认和管理员认证，通过启动管道取消尚未接入的服务。
  状态需 `directed`、`bleOnly` 与 `wheelMouse`，GUI 匿名发现还需 `discovery`。全部断开包含发现会话，最后一个会话退出时恢复。使用方法见两份用户指南第 9 节。
  「停止蓝牙服务」可以在发现或连接期间使用。先结束本窗口的蓝牙会话，保留 USB 和 ADB＋UHID 会话。Linux 只停止空闲常驻服务，等待 IPC socket 与恢复快照消失。Windows 停止本窗口的 GATT provider，包括空闲时保留的实例。
  私有 D-Bus、真实 seqpacket 和 fake GUI 子进程测试不访问系统蓝牙。此前手动仅 BLE 已验证两台真机接入，GUI 自动切换待真机验收。
- `gui/session.cpp` 只管理自己创建的 Deskflow 和桥接进程。自动启动默认关闭。开启时直接使用用户从 Deskflow 导出的服务端配置文件，借助独立的启动设置监听回环地址并同步 TLS 配置。
  外部服务模式不更改或终止已有 Deskflow。根据 `--help` 区分现代 `deskflow-core server --settings` 与传统 server 参数。
- `src/main.c --gui` 在 stdout 输出 JSON 行 `usb-ready` / `connected` / `disconnected`；日志仍走 stderr。
  stdin 任意字节或 EOF 请求优雅退出，Windows 使用 PeekNamedPipe，Unix 使用 poll。
- `connected` 由首次完整 DSOP 接受触发，而不是 TCP connect/hello 返回；取消检查覆盖消息循环和部分包读取。
- `scripts/fetch_adb.py` 下载固定 ADB 36.0.2，核验 SHA-256，只保留 adb、Windows DLL 与 notices。
  `ADB_BUNDLE_DIR` 是提取后的 platform-tools 目录；不提供时开发版使用系统 ADB。
- 发布包提供 Qt 动态库、桥接与 ADB，不包含 Deskflow。`qt_deploy_runtime_dependencies` 同时检查桥接依赖。
  Linux 通过 `qt_import_plugins` 显式纳入构建所用 Qt 的 GTK/桌面门户主题插件（目标存在时），
  由 Qt 自动选择，不全局强制 `gtk3`、不修改 `QT_PLUGIN_PATH/QT_STYLE_OVERRIDE`。
  DEB 含 GTK 插件时仅 Recommends GTK 3，缺少插件/可选运行库保留默认外观；不跨 Qt 版本混用系统插件。
- Qt 测试：`tests/test_gui.cpp` + `test_peer.cpp` 测试模拟子进程生命周期；`test_window.cpp` 测试模拟 ADB 完整识别。
  `OTG_TEST_SCREENSHOT=/path/image.png ctest ...` 可保存窗口截图（测试设备为模拟数据）。
