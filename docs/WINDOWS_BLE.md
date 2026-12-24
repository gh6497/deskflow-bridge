# Windows BLE CLI / GUI（实验性）

Windows 原生 GATT Server 向手机提供键盘、绝对鼠标（Puck）、单指触屏和独立滚轮鼠标（Report ID 5）。BLE 统一使用 `absolute-touch`，左键点击和拖动经触屏发送，悬停/按钮走绝对鼠标，纵横滚动经独立 5 字节相对鼠标报告发送（原指针清除 Wheel/Pan）以兼容 Android 17。
如果能点击而松开左键就不能移动，请使用修复了鼠标悬停的新版服务，并从手机重新连接。旧版 Touch Pad 描述在部分 Android 内核上会被识别为手指。配对缓存的更新步骤见[用户指南](USER_GUIDE.zh-CN.md#bluetooth)。
不需要手机 App、ADB 或 USB 调试。此后端接入现有 Deskflow 协议与 bridge 状态机，
不是把终端输入字符转发到手机；支持 GUI 管理的桥接进程，但不支持 Linux 常驻服务或蓝牙隔离选项。

独立原型的 nova 9 手动测试已通过，见
[`experiments/windows-ble-hid/README.md`](../experiments/windows-ble-hid/README.md)。
正式桥接路径的连续输入、延迟、重连和持键退出仍需另行真机验收。

## 构建

需要 VS2022 C++ Build Tools、Windows SDK（C++/WinRT）、CMake 和静态 libusb。
只有 WinRT 适配器使用 C++20 协程，桥接核心仍为 C11，GUI 仍为 C++17。
默认不编译此实验后端；现有 USB 构建不受影响。

```powershell
vcpkg install libusb:x64-windows-static
cmake -S . -B build-win-ble -A x64 -DBUILD_GUI=OFF -DBUILD_BLE_WIN=ON `
  -DCMAKE_TOOLCHAIN_FILE=C:/path/to/vcpkg/scripts/buildsystems/vcpkg.cmake `
  -DVCPKG_TARGET_TRIPLET=x64-windows-static
cmake --build build-win-ble --config Release --parallel
ctest --test-dir build-win-ble -C Release --output-on-failure
```

产物：`build-win-ble/Release/deskflow-bridge.exe`。
Windows CI 也编译此 CLI 后端并执行不访问蓝牙的回归测试。
`BUILD_FEATURES.json` 的 `windowsBleCli` 为兼容保留的特性标记，也适用于 GUI 的 Windows 后端；
原有 `ble` 仍指 Linux 常驻后端。

### GUI 构建与使用

安装 Qt 6.8+ 后，在上述配置中改用 `-DBUILD_GUI=ON`，并通过 `-DCMAKE_PREFIX_PATH`
指定 Qt 前缀。启动 `build-win-ble/Release/deskflow-bridge-gui.exe`，打开「设置 → 共享服务…」，点击「启动蓝牙服务」，再从手机蓝牙设置配对或连接电脑。自动发现的设备配置中，连接方式固定为低功耗蓝牙。屏幕布局在 Deskflow 中设置。GUI 可直接使用已有服务，也可使用从 Deskflow 导出的服务端配置自动启动本机服务。蓝牙模式不调用 ADB、不自动连接 USB。

GUI 使用 `--gui --gui-ble-control --gui-ble-auto --transport ble` 前台子进程。蓝牙身份由 provider 自动发现，GUI 根据身份选择或创建设备配置。子进程不接收 `--adapter`、
`--ble-session`、隔离/提权或 `--background` 参数。等待配对无固定超时，可随时点「断开」取消；
身份/订阅就绪并完成 Deskflow DSOP 后才显示已连接，手机掉线时显示等待重连。
「断开」通过 stdin 发 `pause`：先关闭 Deskflow TCP，再丢弃未发动作，把键盘、按钮与范围
释放排在已有在途通知后面。确认队列/在途通知处理完（或手机已失联）才回 `ble-idle`，GUI 才恢复空闲。
同一 GATT provider、特征和订阅一直保留；空闲时不重连 Deskflow、不接受新输入。
发现手机后，GUI 在 `attach` 和 `resume` 中传递相同的服务器、屏幕名、尺寸、按键映射、侧滑距离、移动倍率和 Android profile 设置。
`attach` 和 `resume` 会传递 Android profile 名称，例如 `auto`、`legacy-pointer` 或 `standard-pointer`。复用现有进程和 HID 注册。协议有长度、状态与数值校验，
只通过 GUI 私有的子进程 stdin 使用，不能改变目标手机或 HID 描述符。普通 `--gui` 仍为任意字节停止。
释放/控制超时（8 秒）会失败关闭自己的 provider，日志明确提示 GATT 连续性丢失，不假报成功保留。
释放是尽力而为，手机失联或驱动错误时不能保证送达。

关闭主窗口隐藏到托盘时桥接继续运行（无托盘时关闭仍退出）。在「设置 → 共享服务…」点击「停止蓝牙服务」或直接退出 GUI 会
停止 GUI 自己的 provider 并注销 GATT，stdin EOF/父 GUI 崩溃也会退出，避免孤儿进程。
GUI 退出后不保留 Linux 风格的独立常驻服务，也不停止其他 CLI/原型进程。
目标身份在 provider 生命周期中固定，换手机或桥接程序须先显式停止旧服务，不能静默重建。
临时切到 USB 不停止空闲的 Windows provider，但退出 GUI 时会一并停止。
进程重启可能触发 Android 缓存恢复，不能承诺免重配；开始前请显式停止其他 BLE 原型或后台实例。
GUI 参数、状态和停止流程有离线模拟测试；真实 `main.c` + bridge + fake BLE/Deskflow
回归验证重复会话只创建一次 provider、释放确认、配置更新、USB 切换、显式停止、超时关闭与
活动/空闲/等待配对时 EOF。它不访问真实蓝牙，不能代替手机连续输入与重连验收。

## 实验性多台手机

GUI 默认使用多设备蓝牙服务。在「设置 → 共享服务…」启动蓝牙服务后即可接入多台手机。切换到此版本前须停止原有服务。
GUI 创建一个共享 GATT 子进程，各手机的桥接子进程通过同用户专用命名管道接入。管道使用随机实例标识、
当前用户 ACL、双方进程用户检查、版本/包长/描述符校验，不接受远程管道客户端。
共享 provider 只注册一份 HID 服务，保留系统蓝牙名称。最多 8 个手机会话，各自核对在线、配对和四路输入订阅，
使用独立的 64 条有界队列与发送线程，通过指定 `GattSubscribedClient` 的通知接口定向发送。
单台断开、进程退出或通知失败只释放自己的输入；暂停会等待远端队列与在途通知处理后才确认空闲。
空闲会话仍占名额，以便复用原订阅。停止蓝牙服务先结束本 GUI 的各手机子进程，再关闭共享 provider；
GUI 退出/EOF 同样清理，共享服务失败会终止其所属 BLE 会话，不影响 USB/UHID。

多机身份查询为非阻塞操作：已选定的手机复用已核验的在线 `BluetoothLEDevice`，新发现会话跳过已归属其他
会话的订阅者，避免每100ms重复调用 `FromIdAsync`。新身份查询最多等待5秒，超时只记 WARN 并保留会话，
旧查询实际完成/取消前不叠加新查询。配对状态每秒异步核对，核验结果最长有效3秒；过期暂停该手机输入、
尽力释放按键，保留 IPC/GATT，核对恢复后先释放再恢复输入。就绪变化时已进入IPC的旧动作被丢弃，不因此关闭会话。
`verify multi subscriber: timed out` 表示身份核对延迟；真实通知超时仍执行原有失败/隔离流程。

GUI 发现已配对且订阅键鼠的手机后，优先按手机的固定蓝牙地址匹配配置。Windows 设备容器用于关联本次 BLE 地址和同一设备的
经典蓝牙地址。取得固定地址后，重新配对导致连接地址和容器都变化时，GUI 仍可复用原配置与 Deskflow 屏幕名。
Windows 未提供同一设备的经典蓝牙地址时，GUI 回退到设备容器和连接地址。HID 发送按在线 BLE 地址和实时订阅核对。
旧配置在重新发现且能匹配保存的容器或连接地址时补存固定地址。已失去关联的旧条目保留供用户处理。
同一 GUI 运行期间，若手机换地址后匹配原配置，新的已核验端点会等待旧蓝牙端点离线并结束其桥接进程，再接入原屏幕。等待期间仍可在剩余名额内发现其他手机。

内部入口为 `--ble-win-multi-service TOKEN`（stdin EOF 停止）与
`--gui --gui-ble-control --transport ble --ble-win-session TOKEN`，由 GUI 管理，不能与 Linux 服务参数混用。
普通单手机 CLI 仍使用原路径。实际同时连接数量取决于适配器与驱动；离线模拟通过不代表多手机、重连、
休眠或高频输入的真机兼容性已经验收。

## 配置 Deskflow

1. 使用已有 Deskflow GUI，将手机配置为名为 `android` 的 secondary screen，放在电脑一侧。
2. 如启用 server 的 TLS/加密，在桥接参数中同时配置服务端 SHA-256 指纹；仅本机使用时监听回环地址。
3. 确保 server 已运行，地址/端口与下方参数一致。CLI 不会启动、修改或关闭已有 Deskflow。
4. 停止独立 BLE 原型后再启动桥接，不要让两套 HID 服务同时运行。

## 运行

服务广播并等待手机发起连接。单机模式首次选定须满足键盘、鼠标、触屏和滚轮各有一个订阅者，且订阅者是同一个已配对的在线设备。GUI 使用该设备身份复用或创建配置，用户无需查询或填写手机地址。

```powershell
.\build-win-ble\Release\deskflow-bridge.exe --transport ble `
  --host 127.0.0.1 --port 24800 --name android --width 1080 --height 2340
```

如果希望关闭 PowerShell/命令行后仍保持同一个 GATT provider（避免 Android 下次连接时
丢失 HID 订阅），使用 `--background`：

```powershell
.\build-win-ble\Release\deskflow-bridge.exe --transport ble `
  --host 127.0.0.1 --port 24800 --name android --width 1080 --height 2340 `
  --background
```

父命令会立即返回，后台子进程继续持有 GATT 服务并在 Deskflow/手机暂时断开后重试连接。
同一用户只允许一个后台实例；停止时使用：

```powershell
.\build-win-ble\Release\deskflow-bridge.exe --background-stop
```

`--background-stop` 会请求后台进程优雅释放 HID 输入、停止广播并退出。后台模式不接入 GUI，
也不改变配对或删除手机缓存。

宽高按手机当前方向填写。
使用默认适配器和 `absolute-touch`。旧命令中的 `--mouse-mode absolute` 同样使用触屏点击。不接受 `--adapter`、`--serial`、
`--mouse-mode relative`、`--ble-service`、`--ble-session` 或隔离/恢复选项。
`--gui` 供桌面端使用，stdin 任意字节或 EOF 请求优雅退出，stdout 输出 JSON 状态；
它不能与 CLI 的 `--background` 合用。

1. 在手机蓝牙设置连接/配对电脑，确认配对提示。首次从原型迁移时 Windows 的 GATT
   动态句柄可能改变；若手机保留旧缓存而无法订阅，才单独解除这对实验配对后重新配对。
   **不要自动删除配对，也不要在 Redmi ROM 已崩溃的环境反复配对。**
2. 日志出现 `target paired, connected and subscribed; input ready` 后，才开始 Deskflow TCP 连接。
3. 把鼠标从 Deskflow 配置的边缘移到手机，正常使用键鼠。
4. 光标移回电脑后，Ctrl+C 正常退出。程序尽力按序释放输入，再停止广播/注销服务。
   强杀/关终端、手机失联时不能保证释放送达。

## 传输与失联行为

- WinRT 服务、设备身份检查、通知完成等待均在专用工作线程，Deskflow 回调只入队。
- 队列最多 64 条；仅相邻且同按钮/范围状态的纯移动可合并。首次位置、按下/松开、
  键盘、滚轮及其清零、In Range 变化均作为顺序屏障保留。
- 默认状态通知间隔为 30ms（键盘和范围/按钮屏障），纯指针移动默认 15ms，适用于
  Windows 10 或无法读取链路参数的驱动；顺序仍保留，不丢弃状态屏障。Windows 11
  会在可用时让两者都改用实测协商间隔。
- Windows 11 在核对手机身份、在线配对和四路订阅后，自动请求并持有
  `ThroughputOptimized` 连接参数（本机 Windows 为最小/最大均 15ms）。单机、多机共用此逻辑，
  每台手机各自持有一个请求；暂停 Deskflow 但保留蓝牙连接时继续持有，蓝牙断线、替换设备对象或
  停止该手机服务时关闭，重连后重新请求。请求接受后每秒读回实际间隔，连续 3 秒高于 15ms 时，
  关闭该手机的参数请求并退避 1 秒后重新申请，每条物理连接最多 3 次重试；首次未达到目标和后续回退
  共用预算。15ms 或更快时继续持有请求；未知间隔不作慢连接处理。接口不可用或请求拒绝仅记录日志，
  保留原连接且不循环重试。重试不注销 GATT、不停键鼠或操作其他手机；耗尽后保留最后的请求，
  日志提示实际间隔及手动重连建议。请求接受不等于协商到 15ms，发送仍跟随实际读回值和参数变化事件；日志附手机地址。
  此模式可能增加功耗并减少适配器可同时维持的连接数，最终间隔和容量由手机、Windows 和驱动决定。
- 协商间隔按 1.25 ms 单位精确换算，在 `ConnectionParametersChanged` 时更新。纯移动从提交
  通知时起计时，上一条通知完成后只等该周期的剩余时间。键盘、按键、滚轮及范围变化仍在
  通知完成后留出完整间隔。每次只发送一条在途通知。
- HID 服务补充 `Protocol Mode`（当前固定 Report Protocol；Boot Protocol 会明确拒绝）、
  `HID Information` 的 `RemoteWake | NormallyConnectable` flags，以及只读 Battery
  Service（100%）。这些是兼容性补全，不改变当前绝对 Digitizer 报告格式。
- 单机模式需要键盘、鼠标、触屏和滚轮各一个订阅者，必须是同一个在线、已配对、匹配目标地址的手机。触屏使用 Report Reference `04 01`，通知值为 7 字节；独立滚轮鼠标使用 Report Reference `05 01`，通知值为 5 字节。
  多订阅者/身份不匹配时关闭输入，通知只定向发给已验证目标。
- 订阅变化、断线、挂起会撤销 ready、清空待发事件；主循环断开 Deskflow TCP、重置
  bridge 输入，避免手机失联后继续占据 secondary screen。同进程保留 GATT，等待手机
  回来并重新握手；恢复 ready 时先发送全松开报告，再接受新输入。
- 已观测到断线/订阅代次变化时，取消旧会话的等待并保留 GATT，不把这类取消当作致命超时。
  Cancel 只是请求，必须等旧通知真正完成/取消后才能恢复 ready 和发送新通知；超过 5 秒仍
  未结束则退出，避免新旧输入交错。恢复 ready 时仍先发送释放报告。
- 队列溢出或没有会话变化的 WinRT 操作超时视为传输失败，尽力释放后退出，而不是丢弃松键并继续。
  正常退出也丢弃尚未发出的动作，等待在途通知后发送最终释放；异步操作及释放等待设有超时，
  不以强杀线程代替清理。
- 蓝牙系统、进程重启、Windows 休眠和 Android GATT 缓存行为尚未验收，不保证免重配。
- 不改电脑蓝牙名称、适配器模式、其他设备配对、手机设置或系统持久属性。

## 真机验收清单

- Deskflow enter/leave、连续快速移动、点击/拖拽与滚轮位置正确。
- 连续文字、Shift/Ctrl/Alt、组合键、长按和松开，无卡键。
- 手机主动断开时电脑取回光标；同一进程内重连后输入恢复，无旧输入回放。
- 持键/拖拽时正常 Ctrl+C、手机断开、进程被强杀后的状态（后三者不能承诺全部释放）。
- 程序重启、电脑休眠恢复及手机重启后是否需要重新配对。

先在安全的空白文本/绘图页面测试；日志和手机实际现象都通过后才能声称验收完成。

## 当前排障记录

<a id="windows-ble-driver"></a>

### 2026-11-28 Realtek 适配器使用通用驱动时手机搜不到 BLE 广播

实测环境为 Windows 11（内部版本 `26300.10075`）、Realtek RTL8822CE 蓝牙适配器
（`USB\VID_13D3&PID_3549`）和 Redmi K20 Pro（Android 15）。

- **更新前**，设备管理器显示 `Generic Bluetooth Adapter`，驱动由 Microsoft 提供，版本为
  `10.0.26100.10068`。WinRT 报告适配器支持 BLE 外设角色，且广播状态为
  `Started`（`advertisement status=2 BluetoothError=0`）。手机扫描收到了 571 条 BLE 广播，
  其中没有这台电脑。打开 Windows 蓝牙设置后，手机能通过经典蓝牙搜到并配对电脑，桥接仍在等待键鼠订阅。
- **更新驱动后**，同一桥接进程继续运行，手机随即扫描到可连接的电脑 BLE 广播。点选扫描结果后，
  **测试 LE 连接**成功。此时电脑使用了会变化的 BLE 广播地址，手输适配器公开地址仍然超时。
  设备管理器确认已启用 Realtek 驱动 `1.1072.2312.2501`，安装包的签名为 Microsoft Windows Hardware Compatibility Publisher。
  [Microsoft Update Catalog 中对应硬件 ID 的驱动详情](https://www.catalog.update.microsoft.com/ScopedViewInline.aspx?updateid=52312be5-5599-44e6-93b0-ba600dc9be8b)
- **完成键鼠接入**时，手机存在两个同名配对条目，系统重连走了经典蓝牙并报认证失败。仅清除
  这台电脑和手机两端的这对配对记录，再从手机伴侣的 BLE 扫描结果重新配对。Android 识别到外接键鼠，
  桥接确认两路订阅就绪并接入 Deskflow。Windows 读回的实际连接间隔从 45 ms 降至 15 ms。

遇到同样的现象，可先在 Windows 设备管理器的「蓝牙」类别核对正在使用的驱动和硬件 ID，
再从电脑厂商或 Windows Update 获取适用于该硬件 ID 的驱动。上面的驱动版本和验证结果对应这块适配器。

2026-11-26，当前 Windows 主机同时连接 OPPO R17 与 Redmi K20 Pro，独立探针对 R17 发起
`ThroughputOptimized` 请求后，Windows 读回间隔在 1 秒内从 45ms 降到 15ms，保持至第25秒且连接在线；
关闭请求后5秒内恢复45ms。结束时 K20 Pro 仍为15ms。此结果验证该组合支持15ms，正式后端复用相同接口；
不代表所有手机、多机容量、完整输入或重连已真机验收。`ble_win_preference` 离线回归覆盖请求持有、
快速断线重连、设备替换、多手机独立清理、请求失败和退出释放。

2026-11-27，R17 手机 HCI 环形记录显示同一 Windows 链路先从 45ms 到 7.5ms，随后手机主动
指定最小/最大均 45ms 并更新成功。独立探针的 15ms 请求虽被 Windows 接受，25 秒内间隔仍为
45ms。用户随后手动断开并重连蓝牙，反馈恢复流畅；14:57:03 Windows 只读查询确认实际为
15ms、latency=0。该结果验证本次重连恢复，不证明自动参数重试已真机成功。
新增回归使用假时钟覆盖 45ms 超时、1 秒退避、3 次上限、15ms/7.5ms 保持、后续回退、未知读数、
断线取消待重试和多手机隔离；仍需实际慢连接验证自动重试效果。

用户已报告在 nova 9 上通过身份检查、完成远端 Deskflow `Barrier 1.8` 握手，并收到
540×1170 虚拟屏幕的 enter/move 事件；随后 Windows 报告手机断线，旧实现的未区分
会话代次的等待又超时退出。尚未证明最初断线的原因，也不能据此标记连续输入已通过。

新日志含相对时间和操作名（如 `notify pointer` / `refresh pairing state`）；
地址不匹配会打印 expected/actual/DeviceId，解析失败另行显示。
若仍掉线，请保留从启动到掉线的完整日志；需要手机侧日志时连接的是 nova 9，
不要误采之前 Redmi 的崩溃记录。未自动修改配对或任何手机设置。

2026-10-28 新日志没有先出现手机断线，而是连续 enter/leave 后 `notify pointer`
超时，释放也失败。此现象不能再直接归因为手机断链。排障版增加通知超时时的
成功发送计数、队列长度、在线与 GATT session 状态，状态屏障30ms、纯指针移动15ms
通知节流；致命超时
在释放/注销前立即关闭 ready，避免清理期间继续接收新输入。根因和真机改善尚待确认。

同日 nova 9 的手机侧实时日志补充：11:10:22.031 按既有信息注册键盘/指针通知
（handles 99/103），.032 HID OPEN 成功并复用164字节描述符，.060 收到 Service Changed
indication，范围 `0x005D..0x006E`；后续服务发现确认这个范围就是 HID Service 0x1812。
同一条 indication 被多个 GATT client 回调打印，不能把多行日志当作多次空口通知。
这是缓存恢复与 Windows 动态 GATT 生命周期交错的具体证据，但不足以证明通知超时的根因。
服务发现的 ATT 0x0A（Attribute Not Found）可用于正常结束枚举，不能单独视为故障。

11:10:33 手机设置发起断开，11:10:34 调用 removeBond；用户明确这是输入已经失效后
的手动恢复行为，不是初始故障原因。待核对相同测试的电脑日志及 Windows 实际服务/
特征句柄；优先调查保持 GATT 生命周期及缓存重发现后的订阅，不再把反复删除配对当作修复。
