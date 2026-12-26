# OpenPAL4 iOS

面向 iOS 15.0 及以上的 ARM64 真机，横屏显示。SDL2 负责窗口和输入，MoltenVK 将现有 Vulkan 渲染接到 Metal。UIKit 的单场景负责[启动器](../apple/README.md)和游戏窗口。当前工程只配置了 `iphoneos`，未接入模拟器。

## 配置工程

iOS 单独使用 [ios.txt](../../../launcher/versions/ios.txt) 和 [ios-code.txt](../../../launcher/versions/ios-code.txt)，
分别写入应用的显示版本和构建号。发布新包时递增 iOS 构建号，见 [Apple 版本与更新](../apple/README.md)。

需要完整 Xcode 和 iPhoneOS SDK、CMake 3.28 或更高版本、Python 3 和主机端的 `glslangValidator`。首次配置会下载 SDL2、SDL2_mixer、MoltenVK、OpenAL Soft 和 FreeType。FFmpeg 在后续构建阶段交叉编译，仅开启游戏影片所需的 Bink 解码和音视频转换。

在仓库根目录执行以下命令只生成工程。默认关闭签名，未指定 Apple 账号、开发团队或描述文件。

从 iOS 16 目标切换到 15.0 时，建议使用新的构建目录。复用旧目录时，请在配置命令中加上 `-DCMAKE_OSX_DEPLOYMENT_TARGET=15.0`，避免沿用 CMake 缓存中的旧版本。

```sh
cmake -S game/ports/ios -B build/ios-xcode -G Xcode \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO
```

使用 Ninja 检查配置时，改用独立目录并导出编译参数。

```sh
cmake -S game/ports/ios -B build/ios-check -G Ninja \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
```

工程默认使用 `org.openpal4.ios`。将来部署时可用 `-DPAL4_IOS_BUNDLE_ID=...` 设置自己的标识，并单独配置签名。更换标识会改变应用沙盒。

生成真机版 `OpenPAL4.app` 后，运行 `bash game/ports/ios/package.sh build/ios-check output/ios`。
打包脚本生成未签名 IPA 和 `output/ios/updates/ios.json`，不会自动发布。请先核对 [Apple 更新步骤](../apple/README.md#发布更新)。

## 资源和操作

内置资源版优先读取 `OpenPAL4.app/PAL4Data/` 下的 `gamedata/` 和 `mods/`。打包时从[含高清 UI 的 .pal4data 包](../../../tools/portable/PAL4_DATA_PACKAGE.md)校验并提取这两个目录，跳过存档和预览图。游戏直接读取包内文件，无需在手机上再解包。存档和日志始终写入应用沙盒。

默认的小包不含游戏数据。启动器只检查已导入的资源，启动或切回前台时不会扫描共享目录。导入资源包须点「导入游戏数据」→「选择文件」，然后轻点含高清 UI 的 `PAL4.pal4data`。无需解压。

- 在手机上下载的文件可以直接从「我的 iPhone」或「下载」中选择，无需先移动文件。
- 通过 USB 传输时，先打开一次启动器。解锁 iPhone，用 USB 连接 Mac，在访达侧栏选中 iPhone，点击「文件」，把资源包拖到 OpenPAL4 上。等文件传完后，在启动器的文件选择器中找到「我的 iPhone」→「OpenPAL4」，手动选择资源包。重签时改过应用名称的，按安装后的名称查找。

系统会先复制所选的资源包或存档包，再由启动器校验并导入。大文件复制可能需要等待，请额外预留一份资源包的临时空间。导入结束后清理应用临时目录中的副本，原文件保留。

手动导入不依赖文件共享开关。用全能签等工具重签时，仍建议保留 `UIFileSharingEnabled` 和 `LSSupportsOpeningDocumentsInPlace` 两个布尔值为真，以便使用访达和「文件」中的共享目录。

导入时保持应用在前台，预留资源包和解包所需的空间。默认跳过包内存档，勾选同时导入时会跳过已有槽位。确认进入游戏后，可从访达删除传入的资源包以释放空间。已导入的资源、存档和日志位于共享的 `Documents/` 目录之外。再次启动时已有完整资源就可以点「启动游戏」。

应用沙盒下的 `Library/Application Support/OpenPAL4/` 存放以下内容。

| 目录 | 用途 |
| --- | --- |
| `resources/` | 原版数据和高清 UI，排除在系统备份之外 |
| `save/` | 本机游戏存档 |
| `logs/` | 运行日志 |

自由探索时，屏幕从左到右分为三个等宽区域。左区按下唤出浮动摇杆，右区滑动转动视角。两指都从中区空白处按下，张开可分档拉近镜头，合拢可拉远；单指轻点仍是点击。手指跨区后仍保持按下时的操作，直到松手。

左上角的指南针可展开或收起地图，场景技能和标记按钮停靠在小地图右侧，帧率和悬浮箭头会自动避让。战斗中可拨动摇杆或左右倾斜设备切换目标。连接手柄后默认隐藏虚拟按键，小地图和场景按钮恢复原版布局。在游戏设置的手柄页开启「强制开启虚拟按键」可保留触控布局，实体手柄仍可用。详见[启动器设置](../apple/README.md#游戏内)。

轻点圆形箭头展开或收起菜单，也可点面板首行的「收起」。拖动箭头后松手保存位置。箭头移到屏幕另一半时，菜单会换到另一侧展开。

剧情中右上角「10×」图标缩至原来的一半，首次显示 1 秒后用 0.6 秒淡出。轻点原位置重新显示，或直接按住 0.8 秒，金色进度环转满后开始快进，松手或滑出按钮即停止。原 64pt 触摸区不变。菜单展开时也能按住「10×」。播放影片时，长按「跳过」0.8 秒或双击画面可跳过影片。

已启用 iPhone 的 ProMotion 高帧率支持。SDL 在刷新率超过 60 Hz 的屏幕上请求更高刷新率，游戏保留垂直同步。实际帧率受设备、系统调度和场景负载影响。可在悬浮面板打开「显示帧率」查看。

## 真机待验证

后续需验证 ProMotion 真机帧率、签名安装、访达 USB 传输、首次导入和再次启动、标题及场景渲染、影片声音和跳过、横屏两侧安全区、战斗触控、手柄切换、前后台恢复及存档读写。
