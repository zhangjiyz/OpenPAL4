# OpenPAL4 · 仙剑奇侠传四程序重建

[CNB 主仓库](https://cnb.cool/OpenPAL4/OpenPAL4) · [全平台下载 · CNB](https://cnb.cool/OpenPAL4/OpenPAL4/-/releases/latest) · [全平台下载 · GitHub](https://github.com/betesla/OpenPAL4/releases/latest) · [更新发布说明](docs/release/CNB_RELEASE.md)

**下载只需打开上面的全平台发布页。** Windows、Linux、macOS 分 x64 和 ARM64；Android、iOS、HarmonyOS、Switch 提供 ARM64 包。Switch 可选 NSP 或 NRO。每期均列齐所有安装包，沿用的包会标明原发布号。请使用自己的正版游戏数据。

[![Desktop ARM64 VK](https://github.com/betesla/OpenPAL4/actions/workflows/vk-desktop-arm64.yml/badge.svg?branch=main)](https://github.com/betesla/OpenPAL4/actions/workflows/vk-desktop-arm64.yml)
[![Android VK](https://github.com/betesla/OpenPAL4/actions/workflows/vk-android.yml/badge.svg?branch=main)](https://github.com/betesla/OpenPAL4/actions/workflows/vk-android.yml?query=branch%3Amain)
[![HarmonyOS VK](https://github.com/betesla/OpenPAL4/actions/workflows/vk-harmonyos.yml/badge.svg?branch=main)](https://github.com/betesla/OpenPAL4/actions/workflows/vk-harmonyos.yml?query=branch%3Amain)
[![Windows VK](https://github.com/betesla/OpenPAL4/actions/workflows/vk-windows.yml/badge.svg?branch=main)](https://github.com/betesla/OpenPAL4/actions/workflows/vk-windows.yml?query=branch%3Amain)
[![Linux VK](https://github.com/betesla/OpenPAL4/actions/workflows/vk-linux.yml/badge.svg?branch=main)](https://github.com/betesla/OpenPAL4/actions/workflows/vk-linux.yml?query=branch%3Amain)
[![Switch VK](https://github.com/betesla/OpenPAL4/actions/workflows/vk-switch.yml/badge.svg?branch=main)](https://github.com/betesla/OpenPAL4/actions/workflows/vk-switch.yml?query=branch%3Amain)
[![iOS VK](https://github.com/betesla/OpenPAL4/actions/workflows/vk-ios.yml/badge.svg?branch=main)](https://github.com/betesla/OpenPAL4/actions/workflows/vk-ios.yml?query=branch%3Amain)
[![macOS VK](https://github.com/betesla/OpenPAL4/actions/workflows/vk-macos.yml/badge.svg?branch=main)](https://github.com/betesla/OpenPAL4/actions/workflows/vk-macos.yml?query=branch%3Amain)

**简体中文** · [English](docs/README.en.md)

OpenPAL4 使用 C++20 重建《仙剑奇侠传四》的程序行为。项目涵盖场景加载、角色移动、剧情脚本、战斗、存读档和游戏界面。跨平台开发以 **Vulkan 为图形后端**，Windows、Switch、Android、HarmonyOS、桌面 Linux、iOS 和 macOS 共用游戏逻辑、SDL 游戏循环和 RmlUi 界面。

[项目架构](docs/ARCHITECTURE.md) · [Vulkan 架构图](docs/architecture/vulkan-system.svg) · [开发构建参考](docs/BUILDING.md) · [发布记录](docs/release/STATUS.md)

[跨平台启动器](launcher/README.md) · 支持 QQ 群：722274897

## 游戏数据与存档

本仓库不提供原版游戏资源。使用 [Windows 制作器](tools/portable/PAL4_DATA_PACKAGE.md)
时，请从自己的原版安装制作数据包。新格式将音乐、对白和音效存为
`Music.cpk`、`PALSound.cpk`，需配合支持双归档的客户端。旧版散文件仍可读取。
仅迁移存档可单独制作 `.pal4save`，不必重新打包游戏。

源码中的[局域网共享](launcher/LAN.md)支持在可信局域网中传输数据和同步存档，
无需公共服务器。使用前请确认两端版本都支持相应功能。源码功能不代表当前发行包已包含。

## 平台路线

| 平台 | 开发状态 |
| --- | --- |
| Windows | 已有 Vulkan 构建入口。另有原生 RenderWare（RW）版，用于与原版对照并定位逻辑或渲染差异。 |
| Switch | [VK 安装与在线更新](game/ports/switch/README.md) |
| Android | 已有 Vulkan 构建入口。 |
| [HarmonyOS](game/ports/harmonyos/README.md) | ARM64 原生 VK，GitHub Actions 构建未签名 HAP，安装前需签名。 |
| [iOS](game/ports/ios/README.md) | 15+、arm64 真机，自动构建未签名 IPA，安装前需签名。 |
| [macOS](game/ports/macos/README.md) | 12+，Apple Silicon 和 Intel 分别自动打包。[Apple 构建说明](docs/BUILDING.md#apple-build-artifacts) |
| Linux | [桌面 Linux](game/ports/linux/README.md) 已有 Vulkan 构建入口，[R36S（ArkOS）实验版](game/ports/linux/r36s/README.md)。 |

项目仍在开发中。剧情与交互按场景回归，完整流程和各平台的可玩性仍在验证。上表描述完整开发工程。本仓库公开共享游戏代码、[VK 渲染器](game/render/vulkan)、[安卓](game/ports/android)、[Windows VK](game/ports/windows_vulkan)、[Switch](game/ports/switch)、[Apple 双端](game/ports/apple) 和回归测试源码。构建和运行仍需相应 SDK、外部依赖和用户自行提供的原版游戏资源。

## 源码导航

| 路径 | 内容 |
| --- | --- |
| [`game/core`](game/core/) | 剧情脚本、战斗、场景、人物、物品、存档与游戏流程 |
| [`game/media`](game/media/) | 音频和视频服务 |
| [`game/render/librw`](game/render/librw/) | RenderWare 场景和模型的渲染接线 |
| [`game/ui/game`](game/ui/game/) | 界面逻辑与状态 |
| [`game/tests`](game/tests/) | 模块合同测试、回归路线和测试夹具 |

[源码清单](SOURCE_MANIFEST.json)记录导出范围、开发提交 `c8dc786f9` 和逐文件 SHA-256。

## 在 Windows 上运行测试

独立存档测试需要 CMake 3.22 或更新版本，以及 Visual Studio 2022 的 C++ 桌面工具链。它可在没有原版资源或专有 SDK 的环境中运行。

```powershell
$Pal4Build = Join-Path $env:TEMP 'openpal4-save-archive'
cmake -S game/tests/save_archive -B $Pal4Build -G 'Visual Studio 17 2022' -A x64 -DBUILD_TESTING=ON
cmake --build $Pal4Build --config Debug --parallel 4
ctest --test-dir $Pal4Build -C Debug --output-on-failure
```

安装 Python 3 后，也可运行路线助手和发行产物审计工具的单元测试。

```powershell
python -B -m unittest discover -s game/tests/routes -p 'test_*.py'
python -B tools/portable/test_audit_release.py
```

## 原版对照与贡献

游戏行为以原始程序的反汇编和实测为准。影响行为的改动应附原版证据，用相同资源、初始状态和输入核对结果，并记录样本哈希、复现步骤和实际差异。图形及界面改动还应保留同机位截图和差异图。原版样本的文件名、版本和 SHA-256 见 [PAL4Source 来源清单](https://github.com/betesla/PAL4Source/blob/main/manifest.json)。

## 许可与游戏资源

项目自有代码采用 **GPL-3.0-or-later**，第三方组件适用各自的许可。运行游戏需要自行提供原版游戏数据。公开源码预览的范围为可审阅源码与测试，原版资源、专有 SDK、可执行程序和开发仓库完整历史均在范围之外。[许可证全文](LICENSE) · [许可范围](docs/LICENSING.md) · [第三方许可](docs/THIRD_PARTY_NOTICES.md)

## 鸣谢

### 特别鸣谢

- **杨东**（QQ：452129377）：跑通游戏全流程，并提交了大量 Bug 修复。
- **我的意中人是个盖世英雄**（QQ：872908222）：完成全流程测试，并反馈了大量 Bug。

### 测试玩家与社区

感谢通过游戏内「问题反馈」提交截图、标注和复现步骤的测试玩家，也感谢在社区里协助复测的朋友。

| 反馈昵称 | 反馈条数 |
| --- | ---: |
| 北风 | 32 |
| 止血草 | 29 |
| 慕容 | 25 |
| OpenPAL4-QA | 2 |
| aither | 2 |
| rick | 1 |
| qingshang8 | 1 |
| 匿名反馈 | 21 |

截至 2026 年 12 月 22 日，15 个设备标识共提交 **113 条**游戏内反馈（Android 14 个设备、112 条；Windows 1 个设备、1 条），不含自动崩溃报告。同一设备只要有有效昵称，其全部反馈都归入该昵称；同名合并，无有效昵称的计入匿名反馈。设备数不等于实际人数。
