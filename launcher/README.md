# 跨平台启动器

启动器不依赖原版游戏数据或 Vulkan 初始化。游戏宿主留在 `game/ports/`；
启动器的界面、业务逻辑、系统适配及测试放在与 `game/` 并列的本目录。

## 分层

- [core](core/) 只处理流程、导入、更新清单、校验和报告协议，不创建窗口或依赖游戏。
- [ui](ui/) 是首页布局、文案、主题与图标的唯一来源。布局值是设计坐标，原生控件负责缩放和安全区。
- [ports](ports/) 负责原生界面、系统权限、文件选择、持久化、下载和安装。平台文件夹独立于游戏宿主。
  [Apple 共用层](ports/apple/) 只编译一次进各自的应用，另有 [iOS 自签交接](ports/ios/)
  和 [macOS 文件操作](ports/macos/)。构建目标为 pal4_apple_launcher，不需要链接游戏。
- 游戏宿主保留渲染、输入和运行时采样。Apple 通过
  [launcher_bridge.mm](../game/ports/apple/launcher_bridge.mm) 在显示首页前准备上次中断记录，
  仅在玩家启动游戏后应用游戏设置。双向共享的是数据结构而非窗口、SDL 或渲染器。

## 外观

「关于」的主要贡献者、B 站个人空间和移植招募文案来自 [home.json](ui/home.json)，
特别鸣谢和测试反馈名单仍从项目 README 生成。Android 以可点击的贡献者卡片呈现，
保留仓库入口、QQ 群号复制和第三方许可说明。更新后运行 `python launcher/ui/generate.py`。

首页标语为「开源免费，玩家共创，请使用正版游戏数据游玩儿」。右上角的主题按钮
显示当前选择，点击按 **Auto（跟随系统）→ 太阳（浅色）→ 月牙（深色）→ Auto** 切换。
按钮尺寸固定。太阳和月牙共用 24 单位的矢量轮廓，不依赖系统表情字体；
中文模式名保留给辅助功能使用。
初次使用跟随系统，无法读取系统偏好时使用深色。手动选择在下次启动时仍然生效，
不随系统变色，也不影响游戏画质、场景昼夜和存档。

两套主题共用页面和布局。持久化的是选择（0 跟随、1 浅色、2 深色），
不是当前屏幕上的颜色。适配层负责读取系统偏好和接收变化，共享层将选择解析成调色板。
未知选择按跟随系统处理。修改主题时需一并检查按钮悬停、焦点、按下、进度和崩溃提示状态。

| 入口 | 跟随的系统偏好 | 选择的保存位置 |
|---|---|---|
| Android | 系统深色模式（`uiMode`） | 启动器私有偏好 `pal4_launcher/theme_mode` |
| iOS / macOS | UIKit 外观 / AppKit 有效外观 | 应用的 NSUserDefaults：LauncherTheme |
| Windows VK | Windows 的应用模式（`AppsUseLightTheme`） | `HKCU\Software\OpenPAL4\Launcher` 的 `Theme` |
| Switch | 主机主题，唤醒或回到前台时重新读取 | `sdmc:/switch/pal4-vulkan/launcher-theme.txt` |
| 桌面 Linux | 桌面门户的配色偏好，兼容 GNOME GSettings | 数据目录 `pal4/launcher.json` 的 `theme` |

Switch 可触摸右上角的按钮，或在启动器内按手柄 **Y**；首页也可用方向键选中后按 **A**。

## 维护界面

- [ui/home.json](ui/home.json) 定义 PC Mod 管理器配色、卡片顺序、桌面端替换项、
  标题、声明、链接、支持群、帮助及提示周期。以 1280×720 为基准，Windows 与
  Switch 共用矩形和命中区域，Android 与 Linux 的原生控件按屏幕和字体重排。
- [ui/generate.py](ui/generate.py) 从上述配置和[项目鸣谢](../README.md#鸣谢)生成
  C++、Java 和 Python 定义。修改后在仓库根运行 `python launcher/ui/generate.py`
  并一并提交生成文件；客户端不需要读取 JSON、README 或联网获取鸣谢。
  Switch 的[项目二维码](ports/switch/gitee_qr.h)指向 Gitee，不是 QQ 群邀请链接。
- 关于页分别显示核心版本、当前 Port 版本、构建日期及可取得的 Git 提交号；没有版本元数据时
  不把其他平台的版本号当作本机版本。Android、Apple、Switch、Windows、Linux 各自负责
  文件选择、进程、权限和图形控件。没有桌面环境的 R36S 保留脚本入口。

## 版本与更新范围

[版本目录](versions/)里的每个文件只有一行。核心版本表示包内共享运行时的版本，
不是所有客户端共同追赶的目标。首页展示移植版本时使用具体平台名，例如 Android 首页上行显示 Core 和核心版本，下行显示 Android 和 APK 版本。

| 改动 | 发版前调整 | 更新提示 |
| --- | --- | --- |
| 只修 Android | `android.txt` 和单调递增的 `android-code.txt` | 仅已安装更低 versionCode 的 Android |
| 只修 Switch 或 Windows VK | `switch.txt` 或 `windows.txt` | 仅对应端的旧版本 |
| 只修 iOS 或 macOS | 分别更新 `ios.txt`、`ios-code.txt` 或 `macos.txt`、`macos-code.txt` | 启用更新后只比较对应渠道构建号；两种 Mac 架构共用版本、分开下载 |
| 只修 Linux | `linux.txt`（未正式编号时为 dev） | 手动更新，不弹其他端通知 |
| 共享运行时升级 | `core.txt`，以及本次实际发布的每个端各自的版本和构建号 | 未发新包的端不提示 |

同一核心可对应多个端版本。各端只查询自己的更新通道；发布时 `versionName`
仍是本端版本，`portVersion` 与它一致，`coreVersion` 只用于说明。旧清单没有后两项
也能读取，不推测其核心版本。不要为补字段而改写已发布的清单或重新使用旧标签。
例如 Android 从 0.1.28 升到 0.1.29 时，若核心仍是 0.1.28、Switch 仍是 0.1.4，
就只更新 Android 包和 `updates` 分支的 `android.json`；不生成新的 Switch 发布记录。

六端 VK 工作流在 `main` 上按路径自动构建；[Apple builds](../.github/workflows/apple.yml) 仍可手动重跑三个 Apple 目标。各自的端目录、启动器适配和版本文件只触发本端，
共享代码、共享构建配置或核心版本变更可触发多端验证。构建成功不等于推送更新；
只有新端版本的包发布并校验后才切换相应清单。

## 数据与更新

C++ 共享层不创建窗口、不发起 HTTP 请求，也不启动游戏。界面线程持有单个 `Flow`；
下载和导入在后台工作，结果由界面线程提交。检查更新只读清单，不能进入下载进度。
只有检查发现新版、展示详情、用户确认后才进入下载；校验成功后再交平台安装。
导入可接管后台检查，过期回调不应覆盖导入结果。失败保留离线入口。

| 入口 | 数据 | 更新渠道与交付 |
|---|---|---|
| [Android](../game/ports/android/README.md) | 系统文件选择器，content URI 顺序读取 | android.json，APK 比较 versionCode；系统安装器、受限时通知返回 |
| [iOS 和 macOS](../game/ports/apple/README.md) | 系统文件选择器，单独导入数据或存档 | 主仓自动构建按 ios、macos-arm64、macos-x86_64 检查；iOS 自签工具或分享，Mac 访达定位 |
| [Switch](../game/ports/switch/README.md) | SD 卡，兼容原来的资源和存档分离路径 | switch.json，NRO 校验、备份、替换，能自动重载时重载 |
| [Windows VK](../game/ports/windows_vulkan/README.md) | 选本机 gamedata，没有完整游戏包导入 | windows.json，ZIP 校验后暂存，用户手动安装；带参数启动绕过窗口 |
| [桌面 Linux](../game/ports/linux/README.md) | 选本机 gamedata，支持单独导入存档，命令行兼容包导入 | 发行包手动更新；带参数启动保留原 CLI |

- `launcher_flow.h`：检查、详情、下载、安装和导入的状态转换及进度。Apple、Windows 和
  Switch 直接使用；Android 的 LauncherFlow 转发到同一实现。生命周期、文件选择、
  手柄按键、系统权限、安装回调等仍归平台层。
- `update_manifest.cpp`：解析至多 4096 字节的 UTF-8 latest.json，校验平台、版本、
  文件名、tag、大小、SHA-256 和发布说明。Switch 与 Windows 用三段数值版本比较。
  各端共用 Gitee 的 `updates` 分支，按渠道读取 `<channel>.json`，附件在相应 tag 的发行版下。
  旧版固定路径由兼容标签提供，见[发布和迁移说明](../docs/BUILDING.md#update-channels)。
  下载仅允许 HTTPS，禁止跨平台套用其他渠道。无清单不等于有更新。
- `data_import.cpp`：游戏包与存档包分别进入 ImportDataPackage 和 ImportSavePackage。
  共享 ZIP/ZIP64 顺序读取、清单、CRC 和 SHA-256 验证，支持取消。Android JNI 通过
  独立 libpal4_launcher 使用本层，不需要为导入加载 SDL 或图形引擎。
  存档独立打包见[制作器](../tools/portable/PAL4_DATA_PACKAGE.md)。
  .pal4save 不要求已有游戏资源；按数字槽号配对，默认跳过冲突。
  显式覆盖前为冲突槽位准备可回滚副本并保留原件于
  `save/.openpal4-save-backups/<批次>/`，其他槽位不动。若需恢复，退出游戏，
  从该批次取回同号存档与配图。完整包的附带存档永不覆盖原档。
- `DataReadinessError` 负责已安装资源的轻量检查，提示缺失或空的 CPK、资源目录、
  声音及 UI 标记文件、导入中断或读取权限问题。启动时不会为此重算整包哈希。

## 崩溃提醒

平台层在本地记录异常退出；正常退出不显示上传按钮。仅有待上报记录时启用
2.5 秒橙色呼吸提示。玩家主动操作后才提交，失败保留原记录，匹配回执后停止提示
并显示报告编号。不自动变更画质、Mod 或启动模式。
Android 保留原上报协议，其他图形启动器使用[共享接收协议](core/crash/crash_report.h)。
服务部署与存储策略见[接收器说明](../tools/portable/android_crash_receiver.md)。

## 验证

在仓库根执行，不启动游戏：

```sh
cmake -S launcher -B build-launcher -DBUILD_TESTING=ON
cmake --build build-launcher --config Debug --parallel 2
ctest --test-dir build-launcher -C Debug --output-on-failure
```

包含布局、生成文件、导入、清单及流程回归。具备私有接收器脚本的 Unix 主机
还会用临时目录和回环地址验证两种协议，不接触生产队列。

在 Windows VK 主机构建中构建并运行 pal4_launcher_flow_contract、
pal4_update_manifest_contract、pal4_data_import_contract、pal4_windows_launcher_contract。
测试使用合成内容，不需要服务器、原版存档或电视输出。

Android 另运行 `launcher/ports/android/tests/test-gitee-update-source.ps1 -AndroidJar <android.jar>`。
可选参数 `-NativeLibraryDir` 指向按主机平台编译的 pal4_launcher 动态库目录
（launcher/ports/android/jni 下的 JNI 入口和共享清单、导入实现，C++20，包含仓库根目录、
JDK include 及平台 JNI 头目录），可额外跑清单、生命周期、导入与回滚备份合同。
该测试使用制作器生成 .pal4data 和 .pal4save 合成包。主机测试不能替代真机
SD 卡权限、网络证书、NRO 重载、APK 覆盖确认及不同平台存档的游戏内加载验证。
