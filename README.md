# OpenPAL4 · 仙剑奇侠传四程序重建

**简体中文** · [English](docs/README.en.md)

OpenPAL4 使用 C++20 重建《仙剑奇侠传四》的程序行为。项目涵盖场景加载、角色移动、剧情脚本、战斗、存读档和游戏界面。跨平台开发以 **Vulkan 为图形后端**，Windows、Switch、Android 和桌面 Linux 共用游戏逻辑、SDL 游戏循环和 RmlUi 界面。

[项目架构](docs/ARCHITECTURE.md) · [Vulkan 架构图](docs/architecture/vulkan-system.svg) · [开发构建参考](docs/BUILDING.md) · [发布记录](docs/release/STATUS.md)

## 平台路线

| 平台 | 开发状态 |
| --- | --- |
| Windows | 已有 Vulkan 构建入口。另有原生 RenderWare（RW）版，用于与原版对照并定位逻辑或渲染差异。 |
| Switch | 已有 Vulkan 构建入口。 |
| Android | 已有 Vulkan 构建入口。 |
| Linux | [桌面 Linux](game/ports/linux/README.md) 已有 Vulkan 构建入口，R36S（ArkOS）待实现。 |

项目仍在开发中。剧情与交互按场景回归，完整流程和各平台的可玩性仍在验证。上表描述完整开发工程。本仓库公开共享游戏代码、[VK 渲染器](game/render/vulkan)、[安卓](game/ports/android)、[Windows VK](game/ports/windows_vulkan)、[Switch](game/ports/switch) 和回归测试源码。构建和运行仍需相应 SDK、外部依赖和用户自行提供的原版游戏资源。

## 源码导航

| 路径 | 内容 |
| --- | --- |
| [`game/core`](game/core/) | 剧情脚本、战斗、场景、人物、物品、存档与游戏流程 |
| [`game/media`](game/media/) | 音频和视频服务 |
| [`game/render/librw`](game/render/librw/) | RenderWare 场景和模型的渲染接线 |
| [`game/ui/game`](game/ui/game/) | 界面逻辑与状态 |
| [`game/tests`](game/tests/) | 模块合同测试、回归路线和测试夹具 |

[源码清单](SOURCE_MANIFEST.json)记录导出范围、开发提交 `8223ded64` 和逐文件 SHA-256。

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
