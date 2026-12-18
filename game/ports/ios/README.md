# OpenPAL4 iOS

首版面向 iOS 16 及以上的 ARM64 真机，横屏显示。SDL2 负责窗口和输入，MoltenVK 将现有 Vulkan 渲染接到 Metal。UIKit 的单场景负责[启动器](../apple/README.md)和游戏窗口。当前工程只配置了 `iphoneos`，未接入模拟器。

## 配置工程

需要完整 Xcode 和 iPhoneOS SDK、CMake 3.28 或更高版本、Python 3 和主机端的 `glslangValidator`。按[构建说明](../../../docs/BUILDING.md)准备 RenderWare 碰撞头文件。首次配置会下载 SDL2、SDL2_mixer、MoltenVK、OpenAL Soft 和 FreeType。FFmpeg 在后续构建阶段交叉编译，仅开启游戏影片所需的 Bink 解码和音视频转换。

在仓库根目录执行以下命令只生成工程。默认关闭签名，未指定 Apple 账号、开发团队或描述文件。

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

## 资源和操作

内置资源版优先读取 `OpenPAL4.app/PAL4Data/` 下的 `gamedata/` 和 `mods/`。打包时从[含高清 UI 的 .pal4data 包](../../../tools/portable/PAL4_DATA_PACKAGE.md)校验并提取这两个目录，跳过存档和预览图。游戏直接读取包内文件，无需在手机上再解包。存档和日志始终写入应用沙盒。

默认的小包不含游戏数据。没有完整的内置资源时，先检查沙盒中已导入的资源。两者都不可用时，可以通过 USB 自动导入，也可以点「导入游戏数据」从「文件」手动选择。

1. 安装已自行签名的应用，先打开一次启动器。共享目录为空时会写入 `OpenPAL4-导入说明.txt`。解锁 iPhone，用 USB 连接 Mac。在访达侧栏选中 iPhone，打开「文件」标签。
2. 把含高清 UI 的 `PAL4.pal4data` 拖到 OpenPAL4 上，等文件传完。重签时改过应用名称的，按安装后的名称查找。也可以在手机「文件」的「我的 iPhone」下找到对应文件夹。无需自行解压或创建子目录。
3. 打开游戏。如果已停留在启动器首页，切到主屏幕再回到游戏。共享目录顶层只有一个可见的 `.pal4data` 普通文件时自动导入。有多个时手动选择，失败也可重新选择。

如果用全能签等工具重签后找不到共享文件夹，直接在启动器点「导入游戏数据」→「选择文件」，从「下载」等位置选择 `.pal4data`。重签时请保留 `UIFileSharingEnabled` 和 `LSSupportsOpeningDocumentsInPlace` 两个布尔值为真。若安装包缺少其中任一项，启动器会提示并改用系统文件选择器复制资源包，需要额外预留一份资源包的临时空间。应用无法在运行时重新开启被关闭的系统共享选项。

导入时保持应用在前台，预留资源包和解包所需的空间。USB 自动导入会跳过包内存档。手动选择时可勾选同时导入存档，跳过同号槽位。确认进入游戏后，可从访达删除传入的资源包以释放空间。已导入的资源、存档和日志位于共享的 `Documents/` 目录之外。再次启动时已有完整资源就可以点「启动游戏」。

应用沙盒下的 `Library/Application Support/OpenPAL4/` 存放以下内容。

| 目录 | 用途 |
| --- | --- |
| `resources/` | 原版数据和高清 UI，排除在系统备份之外 |
| `save/` | 本机游戏存档 |
| `logs/` | 运行日志 |

场景中用左侧摇杆移动、右侧滑动转动视角。战斗时切换到战斗按键，连接手柄后隐藏虚拟按键。

轻点圆形箭头展开或收起菜单，拖动后松手保存位置。箭头移到屏幕另一半时，菜单会换到另一侧展开。剧情中按住右上角「10×」0.8 秒，金色进度环转满后开始快进，松手或滑出按钮即停止。菜单展开时也能按住「10×」。播放影片时，长按「跳过」0.8 秒或双击画面可跳过影片。

## 真机待验证

后续需验证签名安装、访达 USB 传输、首次导入和再次启动、标题及场景渲染、影片声音和跳过、横屏两侧安全区、战斗触控、手柄切换、前后台恢复及存档读写。
