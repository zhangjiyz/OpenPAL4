# PAL4 跨平台移植

Windows、Switch、Android、桌面 Linux、iOS 和 macOS 使用共享 SDL 游戏循环、RmlUI 页面和
`ChapterHost`，平台分别提供窗口、音视频、路径及设备生命周期。构建入口见
[Windows VK](windows_vulkan/README.md)、[Switch VK](switch/README.md)、
[Android VK](android/README.md)、[桌面 Linux VK](linux/README.md)、[iOS](ios/README.md) 和 [macOS](macos/README.md)。[R36S（ArkOS）](../../docs/history/linux/README_中文.md)的 Vulkan 入口仍待实现。路线职责与依赖见[项目架构](../../docs/ARCHITECTURE.md)及[构建说明](../../docs/BUILDING.md)。

## VK 渲染距离

在 **设置 → 显示 → 渲染距离** 选择 1× 到 8× 的整数倍，应用后立即生效。
默认 1× 保持原版。倍率乘在 **设置 → 游戏 → 场景视距** 的基础值上：
近为 1200，远为 1800；例如 2× 时，按距离裁剪的树木等物件分别在 2400 和 3600 处消失。
原有的 50 单位渐隐区随裁剪边界移动。倍率不改变镜头位置、碰撞和交互距离，
也不强制开启剧情已关闭的距离裁剪。高倍率可能降低帧率。

该选项按设备保存，不写入游戏存档。Android 启动器和游戏共用此设置；
其他 VK 平台使用 `pal4-render.cfg`，旧配置缺少倍率时按 1× 处理。

## VK 增强功能：野外遇怪后续播场景音乐

Windows、Android 和 Switch 在游戏主菜单的 **设置 → 游戏** 中开启该项并应用，
默认关闭。只在野外碰怪进入战斗时记录当前循环曲的位置，保留战斗和胜负音乐。
回场仍运行原场景选曲脚本，只有选中相同曲目才从记录位置开始；剧情战、切换曲目、
没有背景音乐、无法取得或定位播放位置时沿用原行为。设置保存在各端的
`pal4-port.set`，不修改角色存档；播放位置仅用于本次战斗。

## 目录入口

| 目录 | 职责 |
| --- | --- |
| [launcher](../../launcher/README.md) | 跨平台启动器，包含共享主题、页面定义、导入、更新、崩溃提示与平台适配 |
| [Apple](apple/) · [iOS](ios/) · [macOS](macos/) | 共享 Apple 启动器、系统适配与分架构打包 |
| [Windows VK](windows_vulkan/) · [Android](android/) · [Switch](switch/) · [Linux](linux/) | 平台入口、宿主、资源部署与打包 |
| [Windows RW](windows_rw/renderware/README.md) | Windows x86 对照版宿主、原生 RenderWare SDK 适配与构建 |
| [tools](../../tools/portable/) | 诊断与回归工具。平台加载和部署脚本由各端入口引用 |

共享游戏逻辑在 [core](../core/)，SDL 游戏循环在 [app/sdl](../app/sdl/)，Vulkan 后端在 [render/vulkan](../render/vulkan/)，界面在 [ui/rmlui](../ui/rmlui/)。

早期对照、模块接入和实测记录见[跨平台宿主移植记录](../../docs/history/portable-host-notes.md)。
