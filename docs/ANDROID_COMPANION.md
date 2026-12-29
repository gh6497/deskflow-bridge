# Android 伴侣应用与桌面 GUI

`android/deskflow-bridge` 是可选的手机端伴侣应用。0.1.1 同时监听系统 USB 连接状态及 accessory 拔出广播，
通过已授权的通知监听服务调用活动媒体会话的 `pause()`。它不替代 USB AOA / BLE、scrcpy 音频或剪贴板，
不安装它仍可使用原有桌面桥接功能。0.1.13 起，伴侣还提供实验性的手机本地 UHID 桥接。

## Phone-native UHID bridge

The current companion also includes an experimental phone-native bridge. It runs the shared Deskflow protocol and HID report engine inside a Shizuku UserService or a libsu RootService, then opens the phone's local `/dev/uhid` device. The normal APK owns configuration, the foreground notification and the AIDL control connection. Both privileged hosts use the same native engine and release the UHID file descriptor when they are stopped or die.

On the companion's **Settings** tab, open **Deskflow bridge**, then add or select a saved server configuration and enter the computer's reachable address and the Deskflow screen name. The phone keeps multiple server configurations. Choose the pointer multiplier and permission service, then open **Advanced options** only when you need TLS, text clipboard sharing or automatic numeric PIN unlock. Return to **Overview** and tap **Connect phone bridge** after approving Shizuku or root. If the configuration is incomplete, the Overview action opens the bridge settings. The **Overview** tab shows one combined connection status, the active connection method and the phone-native bridge action. The phone-native bridge takes precedence while it is running, otherwise the status reported by the desktop GUI is shown. The **Files** tab opens the private transfer inbox. Text clipboard sharing is enabled by default. PIN unlock is off by default and keeps the PIN in the phone app's private settings. The phone reads its display size automatically and always follows rotation. The computer must still run Deskflow Server and contain the same screen name in its layout. The phone connects directly over TCP, so ADB is not part of the keyboard and mouse path.

While the bridge is running, clipboard sharing can be changed immediately and screen rotation is synchronized automatically. Server address, screen name, pointer multiplier, pointer mode, TLS or fingerprint, automatic unlock or PIN, and the permission service are applied after reconnecting. Edit the settings, return to **Overview** and tap the bridge action again. The same action stops an active bridge and starts a stopped bridge.

The local Android build supports keyboard, relative or absolute pointer reports, buttons, scrolling, the Home/Back mappings, a foreground lifecycle notification, server TLS with a pinned SHA-256 fingerprint, optional display rotation following, optional bidirectional plain-text clipboard synchronization and optional numeric PIN unlock. Relative UHID reports use Android's pointer speed and the created device's `XScale` for open-loop compensation, with edge anchoring and an entry warp. When PIN unlock is enabled, the foreground service checks `KeyguardManager.isDeviceLocked()` after Deskflow enters the phone. It sends the existing UHID wake, Space, numeric PIN and Enter sequence only when Android reports the device as locked. Client certificates are not part of the Android UI yet. A ROM that denies shell access to `/dev/uhid` cannot use the native path. Accessibility injection is not part of this bridge mode.

0.1.3 按用户要求移除等待，USB 已连接转为断开后在广播回调内立即请求暂停，
不保留定时器或待执行动作；首次 sticky 状态不触发暂停，已知 USB 断开状态保持去重。
没有 USB 状态广播的 ROM 保留 accessory 事件回退，但无法据此精确判断重连或区分重复事件。
监听服务失联/销毁时重置状态基线。
适用于所有 USB 数据连接，不仅限于 Deskflow；USB 插线本身不会恢复播放。

0.1.2 对断开时可见的所有活动媒体会话逐个检查，播放/缓冲中的都发送 `pause()`，
不再只暂停优先级最高的一个。单会话状态读取或暂停异常不会中断后续会话；
暂停、停止、空状态的会话不处理。日志记录各播放器请求及失败并汇总请求数，
不能把请求数当作播放器已确认暂停数。没有向系统暴露媒体会话的播放器无法通过此 API 控制。

## Deskflow 实际连接状态（0.1.4）

同时更新桌面 GUI 和 APK，安装后在手机上打开一次。手机「概览」显示「正在连接 / 已连接 /
正在断开 / 已断开 / 状态未知」，中英文跟随系统；无需通知使用权即可查看状态。详细桥接参数、媒体行为、权限和连接工具位于「设置」页的分类页面，「文件」页用于查看待处理文件。
只有桥接进程发出完整握手后的 `connected` 事件，GUI 才上报已连接；USB 插线不算连接。

桌面 GUI 通过现有已授权 ADB 显式广播同步，活动会话每 5 秒续报。手机前台每秒刷新，
以手机 `elapsedRealtime` 和启动次数校验，15 秒无新报告或手机重启后显示未知。
已断开只尝试上报一次，同样在 15 秒后过期，避免把旧会话状态误当成当前状态。
ADB 不在线、APK 未安装、被强制停止或 ROM 拦截广播时，不阻塞键鼠，也不自动打开应用。
拔线时 ADB 可能已不可用，不能保证即时收到断开；租约过期后不再显示已连接。

每条命令先以 `adb -s TARGET get-state` 核对在线，再向固定
`com.github.gh6497.deskflowotg/.ConnectionStatusReceiver` 发送固定协议和状态值（0.1.4 为 v1，0.1.5 为 v2）。
接收器要求发送者的 `android.permission.DUMP`（ADB shell 持有），不向普通应用开放伪造状态，
不请求该特权、不授予通知使用权。单条命令最多 2 秒，一条同步管线在途；更新合并为最新状态，
旧在线检查不能上报旧连接。没有安装/打开/修改权限或自动 pair/connect/disconnect/kill-server。

设备 ADB 目标非空时优先使用（含已连接的无线 ADB），否则仅 USB 使用该设备的 USB 序列号。
BLE 必须配置显式 ADB 目标，不能以 BLE MAC 代替。Windows USB 驱动互斥时可使用已连接的
无线 ADB；Linux / Windows / macOS 共用 Qt 实现，无新增平台专用依赖。CLI 暂不提供状态同步。

### 连接与断开通知

更新手机伴侣后，在「设置 → 媒体与通知」中开启 **「Deskflow 连接或断开时通知」**（默认关闭，保留原连接提醒开关的设置）。Android 13 及以上需要允许
应用发送通知；若拒绝授权或关闭了通知渠道，可通过「打开系统通知设置」调整。这与媒体暂停/自动播放
所用的「通知使用权」无关。点击通知可返回伴侣首页。

沿用桌面 GUI 通过已授权 ADB 发送的 v2 状态报告。手机首次收到某个有效连接 ID 的 `connected` 报告时提醒一次；
若初始报告因 ADB 离线而未送达，恢复在线后的首个续报也可触发。该会话收到 `disconnected` 时再提醒一次，
替换通知栏中的连接提醒。更新后的桌面 GUI 在 BLE 掉线后自动重连时，还会发送带 `connection_ended` 的 `connecting`，
用原会话 ID 发送断开提醒；重连成功才生成新 ID。重复报告不会再次提醒，已见事件不会因应用重启、开启开关或补授权限而补发。

仅插拔 USB、未完成握手、v1 旧桌面、CLI 和没有 ADB 的连接不会通知；通知不等待音频就绪。
更新桌面 GUI 和伴侣 App 后，USB AOA 和已识别为有线 ADB 的 UHID 会话会在状态报告中标记依赖 USB。
手机收到与拔线暂停相同的系统事件时，如果仍有最近确认的有线会话，就在本机更新状态并发送断开通知，
即使拔线也切断了 ADB。稍后送达的桌面断开报告不会重复提醒。此功能不需要有媒体在播放，也不会因拔线而通知 BLE 或无线 UHID 会话断开。
超过 15 秒未收到状态报告时只显示未知；手机从未收到有效的有线会话报告，或 ROM 未投递 USB 断开事件时，本地通知不会触发。
无 ADB 时手机显示未知，原有无需调试的 AOA HID 及拔线立即暂停逻辑保持不变。

## 无线 ADB 配置助手

Windows 的 AOA HID 通常使用 WinUSB，而同一 USB 接口不能同时作为 USB ADB 使用。桌面 GUI 的
「无线 ADB 配置助手」和伴侣 App 共同提供不更换 ADB USB 驱动的配置流程：

1. 在手机伴侣 App「设置 → 连接工具」中点击「打开无线调试」，或手动进入开发者选项中的无线调试页面。
2. 在系统页面选择「使用配对码配对」。桌面向导点击「刷新服务」，从 mDNS 列出配对地址；
   如果网络不支持 mDNS，也可以手动填写手机显示的地址。
3. 将系统显示的一次性六位配对码输入桌面向导，执行 `adb pair`。
4. 配对成功后刷新连接服务，执行 `adb connect`，桌面会把 `host:port` 保存到当前设备的
   ADB 目标字段，并用 `adb -s TARGET get-state` 校验目标在线。

伴侣 App 只负责打开系统设置、显示/复制手机 IPv4 地址和提供操作说明；它不能读取配对码、
开启开发者选项或在后台替用户配对。配对码不保存、不写入日志，桌面始终使用用户选定的明确
ADB 目标，不自动选择其他手机。手机和电脑必须在同一局域网，Windows 防火墙或路由器隔离
可能导致 mDNS 发现失败，此时使用手动地址。

配置完成后，Windows USB 只负责 AOA HID，ADB 通过无线目标工作；GUI 仍分别使用 USB 序列号
和 `host:port`，可在切换 WinUSB 后继续安装/检查伴侣 App、读取屏幕、转发音频或共享剪贴板。

<a id="ble-diagnostics"></a>

## 蓝牙连接与诊断

伴侣 App 首页可以进入「蓝牙连接」，也可以在「设置 → 连接工具」中打开该页面。它可扫描电脑的 BLE 广播、建立 LE 链路和请求配对。蓝牙操作在手机本地运行，无需 ADB 或通知使用权。

- 「扫描 BLE 设备」最多扫描 12 秒，列出电脑当前的蓝牙名称、广播了 HID 服务的设备，以及与输入地址匹配的广播。结果显示地址、信号和广播是否可连接。广播条数包含同一设备的重复广播。
- 「测试 LE 连接」可以按公开蓝牙地址直接尝试连接。成功后关闭测试使用的 GATT 客户端。超时可能是地址错误或电脑没有发出可连接的广播。
- 「连接电脑」记住选定的地址，先建立 LE 链路，如需配对则交给 Android 确认。App 短暂保持 LE 链路，等待系统接入键鼠。需要重新管理配对时可打开系统蓝牙设置。
- 首页和蓝牙连接页会显示 Android 已确认的 LE 或经典蓝牙链路。Android 没有提供足够信息时会显示未知。Deskflow 实际状态和连接方式通过既有 ADB 状态上报获取，报告过期后显示未知。
- Android 12 及以上按需申请附近设备权限。Android 10 和 11 的扫描需要定位权限和系统定位开关。离开页面时停止扫描，扫描结果仅留在当前页面。

## 锁屏状态查询（0.1.12）

自动解锁从唤醒等待、上划到 PIN 和确认键发送结束期间，屏蔽来自 Deskflow 的鼠标移动、
按键、滚轮及中/右键 Home/Back 映射，避免干扰合成上划或误触锁屏。开始时释放已有拖拽、
清空滚轮余量；屏蔽期间的输入直接丢弃，不在结束后补发。完成后恢复鼠标输入，切出、
输入重置或关闭会取消解锁并释放鼠标。仅等待 ADB 查询、尚未开始解锁时不屏蔽鼠标。
此逻辑位于跨平台桥接核心，USB/BLE 共用；离线回归不代表真机解锁兼容性验收。

桌面端自动解锁开启后，优先通过已授权的 ADB 显式调用伴侣应用的
`LockStateReceiver`。手机端使用 Android `KeyguardManager.isDeviceLocked()` 返回
`locked` / `unlocked`，Receiver 由清单中的 `android.permission.DUMP` 保护，普通应用不能伪造结果。
仅当返回 `locked` 时，桌面端才发送唤醒、上划和数字 PIN；未安装新版伴侣、ADB 未授权或返回状态不明确时，
桌面端不发送 PIN，并回退到兼容性的 `dumpsys window policy` 检查。该回退输出不是 Android 稳定 API，
不同 ROM 可能需要额外字段适配。

## 连接后自动恢复播放器（0.1.5）

同时更新桌面 GUI 和 APK（版本码 6）。手机「设置 → 媒体与通知」新增「连接后自动恢复所选播放器」，
**默认关闭**。先打开音乐播放器播放一次，在伴侣应用中点击「从活动媒体会话选择播放器」，
选定应用后开启开关；可先手动暂停音乐，再连接 Deskflow 验证。选择、开启开关本身不触发播放。
列表只来自通知使用权允许访问的活动媒体会话，不扫描全部已安装应用。

- 只有真实 Deskflow 握手成功才允许播放，不以 USB 插线、ADB 在线或鼠标切入手机为触发。
  首版仅支持指定播放器；无可用会话时跳过，不启动播放器，不回退其他应用。
- 通过已有通知使用权调用目标会话的 `TransportControls.play()`，只对 `STATE_PAUSED`
  且声明 `ACTION_PLAY` 的会话尝试一次。播放/缓冲、停止、空状态、不支持播放均跳过；
  不使用播放/暂停切换键，不同时恢复所有播放器。请求成功不代表播放器确认播放。
- 需要实际绑定中的通知监听服务；服务未运行、授权撤销、播放器失效或异常时跳过，
  不启动服务、不静默授权、不在稍后重试。原有拔线立即暂停所有播放/缓冲会话保持不变。
- 桌面状态协议 v2 增加 `connection_id`（每次真实连接独立 UUID）、`playback_ready`
  和仅一次的 `play_event`。5 秒心跳只续租，不携带新的播放请求；ADB 离线时消耗该请求，
  恢复在线后不补播。单管线合并仍丢弃旧检查回调，排队的播放事件超过 4 秒即丢弃。
- 手机处理播放事件前同步持久化最近 64 个已消耗连接 ID（含关闭开关、服务缺失或播放失败），
  同一连接的重复事件不会重试。App 重启、监听重绑、租约过期续报不补播；
  自动播放后用户手动暂停，不会被心跳恢复。真正断开再连接会生成新 ID，允许再次尝试。
- 开启音频转发时，Linux/macOS/Windows 只有在收到有效 scrcpy RAW 音频头、且 ALSA/AudioQueue/WASAPI
  输出设备成功初始化后才上报 `audio-ready`，不等待首帧 PCM、不固定延迟几秒。
  握手与音频就绪两者皆满足才发送播放事件；音频初始化失败不播放，等待期间断开会取消。
  这表示链路就绪，并非已经听到声音；手机 ROM、播放器音频捕获策略仍需真机验证。
- macOS 同样支持有/无音频转发的连接后播放，开启音频时遵守上述输出就绪门控。
  BLE 只有配置显式、已在线的 ADB 目标才可接收事件；CLI 与无 ADB 的连接仍不支持此功能。

新版 APK 仍接受 v1 状态，但不会因此播放；v2 桌面需要新版 APK（旧 APK 不识别 v2）。
测试使用纯 Java 策略、fake ADB/桥接及 ALSA null 输出，不接触手机、USB、系统蓝牙或真实扬声器；
不能等同通知服务保活、ROM 广播投递、播放器恢复或 Windows/macOS 真机验收。
`android_connection_receiver` 另用最小 Android API fake 执行真实接收器/设置类，验证默认关闭、
先持久化再分发、重复事件、模拟重绑/重启、旧协议、写盘失败及64条历史淘汰；不验证真实服务绑定。

## 分享至电脑与图片 / 文件传输（0.1.6）

手机新增系统分享菜单「分享至电脑」与 App「文件」页中的「文件与分享」，桌面连接按钮旁新增独立的
「文件与分享」窗口。复用已在线授权的精确 ADB 目标，支持文本分享为 UTF-8 文件、图片和
多文件双向传输；不依赖通知使用权、不改变 Deskflow 文本剪贴板或 HID 会话。
手机分享后在桌面刷新并选择接收；桌面可点击选择文件，也可把本地普通文件拖入「文件与分享」窗口。
默认桌面发到手机后在 App 内通过系统选择器另存。手机开启自动公共保存后，图片、视频和音频使用
MediaStore，其他文件使用用户授权的 SAF 目录；所有文件先私有暂存并完成 SHA-256 校验，再公开。
有进度、取消和 SHA-256 校验，不自动打开、覆盖公共文件或连接 ADB。
单文件1 GiB，手机合计32个 / 2 GiB，CLI 暂不支持。详见 [文件分享说明](FILE_SHARING.md)。

## GUI 使用

在「设备配置」中选择 USB 连接，找到「Android 伴侣应用（可选）」：

1. 手机需 Android 10+。先开启并授权 USB 调试，或使用前面的无线 ADB 配置助手完成配对、连接。
   「设置 → 共享服务…」里的 ADB 程序必须可用。
2. 核对设备页的「ADB 目标」：非空时优先使用它（支持 `host:port` / `[IPv6]:port`），
   留空才使用当前设备的 USB 序列号。伴侣安装、打开和检查操作都使用 `adb -s`，不会自动选择其他手机，
   不会隐式 pair/connect、不回退 USB、不 disconnect/kill-server；无线 ADB 向导仅在用户点击并填写配对码后执行配对/连接。
3. 桌面 0.1.7 起的 GUI 发布包默认选择包内的**已签名**伴侣 APK，也可手动选择其他 APK。
   旧配置中的空路径或失效路径会回退到当前包内 APK；仍有效的自选路径保留。
   默认包内路径不会按绝对路径保存，避免 AppImage 重挂载或便携包移动后指向旧位置。
   点击「安装 / 更新 APK」才会安装，启动 GUI 或回填路径本身不触发 ADB 安装。
   使用 `install -r --user current` 保留应用数据；签名不匹配、降级或手机拒绝安装时报告错误，
   **不会先卸载旧应用**，不使用 `-d`、`-g`。
4. 点击「打开手机端设置」，启动固定包 `com.github.gh6497.deskflowotg` 的 `MainActivity`。
   在手机内点击通知使用权按钮，手动开启 deskflow-bridge。桌面端不静默授予权限。
5. 点击「检查授权状态」，查询当前 Android 用户的安装和通知使用权设置。
   不读取通知正文，不记录其他应用的通知授权列表。
6. 按下节完成手机的自启动和电池策略设置，确认监听服务运行后，再测试拔线暂停。

安装、打开、查询均为用户主动操作，不在 GUI 启动、键鼠连接或 USB 自动连接时执行。
当前设备需先断开键鼠会话；操作期间锁定设备选择及连接入口。退出等待有界 ADB 操作完成，
安装最长 60 秒，其他单条命令最长 10 秒。安装结果、授权提示中英双语实时切换，错误详情见设备日志。
APK 路径全局保存，设备 ADB 目标仍按设备保存。BLE 页不提供此 USB 拔出功能入口。

Windows 的 ADB 与 WinUSB 可能不能同时访问同一 USB 接口；可先用 ADB 安装授权，
或填写已连接的无线 ADB 目标，再使用原有 AOA HID 连接。不更换驱动、不重新连接设备。

## 手机端生效条件与后台限制

**安装成功、通知使用权已开启，不等于拔线暂停一定生效。** USB 事件由清单中的
`UsbDisconnectReceiver` 接收，不依赖 `DeskflowNotificationListenerService` 当时已经绑定；通知使用权
仍是读取和控制媒体会话的必要授权。应用被强制停止或 ROM 完全禁止后台运行时，仍可能收不到广播。

请在手机上针对 **deskflow-bridge** 检查以下设置：

1. **通知使用权**：在系统的通知使用权设置中手动启用；这是访问媒体会话的授权，
   不是普通的「允许发送通知」开关。
2. **自启动 / 后台自启动**：如果 ROM 提供此设置，允许应用自启动及后台启动。
   小米 / Redmi 的 MIUI、HyperOS 等系统可能阻止 Android 自动绑定通知监听服务。
3. **电池策略**：将应用省电策略设为「无限制」「不限制」或同等选项；如有「允许后台活动」
   开关，也需允许。不同品牌、系统版本的菜单路径和名称不同，没有独立自启动开关的系统
   不需要寻找或额外安装权限工具。
4. **安装、更新后打开一次应用**：更新 APK 会结束旧应用进程，ROM 不一定恢复服务绑定。
   打开应用后仍无效时，在手机上关闭再开启本应用的通知使用权，然后重新测试。
   应用被强制停止、被后台管理清理或手机重启后，也需重新确认服务是否已恢复。

这些设置必须由用户在手机上操作，桌面 GUI 和 APK 不会静默修改自启动、电池策略或通知授权。
GUI「检查授权状态」只查询通知使用权，**不检查自启动、电池策略、Receiver 是否被 ROM 拦截或播放器响应**。
放宽后台限制也不能保证所有 ROM 都会投递广播；进程被强制停止时，错过的拔线事件不会在之后补处理。

排查时可使用已授权的 ADB，只读检查指定手机（将 `SERIAL` 替换为实际目标）：

```bash
adb -s SERIAL shell dumpsys activity services com.github.gh6497.deskflowotg
adb -s SERIAL logcat -d -v threadtime -s deskflow-bridge:V '*:S'
```

如果需要检查媒体访问能力，服务列表应能看到 `DeskflowNotificationListenerService` 的服务记录与绑定信息；
日志中的 `media pause listener connected` 表示曾成功绑定，但 USB Receiver 不再依赖这条绑定。
若系统日志显示应用被强制停止、后台广播被拦截，或通知使用权已撤销，应先处理对应设置，
而不是反复调整暂停延迟。

Redmi K20 Pro / Android 14 已观察到：覆盖安装 0.1.3 后通知授权仍保留，但系统报告
`AutStart Unable to bind notification listener service`，服务列表为空；此时系统虽发出
USB 断开广播，应用也收不到。该现象与播放器是否响应 `pause()` 是不同的问题。
恢复服务后，请重新连接 USB，再在媒体播放时拔线验证；USB 插线本身不自动恢复播放。

## 桌面打包

桌面 GUI 的本地构建不强制依赖 Android SDK。发布者可先构建并签名 APK，再显式提供：

```bash
cmake -S . -B build-gui -DBUILD_GUI=ON \
  -DCOMPANION_APK=/absolute/path/deskflow-bridge-signed.apk \
  -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/gcc_64
cmake --build build-gui --parallel
cmake --install build-gui --prefix "$PWD/stage"
```

CMake 将文件复制到 GUI 可执行文件旁，统一命名 `deskflow-bridge-companion.apk`，
并安装到 Linux/Windows `bin/` 或 macOS `.app/Contents/MacOS/`，沿用现有桌面包收集流程。
CMake 只检查文件路径及后缀，不验证 Android 签名；签名有效性由发布者检查、手机安装器验证。
不传 `COMPANION_APK` 的普通本地桌面构建不附带 APK，GUI 仍允许手动选择；
不自动打包工作目录的 debug 或 unsigned APK，不引入签名私钥。

### CI 正式签名与各平台发布（桌面 0.1.7 起）

`.github/workflows/build.yml` 先在独立 Linux job 使用 JDK 17、SDK 36 和 build-tools 36.0.0
运行伴侣应用的 release 单元测试并构建 release APK。标签发布及手动运行时，
`scripts/sign_companion_apk.py` 从 GitHub Actions Secrets 读取固定发布密钥，先 `zipalign`、
再 `apksigner sign`，最后 `apksigner verify`。通过后仅上传已签名 APK 作为同次运行的 artifact，
Linux x86_64、Windows x64、macOS Intel / Apple Silicon 的 GUI 构建均下载它并传入 `COMPANION_APK`。
DEB、AppImage、Windows 安装器/便携 ZIP、macOS DMG/压缩包沿用同一桌面 staging 内容；
构建目录、安装目录及安装器/镜像冒烟检查验证 APK 与输入相同。纯 CLI 包不包含 APK。
伴侣 App 当前版本为 0.1.15，不随桌面版本降级或改版本码。

需要由仓库维护者配置以下四个 **Actions repository secrets**：

- `ANDROID_KEYSTORE_BASE64`：固定发布 keystore（JKS 或 PKCS12）的 Base64 编码；编码不是加密。
- `ANDROID_KEYSTORE_PASSWORD`：keystore 密码。
- `ANDROID_KEY_ALIAS`：该 keystore 中发布密钥的 alias。
- `ANDROID_KEY_PASSWORD`：发布私钥密码；PKCS12 通常与 keystore 密码相同。

这是 **Android 应用签名**，不是桌面安装器代码签名，也不是 APK 的 SHA-256 校验和。
必须安全备份并在后续版本沿用同一密钥；覆盖已有 App 还要求与已安装 APK 的签名一致。
已有 debug/其他签名安装不会被自动卸载，也不会通过更换签名绕过 Android 的更新校验。
本流程不会自动创建临时发布密钥，不把 keystore/密码写入仓库或 artifact；
临时 keystore 为私有权限，签名完成或失败后删除。不要在聊天、工作流日志或命令参数里粘贴密码。

缺少/错误的签名凭据、错误包名、debuggable APK 或签名校验失败都会阻止正式打包，
不会退回 debug/unsigned，也不会悄悄省略 APK。PR（包括同仓库 PR）只构建并测试 unsigned release，
不读取发布 secrets、不向桌面包分发 unsigned APK；因此 PR 桌面打包检查允许不带 APK。
实际正式发布仍需配置上述 secrets 并运行标签工作流验证，主机 fake 测试不等于真实发布签名或真机安装验收。

## 验证边界

`gui_logic` / `gui_window` 使用 fake ADB 覆盖目标固定、无线目标优先、USB 序列号回退、
安装更新与失败、缺包、打开错误、精确授权组件匹配、重复操作、语言切换、设置保存及退出等待。
`android_usb_disconnect` 另外用真实 Java 状态机覆盖首次 sticky 状态、HID-only 断开、
重复及乱序广播、立即断开处理、快速重新枚举也暂停、连续多次插拔与服务重绑定。
同一测试还覆盖多播放器暂停策略，包括多个播放/缓冲会话、空列表、跳过暂停会话及异常后继续。
状态策略额外覆盖固定状态校验、15 秒过期边界、续报及重启失效；`companion_status` 用
fake ADB/桥接验证握手事件才显示连接、续报、正常断开、无线目标优先、无目标不回退、
离线不阻塞 HID、旧检查回调丢弃及命令超时。未访问手机，广播权限与 ROM 后台投递仍需真机验收。
需要 JDK；没有 JDK 时显式跳过。以上测试不访问 USB、系统蓝牙或真实手机。

授权设置包含组件名**不等于** Android 已绑定通知监听服务，也不代表拔出暂停已验证。
当前 AOA HID 主路径不执行 accessory-mode 切换，因此不能只依赖 `USB_ACCESSORY_DETACHED`。
Redmi K20 Pro / Android 14 已确认发出 `USB_STATE`，旧版 0.1.0 没有进入暂停逻辑；
新版仍需安装后实测，其他 ROM 的平台广播投递与播放器响应不作保证，不支持 BLE 断开暂停。
USB 重新枚举和快速拔插的短暂断开也会暂停；USB 重连不会撤销暂停请求，只有显式开启的真实
Deskflow 连接自动播放功能可能随后请求恢复所选播放器。
立即处理表示不增加人为等待，仍受系统广播投递与播放器响应耗时影响。
原有音频断开时的 ADB `media_session dispatch pause` 路径保持不变。

## 鼠标中键 Home / 右键 Back（当前桌面：无需伴侣应用）

桌面「中键功能」选择「返回安卓桌面」后仍通过 HID 键盘发送 Home 组合键。桌面「右键功能」选择「安卓返回键」后通过 HID 鼠标侧键发送 Back，Android 输入系统会将该侧键映射为系统返回键。
Home 对应 HID Left GUI / Android Meta；不是普通键盘 Home，也不是由伴侣 App 拦截。
**不需要安装/更新 APK、开启无障碍服务、通知使用权或 ADB。** 两项仍独立按设备保存，默认普通鼠标按钮。
USB、Linux BLE、Windows BLE 共用核心，macOS 支持 USB；绝对指针报告包含兼容 Android 17 的相对轴字段，BLE 注册和 IPC 会同步使用新报告长度。

中键 Home 首次按下发送完整的 Meta 组合键序列。右键 Back 发送标准 HID 鼠标侧键按下和释放，
Android 17 会将其映射为 `KEYCODE_BACK`。鼠标松开与重复按下不会额外触发，长按不会让后续输入一直带 Win。
右键侧键状态会在切出、重置、键盘屏障取消和关闭时释放。

`bridge_transport` 覆盖绝对/相对模式、Home 报告顺序、Back 侧键报告、真实键/修饰键保留、按住鼠标时继续打字、
双按钮独立、重复去重及退出清理。
GUI回归检查双语选项、设备隔离、自动连接和设置恢复。离线通过不等于手机系统动作验收；
用户须在支持上述快捷键的 ROM 上实测。无需停用或卸载已有伴侣应用，其其他功能不受影响。

2026-11-05 用户确认旧版系统快捷键路径使用正常。本次 Android 17 兼容报告仍需在 K20 Pro 上实测，
不代表所有 ROM、macOS/Windows 或 BLE 路径均已完成真机验收。
