# deskflow-bridge

用电脑现有的键盘和鼠标控制安卓手机。鼠标滑过电脑屏幕边缘，就能在手机自己的屏幕上点击、滚动和打字；再滑回来即可继续操作电脑，**不需要把手机投屏到另一个窗口**。

[English](README.md) · [中文用户指南](docs/USER_GUIDE.zh-CN.md) · [最新版本](https://github.com/gh6497/deskflow-bridge/releases/latest)

## 操作演示

https://github.com/user-attachments/assets/81770cd8-706e-4a28-956f-393e6d192490

*手机画面通过 scrcpy 投屏录制，键鼠输入由 Deskflow Bridge 转发。*

> 本项目是连接 Deskflow 与 Android 的客户端桥接程序，不提供手机画面投屏，也不会把手机变成视频显示器。

## 它能做什么

- 让一套电脑键盘鼠标控制一台或多台安卓手机。
- 让每台手机在 Deskflow 中表现为一块普通的附加屏幕。
- 支持点击、拖动、滚轮、打字，以及中键 Home、右键 Back 和可选侧键手势。ADB＋UHID 与 BLE 在 Android 17 上均通过独立相对鼠标报告配合绝对指针实现滚轮；USB AOA 的 Android 17 滚轮仍需真机验证。Back 映射使用 HID 鼠标侧键。
- 通过 ADB 支持手动传输剪贴板文本、可选的自动同步、音频转发、手机截图和文件分享。
- 提供 Windows、macOS、Linux 的 Qt 图形界面，也提供命令行客户端。

## 下载

请从[最新 Release](https://github.com/gh6497/deskflow-bridge/releases/latest) 下载对应系统的桌面安装包：

- **Windows：** 安装程序或免安装 ZIP
- **macOS：** Intel 或 Apple Silicon DMG
- **Linux：** AppImage 或 Debian 安装包

需要另外安装 [Deskflow](https://github.com/deskflow/deskflow)。Deskflow Bridge 安装包包含自己的 GUI 运行库，以及适用时的 ADB；**不包含 Deskflow 本身**。

## 快速开始

![Deskflow Bridge 桌面 GUI](docs/screenshots/device-zh-CN.png)

1. 在持有键盘鼠标的电脑上安装并启动 Deskflow。
2. 在 Deskflow 中添加手机屏幕，并把它放在电脑屏幕旁边。
3. 启动 `deskflow-bridge-gui`。使用 USB 或 ADB 时，点 **「添加设备」** 选择连接方式。添加后这条配置的连接方式固定。
4. USB 或 ADB 设备在 **「添加设备」** 窗口中选择手机并设置尺寸。读取到 USB 产品名称或 ADB 设备型号时，窗口会建议显示名称和手机屏幕名称。确认屏幕名称与 Deskflow 布局一致，再点击 **「连接」**。接入 Deskflow 后，设备才会出现在列表中。蓝牙设备选择 **「添加设备 → 通过蓝牙添加…」**，再从手机配对或重新连接，可在共享服务窗口查看连接进度。
5. 将鼠标滑过设置好的屏幕边缘进入手机；滑回来即可返回电脑。

[图文用户指南](docs/USER_GUIDE.zh-CN.md)介绍下载安装、首次连接、权限、故障排查、附加功能和多设备配置；也可以阅读[英文用户指南](docs/USER_GUIDE.md)。

## 选择连接方式

| 方式 | 适合场景 | 手机端准备 | 说明 |
|---|---|---|---|
| **ADB＋UHID** | Windows 和已经使用 ADB 的用户 | 开启并授权 USB 或无线调试 | 使用普通 ADB 驱动，不需要替换为 WinUSB。Windows 新配置推荐使用。 |
| **USB AOA HID** | 只需要键鼠控制 | 不需要 ADB 或 USB 调试 | 类似 scrcpy OTG。Linux 需要 USB 权限；Windows 需要 libusb 可用的驱动。 |
| **Bluetooth LE HID** | Linux，或愿意尝试的 Windows 用户 | 在手机蓝牙设置中配对或连接电脑 | Linux 和 Windows 优先使用共享多设备服务（最多 8 台手机）；Linux 未通过多设备 BlueZ 核验时会自动回退到单设备仅 BLE 模式。macOS 暂无 BLE 后端。 |
| **手机本地 UHID** | 想让手机独立运行桥接 | 安装伴侣应用并启动 Shizuku | 手机通过 Wi-Fi 连接 Deskflow，并在本机创建 UHID 设备。当前属于实验功能。 |

ADB 只在 ADB＋UHID 以及音频、剪贴板、旋转跟随、文件分享等附加功能中需要。AOA HID 可以完全不开 USB 调试使用。

伴侣应用也可以在手机上独立运行桥接。打开 App 的「设置」页，进入「Deskflow 桥接」，新增或选择一条已保存的服务器配置，填写 Deskflow 服务端地址和屏幕名称，选择权限服务。只有需要 TLS、剪贴板共享或自动数字 PIN 解锁时，才展开「高级选项」。返回「概览」页后点击「连接手机桥接」。如果没有可用的服务端配置，概览页的操作会跳转到桥接设置。手机可以保留多条服务器配置。文本剪贴板默认开启，PIN 解锁默认关闭，使用手机本地锁定状态检查和 UHID 键盘通道。电脑仍运行 Deskflow Server，手机通过 TCP 直接连接服务端，键鼠输入路径不使用 ADB。详见 [Android 伴侣应用](docs/ANDROID_COMPANION.md#phone-native-uhid-bridge)。

## 可选功能

这些功能与基础键鼠通道相互独立：

- [音频转发](docs/AUDIO.md)
- [手动和自动传输剪贴板文本](docs/CLIPBOARD.md)
- [手机截图和文件分享](docs/FILE_SHARING.md)
- [Android 伴侣应用](docs/ANDROID_COMPANION.md)

## 重要限制

- 必须有 Deskflow server；本项目不替代 Deskflow 的服务端。
- Android 物理键盘建议使用**英语（美国）**布局，其他布局只做部分修正。
- 默认指针使用绝对 HID 坐标。ADB＋UHID 和手机端伴侣的 UHID 路径会根据 Android 鼠标速度和 UHID 光标缩放补偿相对模式报告，并保留边缘校准。这仍是开环模型，实际兼容性取决于手机型号、Android 版本和 ROM。Linux 和 Windows 的 BLE 把左键点击和拖动作为单指触屏输入。「Android 指针配置」把 HID 工具和坐标映射集中在一个设置中。自动模式通过 ADB 在注册 HID 前读取 Android API，API 1～29 使用旧版指针配置，API 30 及更高版本使用标准指针配置。没有 ADB 时，自动模式使用标准指针配置。
- Windows BLE 是实验功能；Linux BLE 也有额外的 BlueZ、生命周期和蓝牙适配器要求，请看[交接文档](docs/LINUX_BLE_HANDOVER.md)。
- Windows 安装包和 macOS DMG 可能尚未签名或公证。运行前请确认下载来源是本仓库。
- 当前支持键盘和鼠标输入，不支持游戏手柄或视频输出。

## 从源码构建

命令行核心使用 C11 和 CMake，GUI 为可选组件，使用 Qt 6.8+。

```bash
cmake -S . -B build -DOTG_PROFILE=full -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

依赖、各平台构建、打包、架构、协议、测试和发布流程请看[开发指南](docs/DEVELOPMENT.zh-CN.md)。

## 项目状态

核心 Deskflow 协议和 HID 桥接已经实现，并有离线回归测试覆盖。USB、UHID 和 BLE 的兼容性仍会受到操作系统、Android 版本、手机型号、USB 驱动和蓝牙协议栈影响。欢迎在 [Issues](https://github.com/gh6497/deskflow-bridge/issues) 中报告真实设备上的成功和失败结果。

反馈问题时请尽量提供：

- 电脑操作系统和架构；
- 手机型号和 Android 版本；
- 连接方式，以及是否开启 ADB；
- Deskflow 版本；
- 相关 GUI 或命令行日志，并删除隐私信息。

## 参与贡献

欢迎提交 Bug、兼容性测试结果、文档改进和 Pull Request。请先阅读[开发指南](docs/DEVELOPMENT.zh-CN.md)；涉及用户可见行为时，请同步维护中英文 README 和用户指南。

## 许可证

Apache-2.0。详见 [LICENSE](LICENSE) 和 [THIRD_PARTY.md](THIRD_PARTY.md)。
