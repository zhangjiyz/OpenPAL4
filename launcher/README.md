# 跨平台启动器

启动器不依赖原版游戏数据或 Vulkan 初始化。游戏宿主留在 `game/ports/`；
启动器的界面、业务逻辑、系统适配及测试放在与 `game/` 并列的本目录。

## 音频资源归档

Steam 下载、Windows VK 内置导出、独立 DataMaker、Android 离线包和局域网共享使用同一套音频布局：
`gamedata/PALSound.cpk` 收纳 7,101 个 MP3/WAV，`gamedata/Music.cpk` 收纳 73 个 SMP。
保留原始数据，不转码；目标是减少文件数和安装开销，不是缩小音频体积。
85 个发行版 CPK 的清单保持不变。两个派生包另有固定 SHA-256，不能互换或替代原版 CPK。
Windows VK 和独立工具都可生成可选含存档的 `.pal4data`，存档不放进音频包。

- 已安装的散文件、旧版数据包及仅打包音效的旧布局仍可使用，无需先转换。新的游戏数据包需用支持 Music.cpk 的版本导入。
- 每类音频在单份包中只能出现一种形式。旧设备升级后，原目录可与已验证归档并存；打包或共享时优先选择归档，不删除历史文件。请勿把旧散文件当作新归档内资源的覆盖层。
- 从散文件制作或发送时，为两个临时包额外预留约 866 MiB；在安卓上还需保留下载缓存和正常安装暂存空间。局域网发送结束后清理此次临时包，不直接修改源游戏目录。

[原生写入器](core/import/audio_cpk.h) 与 [Python 写入器](../tools/portable/package_sound.py) 按小写 ASCII 叶名的原版索引键排序；RST v1 平面目录，原始字节后接小写叶名和单个 NUL。归档名、成员数和摘要见[派生目录](core/import/audio_catalog.h)。更新格式时须核对两端输出字节和游戏读取，不要把派生摘要写入发行商的 85 项清单。

本地验收可将含高清界面的新包路径作为 `pal4_data_import_contract` 唯一参数；另用 `pal4_lan_contract GAME_ROOT SAVE_DIR` 验证传输（独立临时目录，源存档需有 1.dat 与 1.png），并用 `pal4_music_asset_contract PACKED_GAMEDATA LOOSE_GAMEDATA` 比对所有曲目。

## 分层

- [core](core/) 处理流程、导入与存档导出、[局域网互传与存档同步](LAN.md)、恢复点探测、更新清单、校验和报告协议，不创建窗口或依赖游戏。
- [ui](ui/) 定义首页共享布局规则、文案、主题与图标，生成各端使用的常量和函数，不生成整棵原生控件树。
- [ports](ports/) 负责原生界面、系统权限、文件选择、持久化、下载和安装。平台文件夹独立于游戏宿主。
  [Apple 共用层](ports/apple/) 只编译一次进各自的应用，另有 [iOS 自签交接](ports/ios/)
  和 [macOS 文件操作](ports/macos/)。构建目标为 pal4_apple_launcher，不需要链接游戏。
- 游戏宿主保留渲染、输入和运行时采样。Apple 通过
  [launcher_bridge.mm](../game/ports/apple/launcher_bridge.mm) 在显示首页前准备上次中断记录，
  仅在玩家启动游戏后应用游戏设置。双向共享的是数据结构而非窗口、SDL 或渲染器。

## 外观

「关于」的主要贡献者、B 站个人空间和移植招募文案来自 [home.json](ui/home.json)，
特别鸣谢和测试反馈名单仍从项目 README 生成。Android、iOS 和 macOS 以可点击的贡献者卡片呈现，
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

## Android、iOS 和 macOS 的共用部分

- [home.json](ui/home.json) 统一首页行序、横竖屏分界、边距、文案和配色。Android 用原生布局，
  Apple 用 [adaptive_home.h](ui/adaptive_home.h) 排列相同的行。内容可滚动，崩溃提示和页脚固定。
  有有效恢复点且游戏数据就绪才显示「继续游戏」，它不会替代「启动游戏」。
- [settings.py](ui/settings.py) 唯一定义画面、操作、调试的顺序、说明、枚举值和选项。
  新增设置时同步绑定 Android 的 LauncherSettingsDialog 和 Apple 的
  [apple_settings_model.h](ports/apple/apple_settings_model.h)，并接通游戏端。选项写真实值，不写列表下标。
  两个 Apple 平台共用 [apple_settings.mm](ports/apple/apple_settings.mm)，编辑草稿，保存后应用。
- [pad_spec.py](ui/pad_spec.py) 统一触屏按键的三组动作、名称、图标 ID、交互提示和默认映射。
  生成器更新 iOS 目录表和 Android 两个 Java 文件中的标记段。编辑器分别调用原生 UI，
  游戏共用 [mobile_virtual_pad.cpp](../game/app/sdl/mobile_virtual_pad.cpp) 进行按键分发和切页失效处理。
- 修改上述定义后统一运行 `python -B launcher/ui/generate.py`。打包前的 `--check` 会检查全部输出，
  不会自动覆盖提交中的差异。布局测试使用临时改动验证 C++ / Java 绑定，不只检查截图或文件时间。
  `cmake -S launcher -B build/launcher`、`cmake --build build/launcher -j4` 和
  `ctest --test-dir build/launcher --output-on-failure` 可在非 Apple 主机测试布局、设置、存档往返和导航。
  UIKit / AppKit 与设备生命周期仍需对应 Apple 构建和设备测试。

## 维护界面

- 六个图形入口（Windows、Linux、Android、iOS、macOS、Switch）读取同一份
  [ui/home.json](ui/home.json) 的生成结果。调整首页时只改 `layout.header`、`layout.rows`、
  `actions`、`versionLines`、`dataMenu` 和 `colors`，不要在某个原生入口另排一套按钮。
  首页包含 Core / 平台双行版本、主题与更新、声明、启动和设置、「数据与存档」整行、
  状态、待提交崩溃报告及页脚。数据与存档的二级选项按语义绑定，不按按钮序号判断业务。
- [布局编译器](ui/home_layout.py) 从行高、间距、边距和行内顺序推导 1280×720 基准矩形，
  同时输出原生重排所需的行序。Windows、Apple、Switch 从同一组控件生成绘制区域或命中区域；
  Apple 和 Switch 还共用[手柄焦点导航](ui/home_navigation.h)。Android 按安全区和字号折行，
  Linux 使用 Tk 网格，二者都从生成的行模型装配控件。
- 平台只选择能力、绑定行为和实现原生控件。例如 iOS 无退出操作，由公共层重新分配页脚；
  Android 另有存储位置切换；三端都支持后台继续游戏；Windows、Linux 可选择游戏目录；
  Switch 支持 SD 卡本地导入和局域网互传。更换原生文件选择器不需要修改公共布局。
  添加新控件种类或行为时，先定义它的绑定和可见性，再更新各适配端；未知、重复、遗漏、
  越界和重叠的布局不会生成。
- [ui/generate.py](ui/generate.py) 从上述配置和[项目鸣谢](../README.md#鸣谢)生成
  C++、Java 和 Python 定义。修改后在仓库根运行 `python launcher/ui/generate.py`
  并一并提交生成文件；运行 `python -B launcher/ui/generate.py --check` 和
  `python -B launcher/tests/test_home_layout.py`。后者在临时模板里交换行、调换按钮和导入选项，
  修改边距、配色及版本格式，检查三种绑定是否随之变化。两个检查均已纳入 CTest 和 VK、Apple 打包前检查。
  有 JDK 时编译并执行测试布局的 Java 绑定，Linux 上有 C++20 编译器时还会验证调序后的触摸和手柄映射。
  客户端不需要读取 JSON、README 或联网获取鸣谢。
  Switch 的[项目二维码](ports/switch/cnb_qr.h)指向 CNB，不是 QQ 群邀请链接。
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

## 桌面更新渠道

Windows VK、桌面 Linux 和 macOS 启动器启动时检查本端版本。玩家确认后下载、校验、安装并重启。
旧版若仅能下载或根本没有更新入口，第一次仍须手动安装新包。
桌面包使用本地游戏数据，不要求连接 Steam。三个桌面端在游戏内共用 F10 面板。点击整行即可切换选项，金色圆角方框中的对勾表示已开启，空框表示关闭。

Windows 与 Linux 按各自端版本比较。x64 保留 windows.json 和 linux.json，Linux x64 包名保持 OpenPAL4-Linux-x86_64.tar.gz。
原生 ARM64 使用 windows-arm64.json、linux-arm64.json。更新器校验清单、文件名及包内 PE/ELF，不能用改名方式跨架构安装。
发布时将同一构建的包及清单上传两站，运行 python tools/ci/promote_update.py linux linux.json
以校验并推进该渠道；不影响其他端的清单。桌面 Linux 和 R36S 不能交叉安装。

## 数据与更新

C++ 共享层不创建窗口、不发起 HTTP 请求，也不启动游戏。界面线程持有单个 `Flow`；
下载和导入在后台工作，结果由界面线程提交。检查更新只读清单，不能进入下载进度。
只有检查发现新版、展示详情、用户确认后才进入下载；校验成功后再交平台安装。
导入可接管后台检查，过期回调不应覆盖导入结果。失败保留离线入口。

| 入口 | 数据 | 更新渠道与交付 |
|---|---|---|
| [Android](../game/ports/android/README.md) | 系统文件选择器，content URI 顺序读取 | android.json，APK 比较 versionCode；系统安装器、受限时通知返回 |
| [iOS 和 macOS](../game/ports/apple/README.md) | 系统文件选择器，可导入数据、导入和导出存档 | 主仓自动构建按 ios、macos-arm64、macos-x86_64 检查；iOS 自签工具或分享，Mac 校验并自动安装重启 |
| [Switch](../game/ports/switch/README.md) | 本地数据包和存档包，沿用分离路径 | [HOME NSP](../tools/switch_home/README.md) 首次部署；switch.json 提供主 NRO 自动更新，支持关闭及手动检查 |
| [Windows VK](../game/ports/windows_vulkan/README.md) | 直接使用本机 gamedata，可从「数据与存档」导出 .pal4data，无需导入或另装制作器 | windows.json / windows-arm64.json，点击“下载并安装”后校验 ZIP、替换程序并重启启动器；带参数启动绕过窗口 |
| [桌面 Linux](../game/ports/linux/README.md) | 选本机 gamedata，支持单独导入存档，命令行兼容包导入 | linux.json / linux-arm64.json，图形启动器校验后自动安装重启；带参数启动保留原 CLI |

- `launcher_flow.h`：检查、详情、下载、安装和导入的状态转换及进度。Apple、Windows 和
  Switch 直接使用；Android 的 LauncherFlow 转发到同一实现。生命周期、文件选择、
  手柄按键、系统权限、安装回调等仍归平台层。
- `update_manifest.cpp`：解析至多 4096 字节的 UTF-8 latest.json，校验平台、版本、
  文件名、tag、大小、SHA-256 和发布说明。Switch 与 Windows 用三段数值版本比较。
  各端优先读取 CNB 的 `updates` 分支，失败时回退到 GitHub，按渠道读取 `<channel>.json`，附件在相应 tag 的发行版下。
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
Windows 还可构建 pal4_windows_install_driver，运行 CTest 的 pal4_windows_update_install。
也可直接用 launcher 独立构建这些测试。测试使用合成内容和临时目录，不需要服务器、
原版存档或电视输出。更新测试重启的是测试程序，不是玩家的游戏。

Windows 的可选实装回归（仅测试程序，非游戏命令行）：用
`pal4_windows_launcher_contract --export-data <原版gamedata目录> <官方高清UI目录> <新文件.pal4data> [--with-saves]`
调用启动器的后台导出任务，再用
`pal4_windows_launcher_contract --verify-data <文件.pal4data> <不存在的测试目录>`
通过共享导入器回读并检查数据是否就绪。不要用玩家目录作为回读目标。

Android 另运行 `launcher/ports/android/tests/test-android-update-source.ps1 -AndroidJar <android.jar>`。
可选参数 `-NativeLibraryDir` 指向按主机平台编译的 pal4_launcher 动态库目录
（launcher/ports/android/jni 下的 JNI 入口和共享清单、导入实现，C++20，包含仓库根目录、
JDK include 及平台 JNI 头目录），可额外跑清单、生命周期、导入与回滚备份合同。
该测试使用制作器生成 .pal4data 和 .pal4save 合成包。主机测试不能替代真机
SD 卡权限、网络证书、NRO 重载、APK 覆盖确认及不同平台存档的游戏内加载验证。
