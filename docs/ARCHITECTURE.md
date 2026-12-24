# PAL4 项目架构

**当前开发主线是以 Vulkan 为图形后端的跨平台移植。** 目标平台包括 Windows、Switch、Android 和 Linux。Linux 目标包含桌面 Linux 和 R36S（ArkOS）两种构建。优先在共享层实现游戏行为、UI 和渲染接线，窗口、输入设备、媒体、文件路径和部署等平台差异由平台宿主适配。

**[启动器](../launcher/README.md) 与游戏并列。** `launcher/ui` 定义界面和主题，
`launcher/core` 处理导入、更新流程和报告协议，各端启动器调用平台服务。
游戏主循环不负责绘制启动器，也不要求在入口显示前创建 Vulkan 设备。

**Windows RW 是对照版本。** 遇到 VK 问题时，可用同一资源、存档和输入在 RW 上复现。两版都出现的差异，优先核对游戏逻辑和共用数据。只在 VK 出现的差异，优先核对 VK 或平台接线。具体结论以原版及实测证据为准。

所有平台的 VK 游戏主程序均不要求硬件光追。共享宿主只请求交换链设备扩展，检查对应的 Vulkan 版本、图形与计算队列及窗口呈现能力。光追探针和实验着色器不是启动依赖。各平台验收状态以实测记录为准。

| 目标平台 | 平台入口 | 渲染目标与接入状态 |
| --- | --- | --- |
| Windows | [Windows VK](../game/ports/windows_vulkan/README.md) | Vulkan、librw、RmlUi |
| Switch | [Switch VK](../game/ports/switch/README.md) | Vulkan、librw、RmlUi |
| Android | [Android VK](../game/ports/android/README.md) | Vulkan、librw、RmlUi |
| 桌面 Linux | [Linux VK](../game/ports/linux/README.md) | Vulkan 1.1、librw、RmlUi；无需硬件光追 |
| R36S／ArkOS ARM64 | [R36S 移植记录](history/linux/README_中文.md) | Vulkan 构建待实现；旧 GLES 试玩已退役 |

Windows x86 对照版的构建说明见 [RW 原生入口](../game/ports/windows_rw/renderware/README.md)，使用原生 RenderWare 与 RmlUi。

RW 的 D3D9、CEGUI 兼容和 Bink 适配在 `game/ports/windows_rw/` 声明及实现，并通过 `game/core/` 的游戏逻辑接口接入。Vulkan 端通过 SDL 的 `PlayerHost` 接口接入共享循环，各平台的启动与本地路径策略由端入口提供。共享渲染使用 `vulkan::Host` 获取帧槽、计时和附加着色器路径。Windows、桌面 Linux 和 Android 共用 `SurfaceHost`，Switch 宿主提供两个帧槽和 GPU 计时，着色器优先使用 SD 卡覆盖文件，随后查询 ROMFS。

## 系统架构

![PAL4 Vulkan 系统架构分层图](architecture/vulkan-system.svg)

[在浏览器中查看完整架构图](architecture/vulkan-system.svg)

### 模块之间如何接线

| 路径 | 职责与实际依赖 |
| --- | --- |
| 输入与游戏状态 | SDL2 收集事件；`game/app/sdl` 负责循环与设备输入，`game/app/combat` 组装战斗服务。`game/ui/rmlui` 页面读取游戏状态，再通过游戏接口提交选项和操作。[主循环](../game/app/sdl/main.cpp) · [共享构建](../game/app/sdl/vulkan_player.cmake) |
| 场景与 UI | librw 处理场景和模型。RmlUi 与 FreeType 负责文档和字体。PAL4 的 Vulkan 渲染适配器绘制 RmlUi 图元，场景、界面和影片共用 Vulkan 呈现。[场景渲染](../game/render/librw/) · [RmlUi 渲染适配](../game/render/vulkan/rmlui_vulkan_renderer.cpp) |
| 游戏音频 | `game/media` 管理播放请求与完成通知。SDL2_mixer 播放背景音乐和二维音效，OpenAL Soft 处理空间音效。Switch 的战斗音频通过 OpenAL loopback 生成 PCM，由 SDL2_mixer 混入输出。[混音](../game/media/audio/audio.cpp) · [空间音频](../game/media/audio/OpenALSound.cmake) · [Switch 混音接线](../game/media/audio/openal_mixer_bridge.cpp) |
| 影片 | Windows、桌面 Linux 和 Switch 通过 libmpv 软件解码影片，音轨由 libmpv 输出，Switch 选择 HOS 音频后端。Android 通过 FFmpeg 解码 Bink 视频与音轨，经 SDL2 队列播放重采样后的 PCM。各端将解码后的画面交给 Vulkan 显示。[共享影片调度](../game/app/sdl/media.cpp) · [Switch 播放配置](../game/ports/switch/vulkan_player_host.cpp) · [Android 解码](../game/ports/android/app/src/main/cpp/bink_decoder.cpp) · [Android 播放](../game/ports/android/app/src/main/cpp/android_movie_player.cpp) |

### 目录速查

```text
game/
  core/          combat、scene、characters、inventory、scripting、saves、resources、effects
                 session 组装游戏流程；objects、tasks、events 管理对象、任务与事件
                 base、math、compat 提供基础类型、数值运算与原版兼容行为
  app/sdl/       SDL 游戏循环、输入分发与播放器目标组装
  app/combat/    战斗应用服务及平台无关的组合
  media/         共享媒体服务，按音频和视频分组
  render/        Vulkan 后端和 librw 渲染接线
  ui/rmlui/      RmlUi 页面与输入；views/ 为通用视图，host/ 为宿主适配
  ui/game/       界面游戏规则、状态与会话
  ui/cegui/      原版 CEGUI 行为重建，供 RW 对照与合同测试使用
  diagnostics/  原版行为对照时使用的采样和跟踪
  ports/         Windows、Linux、Switch、Android 和 RW 对照入口
  tests/         模块合约、路线和夹具
  third_party/   上游代码
assets/          RmlUi 布局与青鸾峰场景资源
tools/           资源转换、研发、构建与原版对照工具
docs/            架构、构建、研究证据和历史
refcode/         本机 SDK 输入与参考归档
output/          本地报告、素材中间产物和日志
```

[根目录 CMake](../CMakeLists.txt)进入 `game/`，定义重建库及测试入口。各 VK 端入口在 Vulkan 后端之后通过 [应用装配](../game/app/sdl/vulkan_player_platform.cmake)建立播放器服务目标，再通过 [VK 合约入口](../game/tests/vulkan/player_contracts.cmake)登记依赖该目标的测试；渲染目录保留 GPU 适配与独立渲染合约。未来的编辑器可与 `game/` 并列。[源码目录总览](../game/README.md)列出实现、测试、工具和归档的位置。平台依赖、配置和产物位置见[构建说明](BUILDING.md)。

用 `python tools/reconstruction/inventory_repository.py --output output/repository-layout/files.tsv` 生成文件用途和静态引用清单。迁移时用 `--moves` 加入旧路径与新路径的 TSV，用 `--baseline` 回读整理前的清单。

判断一段实现是否进入游戏，请核对[正式目标源文件清单工具](../tools/reconstruction/audit_target_sources.py)的结果。它通过 CMake File API 读取各可执行文件或 Android 共享库的依赖图，列出每个翻译单元所属的构建目标。静态库成员在最终链接时仍可能被裁剪。

共享规则的头文件依赖由 [CI 边界检查](../game/tests/test_layer_dependencies.py) 核对。

## 快速回归

**VK 主线回归以[跨平台回归验收](VK跨平台回归.md)为准。** Windows 推进主线，Android 和 Switch 随段短测，分别记录通过证据。

- **从检查点续测。** 角色恢复控制后，在交互前保存私有检查点。用新进程读回，只重跑受改动影响的步骤。互斥选项可从同一个存档分叉。
- **触发真实行为。** 测试可用定位和固定随机种子加快复现。通过依据是实际结果，例如奖励入账、机关状态变化或转场后恢复控制。
- **从小到大验证。** 先跑受影响的用例。遇到差异，用同一资源、存档和输入与 RW 或原版对照。发布前分别复验目标平台的关键流程。

[VK 回归用法](../game/tests/routes/vk_story_route.md) · [RW 快速检查点](../tools/portable/checkpoint_cases.md)

原版对照工具、主机测试、设备启动器和渲染探针为研发工具。旧 worktree、早期 CEGUI／GL3／GLES 移植方案与当时的验证状态见[历史档案](history/)。
