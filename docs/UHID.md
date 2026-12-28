# ADB＋UHID 键鼠连接

`--transport uhid` 通过 ADB/scrcpy 控制连接，在 Android 内核创建 HID 键盘、绝对指针和滚轮鼠标。
Linux、Windows、macOS 共用 `src/uhid.c`；不调用 libusb，不使用 Android SDK 按键注入。
Windows 使用正常 Google/厂商 ADB 驱动，无需为 AOA 替换 USB 接口驱动。

## 手机本地 UHID 模式

伴侣 App 还提供实验性的手机本地桥接。它复用 `src/deskflow_client.c`、`src/bridge.c`、
`src/keymap.c` 和传输回调接口，在 Shizuku UserService 中运行共享 C 引擎，并由
`platform/android/uhid_local.c` 直接写入手机 `/dev/uhid`。电脑继续运行 Deskflow Server，
手机通过普通 TCP 连接服务端。该路径使用 `IAndroidBridgeService` AIDL 控制引擎生命周期，
普通 APK 只负责配置和前台通知。

当前手机构建支持键盘、相对或绝对指针、按钮、滚轮、唤醒报告、Home/Back 映射、服务端 TLS 指纹校验、可选自动旋转、可选双向纯文本剪贴板和可选数字 PIN 解锁。伴侣首页可单独关闭剪贴板同步，默认开启，自动 PIN 解锁默认关闭。
手机端暂未提供客户端证书。自动 PIN 解锁由伴侣前台服务查询 Android 锁定状态，并通过本地 UHID 键盘发送，不使用 ADB 注入。它要求 Shizuku shell 能够读写
`/dev/uhid`，不同 Android ROM 的 SELinux 策略可能拒绝该访问。

## 使用要求

- USB 连接须开启 USB 调试并授权电脑；也可使用已配对的无线 ADB 连接。
- 目标必须显式指定为 `--adb-serial`，不接受 `--serial` 或 BLE 选项，不选择任意在线手机。
- Android shell 必须能以读写方式打开 `/dev/uhid`。启动会先检查字符设备并实际打开，
  权限或内核不支持时终止；scrcpy-server 的诊断进入桥接 stderr/GUI 日志。
- 无需 root、无障碍、投屏或安装伴侣 APK。伴侣文件分享等功能仍按原规则主动启用。
- 需要匹配版本的 scrcpy-server。当前随包提供 5.0.1；核心不依赖 SDL/FFmpeg/Qt。

## GUI

选择「ADB＋UHID」，开启并授权 USB 调试，然后「刷新设备」。此模式在三平台均调用
`adb devices -l`，选择设备后把序列号填入 **ADB 目标**，通过同一目标读取尺寸与方向。
未授权/离线设备提示相应状态；多设备需显式选择，也可手动填写 USB ADB 序列号或无线地址。
读取尺寸失败时可手动填写，连接仍会再次校验所选目标的在线状态。

此模式下 ADB 必须开启，USB AOA 序列号和 BLE 设置隐藏；保留指针模式、
Home/Back、侧键手势、移动倍率、可选音频/剪贴板/跟随旋转及伴侣操作。UHID-only 也可跟随旋转。
配置按设备保存；同一 ADB 目标不能同时建立两个 GUI UHID 会话。
Windows 新配置默认选择 UHID，旧配置不会自动迁移到另一种传输。Linux/macOS 默认仍为 AOA。

「绝对坐标（普通鼠标，实验性）」对应 CLI 的 `--mouse-mode absolute-mouse`。它用 HID Puck 让兼容的 Android 系统按普通鼠标处理绝对坐标。K20 Pro 的 Android 15 已验证光标准确定位。旧系统可能仍按相对位移移动光标，可切回默认模式。

「绝对坐标（触屏点击，实验性）」对应 `--mouse-mode absolute-touch`。左键的点击与拖动转换为独立的单指 HID 触屏报告，移出、旋转或结束会话时释放触点。滚轮和其它普通鼠标按钮仍走鼠标。两种实验模式在切入时创建鼠标，切出时先释放并结束悬停，再销毁鼠标。这样 Android 可立即移除对应光标。

Android 17 的绝对 Digitizer/Puck 虽然能在 evdev 收到 `REL_WHEEL`，但其 `TouchInputMapper` 不会把该事件交给应用滚动。所有非相对模式在首次滚动时另建 ID=5 的 `Deskflow UHID wheel` 标准 Mouse：原绝对指针继续发送坐标和按钮，但清除其中的滚轮字段；独立鼠标只发送零相对 X/Y 和原始 Wheel/AC Pan。这样 Android 使用 `CursorInputMapper` 处理滚动，不会重复消费滚轮。实验模式切出时销毁该滚轮设备，下次需要时重建；普通绝对模式随会话保留它。相对鼠标模式仍使用原设备，不增加 ID=5。

**有线插入自动连接（GUI）**：选择 USB ADB 序列号，勾选「USB 插入时自动连接此设备」（默认关闭），
手动连接至「已连接」。程序运行期间（包括托盘）每 2 秒通过 `adb devices -l` 检查已授权的在线设备，
启动时已插入也能接入。只使用该 UHID 配置成功连接过的 ADB 序列号；同名 AOA 配置、无线地址、mDNS 服务、
模拟器、离线/未授权设备及重复序列号均不会触发。连接失败或手动断开后不在原连接上循环重试。
新 ADB 连接按 `transport_id` 区分；旧版 ADB 没有此字段时，需让程序观察到设备消失后再插入。
仅检测列表，不调用 libusb、不配对或主动连接无线 ADB。

## CLI 与构建

默认 `BUILD_UHID=ON`，`OTG_PROFILE=full` 也启用它。可用 `-DOTG_PROFILE=manual -DBUILD_UHID=OFF` 关闭；
单独启用 UHID 不需要音频、剪贴板、ALSA 或 BLE。安装和 GUI 构建目录均包含匹配 server/版本文件。
CLI 默认仍为 `--transport usb`，使用 UHID 时明确选择：

```bash
./build/deskflow-bridge --transport uhid --adb-serial PHONE_ADB_SERIAL \
  --scrcpy-server ./third_party/scrcpy/scrcpy-server-v5.0.1 --scrcpy-version 5.0.1 \
  --host 127.0.0.1 --port 24800 --name android --width 1080 --height 1920
```

Windows 使用 `deskflow-bridge.exe` 和对应文件路径；GUI 自动定位包内 ADB/server。
可追加 `--clipboard`、`--audio`（Linux/macOS/Windows）、`--auto-rotate`。
无线目标 `host:port` / `[IPv6]:port` 沿用现有策略：检查在线状态，必要时仅对该目标执行一次
`adb connect` 后重新校验；不自动配对、切换目标、断开其他 ADB 连接或重启 ADB server。

## 协议与生命周期

- `src/bridge.c` 继续生成原有键盘和绝对数位板描述符/报告；UHID 仅封装 scrcpy
  `UHID_CREATE=12`、`UHID_INPUT=13`、`UHID_DESTROY=14`。键盘 ID=1，指针 ID=2，唤醒设备 ID=3，
  触屏 ID=4，Android 17 兼容滚轮设备 ID=5。滚轮设备使用 scrcpy 的标准 5 字节 Mouse 报告，
  只承载零位移及纵横滚动；其创建、输入、销毁与相邻指针报告保持顺序。
- scrcpy 使用 `BUS_VIRTUAL`，Android 通常把 UHID 键盘视为内部设备；普通移动或 Enter
  不一定能触发外接设备的唤醒策略。每次 Deskflow `CINN` 先给独立 System Control 设备发送
  System Wake Up（Generic Desktop usage `0x83`）按下/释放，映射为 Linux `KEY_WAKEUP=143`
  和 Android `KEYCODE_WAKEUP`。只唤醒、不切换电源、不向应用输入字符，不依赖 PIN 开关、
  SDK `INJECT_EVENTS` 或投屏；注册/重连本身不发唤醒按下。GUI PIN 解锁随后按已有锁屏
  检测和延时解锁流程执行：默认用空格键打开 PIN 输入界面，可按设备改用上滑（CLI：`--unlock-with-swipe`），
  再发送 PIN 和 Enter。未知/未锁定状态不发送 PIN；切出取消待执行解锁。
- 默认保持绝对定位、悬停、拖拽、滚轮和导航快捷键。相对模式仍可选择，也仍受 Android 加速影响。
- 每个会话只有一个 scrcpy-server/ADB forward。音频使用独立 socket，UHID 与剪贴板共用
  同一控制 socket 和读写器；不开剪贴板时关闭手机剪贴板自动同步。
- 非阻塞发送，64 条有界 HID 队列。两种实验模式下，等待鼠标就绪或控制通道积压时，
  相邻且状态不变的绝对移动或拖动报告只保留最新坐标。按键、按钮、悬停范围、触点按下与抬起、
  滚轮、设备创建与销毁和剪贴板消息保持原顺序，部分发送的消息不交错。
  socket 开启 TCP_NODELAY。队列溢出或写入超时结束连接，不无限积压输入。
- 接收端处理剪贴板、ACK 及 UHID_OUTPUT（键盘 LED）分片；LED 不改变 Deskflow 的按键状态。
  剪贴板 ACK 超时只关闭共享策略并释放被屏障等待的按键，UHID 仍可用；控制 socket 断开则
  必须停止 Deskflow，让鼠标返回电脑。可手动重连；勾选上述开关的有线设备也可在重新插线后自动接入。
- 断开时先结束指针范围、释放键盘及唤醒键，再销毁仍注册的 UHID 设备。待发消息最多排空 500ms，然后关闭
  socket 并清理自己启动的进程/forward。server 收到 EOF 也会销毁该连接的设备。
  ADB 掉线时无法承诺释放报告送达，手机端设备销毁负责最终清理。
- ADB 启动与部分 Deskflow 握手均响应取消；Windows 仍沿用 GUI stdin/EOF 生命周期，不常驻 GATT。
- 官方 scrcpy 协议没有 UHID_CREATE 成功 ACK。`uhid-ready` 表示描述符已提交到控制通道，
  GUI「已连接」还需完整 Deskflow DSOP 握手；不等于手机 ROM 已验收输入效果。

## 回归验证

`uhid_protocol` 使用真实本地 socket 与 bridge，检查描述符、仅唤醒按键、重复唤醒与真实按键隔离、绝对坐标、键盘/鼠标释放、
切入时高频移动和拖动的合并与滚轮顺序、分片发送与 LED/剪贴板混合解析、ACK 超时、EOF、队列背压和写入超时。
`uhid_cli` 在 POSIX 使用真实 CLI＋fake ADB/scrcpy/Deskflow，覆盖纯 UHID、共享附加功能、
断线、拒绝连接、部分握手取消、设备权限失败与启动取消；还模拟息屏设备验证进入先唤醒、
重入再次唤醒、锁定后以上滑或空格键打开 PIN 输入界面并发送测试 PIN、未锁定/未知状态不输入 PIN、
切出取消解锁，不访问硬件。
Qt 测试覆盖参数传递、目标隔离、设备发现、配置保存、国际化和下拉框双向滚轮/键盘操作。

以上离线测试不代表 Windows/macOS 真机或所有 Android ROM 已验收；实际使用时需验证悬停、
四角、拖拽、滚轮、导航、切屏和拔插恢复。

2026-11-16 用户在当前 Linux＋手机环境确认：更新后 UHID 息屏切入可以点亮屏幕，
并完成自动解锁。此次确认仅覆盖该环境的唤醒/解锁流程，不外推其他 ROM 或 Windows/macOS。

2026-12-08，使用独立模拟 Deskflow 服务端和真实新二进制验证 Android 17（API 37）：
Pixel 10 x86_64 模拟器的设置页面在绝对悬停与独立滚轮设备同时工作时实际滚动；
Redmi K20 Pro 的标准滚轮节点产生纵横 `REL_WHEEL`，EventHub 分类为 `CURSOR`，
InputReader 登记 `VSCROLL/HSCROLL` 并选择 `CursorInputMapper`。直接 UHID 对照还确认，
仅向原绝对 Puck 发送 `REL_WHEEL`（包括附带相对 X/Y 的版本）不能让 Pixel 设置页面滚动。
这些结果覆盖 Linux 主机上的 ADB＋UHID，不代表 AOA/BLE 已解决同类问题，也不外推其他桌面系统或 ROM。
