# OpenPAL4 HarmonyOS 移植（方案 A）

## 状态

**真机可玩（Mate 60 / HarmonyOS NEXT，API 16，arm64-v8a）**：已通过 `libSDL3.so` + `sdl2-compat` + 共享 Vulkan 播放器在真机运行原版内容，实测通过标题画面、Bink 开场与水墨过场、进入游戏场景与角色移动、虚拟按键操作、PC 存档导入。战斗、商店、完整菜单与长时间稳定性仍待扩展回归（见文末「下一步」）。

- 包名：`com.pal4.zhaowen`
- 应用名：仙剑奇侠传四
- 图标：使用与 Linux 桌面相同的 OpenPAL4 标准图标 `app_icon.png`，不依赖游戏安装文件。
- 目标架构：`arm64-v8a`，API 16（HarmonyOS NEXT / OpenHarmony）
- 运行依赖：`libSDL3.so`（OHOS 已适配版，含 `provideArkTSObjects`）、`libc++_shared.so`、`libSDL2-2.0.so.0`、`libSDL2_mixer-2.0.so.0`，均放在 `ohos-app/entry/libs/arm64-v8a/`

## 启动链路

```
EntryAbility.onCreate() -> libSDL3.so.provideArkTSObjects(5 个参数)
  -> Index.ets 挂载 XComponent({ type: SURFACE, libraryname: 'SDL3' })
  -> 首次启动选择导入 PAL4.pal4data，或从 Steam 下载并校验安装原版资源到 filesDir
  -> SDL3 OHOS 后端 dlopen("libmain.so") -> SDL_main()
       libmain.so = 共享 Vulkan 播放器 + harmony_player_host.cpp + ohos_sdl_vulkan_host.cpp
       + 运行时释放内嵌 SPIR-V 着色器（pal4::ohos::k*Spv）
```

`PAL4.pal4data` 是 ZIP64/STORED 格式的标准数据包，内含 `gamedata/` 原版资源与 `mods/openpal4/gamedatas/ui/` 高清 UI。资源不进 HAP，由 `AssetImporter.ets` 首次导入到应用沙箱 `filesDir`。

## 鸿蒙端适配要点

- **显示**：`vkCreateSurfaceOHOS`（`VK_OHOS_surface`）直接绑定 SDL3 的 `OHNativeWindow`；默认 50% 渲染缩放（`PAL4_RENDER_SCALE` 25–100）并 `SCALE_TO_WINDOW_V2` 由合成器拉伸，30 FPS 限帧（`PAL4_FPS_LIMIT` 0–120）。启动时把设置里未指定的帧率上限（0 /「不限制」）规范化为 30 并回写，使 UI 显示与实际硬限一致。
- **全屏 / 窗口模式切换**：参考 `sdl_ohos` 的 `FullscreenService.ets`，`EntryAbility` 与 `Index.ets` 按保存值或设备形态默认应用窗口状态（手机/平板默认沉浸全屏，2in1/PC 及平板电脑模式默认窗口），齿轮设置页「全屏」开关可随时切换并持久化到 `preferences`（`fullscreen` 键）；物理 F11 / Alt+Enter 也可切换。窗口 API 经 `applyChain` 串行逐个 await，等待 `waitWindowSizeStable()` 尺寸稳定后再按 `px2vp(windowRect)` 初始化/等比缩放虚拟按键布局，并监听 `windowSizeChange` 与平板电脑模式热切换；沉浸全屏分支保留 2in1 上 `resize(display.width, display.height)` + `moveWindowTo(0,0)` 以铺满真右缘，并在 `maximize()` 之后补一次 `setWindowDecorVisible(false)` / `setWindowSystemBarEnable([])`（启动即全屏时 `maximize` 可能被系统判为重复操作并恢复状态栏通知图标），`Index` 页面就绪后再延迟 350ms 幂等补应用一次；退出全屏时 `recover()` 恢复标题栏与系统栏（平板非自由多窗模式下系统可能拒绝 `recover`/`resize`，此时仅恢复装饰与系统栏）。
- **输入**：`libpal4input.so`（`pal4_input.cpp`，运行时 `dlsym` SDL3 / `libnative_window_manager.so`）导出 `injectMouse` / `injectKey` / `holdKey` / `injectCamera` / `injectText` / `installEscapeFilter` / `consumeEscapeKeys` / `setUiStateListener` / `setStoryAutoAdvance` / `requestMovieSkip` / `setStoryFastForward` / `setGameSpeed`；`Index.ets` 透明触摸层注入鼠标事件，`VirtualPad.ets` 提供左上 W/A/S/D 移动圆盘、右侧中部自由视角圆盘（连续模拟量经 `SDL_USEREVENT` 驱动 `GameCamera::Orbit`，松开归零）与右侧边缘竖排「确认」「取消」虚拟键。空格与回车在系统界面均映射为原版确认键 `28`（A 键），仅空格额外支持长按跳跃，故取消冗余的回车键，只保留空格改名「确认」；「取消」注入 ESC，带 250 ms 防抖。移动圆盘为相机相对方向，旋转视角后前进方向随之改变。中间顶部仅保留唯一的「问题反馈」按钮（84×24 vp 圆角矩形，`top: 6 vp`）；原生每帧把菜单/播片/战斗/剧情/对话加速/游戏加速状态打包为位掩码经 `pal4HarmonyUiState` 单次原子通知 ArkTS，菜单/弹窗/剧情对话/战斗/播片或反馈面板打开时整层隐藏顶部按钮与实景虚拟控件（含自动释放方向键与视角输入），避免遮挡与剧情中一闪一闪；原生以「剧情会话」判定一段剧情的起止（脚本交还操作权才结束），ArkTS 另用 400ms 稳定窗口兜底跨帧抖动，整段剧情结束后才一次性恢复虚拟控件；战斗时显示左下四方向十字键 + 右下「确认」「取消」，顶部一排常驻「自动对话」与「对话加速」方块按键（位于角色头像左侧），物理 F10 单键切换对话加速（仅线性剧情 10× 自动翻页，桌面仍为 Ctrl+F10）；齿轮设置页另提供「游戏加速」不加速 / 2× / 4× / 8× 四档并持久化，与对话加速严格互斥、倍率不再叠加。`Index.ets` 通过 `@kit.InputKit` 的 `inputDevice` 以 `getKeyboardType === ALPHABETIC_KEYBOARD` 初始扫描 + `on('change')` 300ms 防抖重扫监控物理键盘，接入后隐藏移动/视角/确认取消/战斗方向键/播片跳过等虚拟按键，仅保留「自动对话」「对话加速」「问题反馈」，拔出后自动恢复。
- **ESC 与窗口模式**：2in1/PC 窗口模式下物理 ESC 会被系统当作返回/最小化快捷键，ArkUI `onKeyEvent` 无法阻止。`EntryAbility` 与 `Index.ets` 通过 `OH_NativeWindowManager_RegisterKeyEventFilter` 在窗口级吞掉 ESC，按按下/抬起边沿入队后转发给 SDL，窗口不会最小化；原生侧对自动重复去重，长按不会反复触发。游戏内 ESC 语义为「优先取消」（反馈面板、播片、系统菜单子页、设置、各类弹窗先逐级退出），无对象可取消时才打开系统菜单；标题画面 ESC 不再退出游戏。
- **问题反馈**：顶部唯一的「问题反馈」按钮注入 `SDLK_F11` 打开共享的游戏内「问题反馈」面板；文字输入辅助功能归在反馈流程内——面板打开后左下角出现「输入说明」按钮，打开「填写反馈说明」对话框（鸿蒙端无物理键盘时，先点选面板里的昵称或评论框，再由此对话框经 `injectText` 注入 `SDL_TEXTINPUT` 写入文字），不再在顶部单列入口。`FeedbackBridge.ets` 通过 `@ohos.net.http` 接入项目共用的 `POST https://pal4.pal4funs.top/v1/game-feedback`；`libmain.so` 的 `UploadGameFeedback` 由 `std::async` 工作线程经 NAPI 线程安全函数派发到 ArkTS 并同步等待回执，服务器返回 `reportId` 后显示在面板上。快照 `platform` 为 `harmonyos`；匿名测试 ID 由设备 `ODID`（开放设备标识符，API 12+，无需权限）经 SHA-256 域分离派生为 UUID v4 形状，原始 ODID 不离设备，ODID 不可用时回退到本地持久随机 UUID。
- **UI 冷启动**：`ui_member_cache` 缓存 `ui.cpk` 成员，`ControlPageView::SetHidden` 保留已加载的 RML 文档与 PNG 贴图；进入实景后 `RmlChapterSystemPresentation::WarmupStep()` 按帧分摊预载系统菜单与角色页，避免首次点击右上人像集中解码卡顿。
- **着色器 / GPU 管线预处理**：SPIR-V 默认由构建系统生成或从完整的本地快照复用，但 SPIR-V → Maleoon 910 GPU 机器码的 Vulkan 管线编译此前全部按需同步进行且未使用 `VkPipelineCache`，导致安装后进入实景/战斗时越跑越顺、重启又重编。现由鸿蒙宿主 `CreateSdlHost` 从 `PAL4_PIPELINE_CACHE` 环境变量取得应用沙箱路径（`logs/pipeline_cache.bin`），`SurfaceHost` 创建/校验（vendor、device、`pipelineCacheUUID`）/落盘 `VkPipelineCache`，`AtomicRaster` 与阴影 compute 管线创建均传入该缓存；`AtomicRaster::WarmupStep()` 在标题界面逐帧预编译普通与皮肤管线变体（每帧 2 条），`Index.ets` 读取 `logs/shader_warmup.json` 显示「正在预编译着色器 xx%」进度条，预热完成后立即落盘缓存。首次安装仍需编译一次，之后启动与覆盖安装直接复用缓存。
- **音频**：OHOS 无原生 OpenAL 输出设备，`pal4_chapter_combat_audio` 通过 `openal_mixer_bridge.cpp`（`AL_SOFT_loopback`）接入 SDL_mixer；进程内保持一个常驻 mixer（`EnsurePersistentAudioMixer`），规避 OHAudioRenderer 反复创建导致的 `RegisterAudioPolicyServerDiedCb` 崩溃。loopback 上下文显式设 `ALC_OUTPUT_LIMITER_SOFT=ALC_FALSE` 并以 `AL_GAIN=0.9` 留削波余量，省去 OpenAL Soft 输出限幅器（原占 libmain 用户态约 5.93%）。
- **低风险帧率优化**：鸿蒙端 `PAL4_PARTICLE_BUDGET`（25–100，默认 75，仅收紧 `EmitParticles` 局部上限，设为 100 恢复原版密度）降低粒子模拟与流打包开销；同热态 A/B 实测 `game.advance` -17%、`effects.advance` -22%、长帧更平稳，但平均帧率受 Vulkan 提交/合成器背压限制未提升（详见 `debug_artifacts/pal4_lowrisk_perf_20261225.md`）。
- **过场**：Bink 解码改为后台线程 + 有界帧队列 + 帧缓冲池，`MoviePlayer::Poll` 每帧 20ms 预算，避免解码突发阻塞呈现。
- **存档导入 / 导出（成套槽位）**：把 PC 存档 `0.dat` / `0.png` 推到应用 `filesDir`，启动时 `PrepareSaveRoot` 迁入 `saves/save/0.*`（不覆盖已有槽位）。游戏内齿轮菜单提供「游戏存档导入 / 导出」：面板按纯数字槽位成套展示并勾选 `<slot>.dat` + `<slot>.png`；**导出**将选中槽位通过 `zlib.compressFiles` 打包为单个 `PAL4_saves_<时间戳>.zip`，一次 `DocumentViewPicker.save()` 即可完成，不再逐个选择文件；**导入**支持 ZIP 存档包或散装 `.dat`/`.png`，先全部读入内存做成套校验（缺任一文件且目标目录也无配对时拒绝该槽位，避免半套存档），再按重名策略处理冲突：`自动改名`（默认，分配 0–99 内空闲槽位并自动带入已有配对文件）、`覆盖`、`跳过`，冲突与改名明细在面板状态区显示。文档 URI 与沙箱文件统一用 1 MiB 分块 `readSync`/`writeSync`，`options.offset` 必须按已传输字节推进（固定 0 会反复读文件头导致 ANR），并以 `statSync().size` 作为循环上界。
- **齿轮设置面板**：左上角 `⚙` 按钮打开 `SettingsMenu`（配置面板居中显示），可切换全屏/窗口模式、开关虚拟按键显示、编辑模式下拖动单个按键位置、按「移动圆盘 / 视角圆盘 / 确认取消 / 战斗按键」四组调整大小、恢复默认布局及存档导入/导出入口。打开配置页时虚拟按键保持可见，便于边调位置/大小边实时预览；点「编辑位置」居中面板切换为「完成编辑」。`PadSettingsService.ets` 把布局和显示覆盖按 `deviceInfo.deviceType` 持久化到 `preferences`，原地更新 `@Observed` 元素属性，由 `@Link` + `@ObjectLink` 实时刷新；默认移动圆盘下移至 `(18, 62)` 避让左上齿轮。**屏幕尺寸必须用 `px2vp(windowRect.width/height)` 换算后传入 `PadSettingsService.init()`**，因为 `.position/.width` 使用 vp，直接传 px 会使右侧视角圆盘与确认/取消键落到屏幕外；布局版本为 6。`SaveManagerView` 用独立全屏 `HitTestMode.Block` 遮罩层屏蔽底层输入，面板按钮保持可点击。
- **战斗结算页气条适配**：`CombatEndingScoreUpdater::UpdateActorRow` 中「气」的数值与进度条同源（均为 `CurrentStat(8)`），满宽取同排 HP/MP/气三条缓存宽度的最大正值（避免鸿蒙布局未稳定时气条缓存成 45~50dp 的偏小正数导致气值 100/100 时条只有 60%~70%），全非正时回退 `102/800`；`ControlPageView::SetSize` 对结算页 `ImgHp/ImgMp/ImgRage` 进度条强制 `overflow:hidden; clip:always` 并让子 `.sprite.normal` 采用 `width:100%; height:100%`，避免子图保持固定自然宽度溢出父容器导致「气值涨了条不动」。战斗流程与自动战斗规则均沿用上游原版，鸿蒙端无专属自动胜利逻辑。
- **Steam 资源直下（与 Android 端实现不同）**：Android 端走 Kotlin 的 `SteamCdn`/`SteamDepotDownload`；鸿蒙端用 ArkTS + C++ 独立实现，`entry/src/main/ets/steam/` 负责 CM 登录（账密/手机令牌/扫码）、depot 清单与分块下载、后台 `MODE_DATA_TRANSFER` 保活与单条进度通知、Steam 云存档同步，`entry/src/main/cpp/steam_codec/` 提供 LZMA/zlib 解码，4 MiB 分块只读校验后 `rename` 零拷贝安装。首次引导页与游戏内入口均可选「从 Steam 下载资源」，与本地 `PAL4.pal4data` 导入并存；高清 UI 独立从 Gitee / GitHub Releases 获取，不随 HAP 打包。
- **2in1 鼠标/键盘输入**：`Index.ets` 的 `onKeyEvent` 将物理键码经 `ohKeyToSdlKey()` 映射后由 `pal4Input.injectKey()` 注入并同步 `SDL_GetKeyboardState()`，规避 SDL3 OHOS 原生键盘回调在 2in1 上不稳定的问题；`onMouse` 转发右键按下/抬起与相对位移到 `libpal4input.so`，右键拖动位移经 `SDL_USEREVENT(code=2)` 直达 `cameraMouseX/Y`，绕开 `sdl2-compat` 丢失 `SDL_MOUSEMOTION.state` 中 `SDL_BUTTON_RMASK` 的问题（左键仍用于场景交互）。

## GitHub Actions 无签名构建

[HarmonyOS VK](https://github.com/betesla/OpenPAL4/actions/workflows/vk-harmonyos.yml) 在 main 的共享游戏代码、鸿蒙移植、构建脚本或版本清单变化时自动运行，也可在 Actions 中选择 Run workflow。产物保留 7 天，在对应运行的 Artifacts 下载 `OpenPAL4-VK-harmonyos-<提交 SHA>`，解压后用 `sha256sum -c SHA256SUMS.txt` 核验 `OpenPAL4-HarmonyOS-arm64-unsigned.hap`。**不包含签名，不能作为已签名的安装包直接分发。** 不需要上传任何开发者密钥。

- Ubuntu 24.04 使用固定摘要的 [6.1.1.280 Linux 命令行工具镜像](https://github.com/ErBWs/ohos-sdk/releases/tag/6.1.1.280)。更新时同步核对 [sdk.sh](ci/sdk.sh) 的分卷摘要和项目模型版本。
- [SDL 栈](ci/sdl.sh) 与 [Bink 解码库](ci/ffmpeg.sh) 从固定版本源码交叉编译。构建脚本或工具链摘要变化后重新生成依赖缓存。OpenAL Soft 与 FreeType 使用和共享 CMake 一致的源码摘要。
- [原生编译](ci/native.sh) 与 [Hvigor 打包](ci/package.sh) 分步执行，仅在临时副本移除重复的原生编译配置，不修改 DevEco 工程。打包后 [校验器](ci/verify_hap.py) 检查 ZIP、签名区、ArkTS 字节码、ARM64 动态库和 Steam 清单，并拒绝夹带游戏数据和高清 UI 压缩包。CI 不代替签名后的真机验证。

## 签名与构建

工程已入库不含签名的 `ohos-app/build-profile.json5` 与 `ohos-app/entry/build-profile.json5`（后者已接入原生 CMake），并提供可分发的占位图标 `AppScope/resources/base/media/app_icon.png`（纯代码生成，非游戏资源）。请先按下文准备原生依赖与着色器工具，再进行以下操作：

1. 用 DevEco Studio（API 16 / 5.0.4）打开 `ohos-app/`（纯英文路径）。
2. **File → Project Structure → Signing Configs**，勾选 Automatically generate signature，登录华为开发者账号完成自动签名。签名信息只写入本地 `ohos-app/build-profile.json5`，不入库。
3. 构建：双击 `ohos-app\build.bat`，或运行 `powershell -File ohos-app\build.ps1 [-BuildMode release] [-UiDir <高清UI目录>]`。脚本会先用 `tools/portable/prepare_harmonyos_app.py` 准备配置、占位图标与 Steam 清单，再调用 hvigor；任一环节失败返回非零退出码，并校验 HAP 为本次新产物，不会把旧 HAP 报成新产物。输出在 `ohos-app/entry/build/default/outputs/default/`。
4. 真机安装：`hdc install <hap路径>`；日志：`hdc shell hilog | grep PAL4/`。

### 构建变体与后台保活权限（无需 ACL）

Steam 直下不申请受限 ACL（`ohos.permission.KEEP_BACKGROUND_RUNNING_SYSTEM` / `MODE_TASK_KEEPING`），改为两段式保活：

1. **下载阶段**：`MODE_DATA_TRANSFER` + `SUBMODE_LIVE_VIEW_NOTIFICATION` 长时任务，只需普通权限 `ohos.permission.KEEP_BACKGROUND_RUNNING`；进度通过 `downloadTemplate` 实况窗通知每 30 秒刷新，满足 `DATA_TRANSFER`「10 分钟内必须更新进度」的要求。
2. **解压/校验安装阶段**：主动释放 `DATA_TRANSFER` 长时任务，改用短时任务 `requestSuspendDelay` + 同一条进度通知，文案提示「请保持前台」。

因此两份入库模板 `module.json5.pc.template`、`module.json5.mobile.template` **均不含 ACL 声明与 `taskKeeping`**，只保留 `KEEP_BACKGROUND_RUNNING` 与 `dataTransfer`。任意电脑用 DevEco 自动签名即可编译安装，不会再出现 `9568289 install failed due to grant request permissions failed`（该错误只在包内声明受限 ACL 而 Profile 未授权时触发）。

`build.ps1` 仍保留 `-Target pc|mobile`（默认 `pc`）与 `-PrepareOnly`，按目标从模板生成 `entry/src/main/module.json5`（生成物不单独维护）；两变体当前权限声明一致，便于后续按设备扩展差异。

构建命令：

```powershell
powershell -File ohos-app\build.ps1 -BuildMode release -Target pc       # 默认，PC/2in1 与手机/平板侧载
powershell -File ohos-app\build.ps1 -BuildMode release -Target mobile   # 同上，预留手机/平板目标
powershell -File ohos-app\build.ps1 -Target pc -PrepareOnly             # 仅切换 module.json5，不编译
```

> PowerShell 5.1 通过 `-File` 传开关参数时，`-PrepareOnly` 必须放在命令末尾；若系统 PATH 中没有 `python`，追加 `-Python <python.exe 路径>`。

**在 DevEco Studio 图形界面编译时**：先执行 `build.ps1 -Target <pc|mobile> -PrepareOnly` 切换 `module.json5`，再点 Build/Run；若 IDE 已打开，需 File → Sync / Reload（必要时 Clean Project）以刷新 hvigor 的 `module.json` 缓存。

**换电脑编译检查清单**：

1. 首次在新机器上编译用 `-Target pc`，确认工具链正常；无需在 DevEco「ACL 权限配置」勾选任何受限权限；
2. 覆盖安装尽量沿用同一份签名 Profile（`app-identifier` 与 `bundleName` 一致），否则覆盖安装失败且可能丢数据，需先备份沙盒内 Steam 资源；
3. 不同电脑的 DevEco/OHOS Clang 版本差异曾导致 `-Wfloat-to-int-overflow` 与 `-Werror` 冲突、`.clang-tidy` 检查项不支持、`RUNTIME_DEPENDENCY_SET` 不支持；前两项已在 `entry/src/main/cpp/CMakeLists.txt` 与 `.clang-tidy` 中处理，仍遇到新工具链报错时先核对 SDK 版本（推荐 API 26.0.1 / compatible 6.1.1(24)）。

> ⚠️ 用 DevEco Studio 自动签名后，`ohos-app/build-profile.json5` 会写入本机签名配置，提交前务必还原为不含签名的模板；`*.p12`/`*.cer`/`*.p7b`/`.sign/` 等签名材料同样不入库。

### 原生依赖与 `PAL4_BUILDENV_ROOT`

仓库不携带任何预编译 `.so`/`.a` 或第三方源码树。`entry/src/main/cpp/CMakeLists.txt` 优先使用工程本地 `game/ports/harmonyos/thirdparty/prebuilt/`，缺失时回退到 `PAL4_BUILDENV_ROOT`（默认 `F:/BuildEnv`，可用环境变量或 `-DPAL4_BUILDENV_ROOT=<dir>` 覆盖）。所需目录结构：

| 依赖 | 版本 | 相对路径（相对于根目录） | 用途 |
|---|---|---|---|
| SDL3 (OHOS 适配版) | 3.2.x，含 `provideArkTSObjects` | `ThirdParty/OHOS_Prebuilt/Diablo/thirdparty-out/arm64-v8a/SDL3-shared/include` | ArkTS 输入桥 `pal4_input.cpp` 头文件 |
| sdl2-compat | 2.0.x (OHOS arm64-v8a) | `ThirdParty/OHOS_Prebuilt/Diablo/thirdparty-out/arm64-v8a/sdl2compat`（含 `lib/cmake/SDL2`、`lib/libSDL2_mixer-2.0.so.0`、`include/SDL2`） | SDL2/Mixer 兼容层 |
| FFmpeg | 6.x/7.x (OHOS arm64-v8a) | `ThirdParty/OHOS_Prebuilt/FFmpeg/thirdparty-out/arm64-v8a/openswd3e`（`lib/libav*.a`，`include/`） | Bink 过场解码 |
| OpenAL Soft | `dc7d7054a5b4f3bec1dc23a42fd616a0847af948` 源码包 | `download/openpal4-deps/openal-soft-pinned.tar.gz` 与 `openal-soft-src/openal-soft-dc7d7054a5b4f3bec1dc23a42fd616a0847af948` | `AL_SOFT_loopback` 音频桥 |
| FreeType | `VER-2-13-3` 源码 | `download/openpal4-deps/freetype-src/freetype-VER-2-13-3` | 字体渲染 |

运行时还需将 `libSDL3.so`、`libc++_shared.so`、`libSDL2-2.0.so.0`、`libSDL2_mixer-2.0.so.0` 放入 `ohos-app/entry/libs/arm64-v8a/`。以上依赖均为平台第三方库，从各项目官方发布页获取并按上述目录摆放，不在本仓库分发。

SDL2_mixer 须在同一个前缀下同时提供 `include/SDL2/SDL_mixer.h` 和 `lib/libSDL2_mixer-2.0.so.0`。默认依次检查已选的 sdl2compat、旧版 `thirdparty/ohos-arm64-v8a` 和 BuildEnv 的 sdl2compat。独立安装时传 `-DPAL4_OHOS_MIXER_ROOT=<前缀>`。

### 着色器与高清 UI 清单生成

**着色器与 UI 是两条不同的构建路径。** 仓库不附带预编译着色器。新环境请安装宿主机的 Vulkan SDK（glslc）和 Python 3，放到 PATH，或向 CMake 传 `-DPAL4_GLSLC=<glslc路径> -DPython3_EXECUTABLE=<python路径>`。在添加 Vulkan 子项目之前，CMake 统一解析 `PAL4_OHOS_REGENERATE_SHADERS`：

- `AUTO`（默认）：快照完整才复用，否则从源码生成全部着色器。旧构建目录若缓存了 `OFF`，请改为 `-DPAL4_OHOS_REGENERATE_SHADERS=AUTO` 或使用新构建目录。
- `ON`：强制走宿主编译工具链。
- `OFF`：只读本地快照，缺件时配置阶段列出文件名。将已构建的 `pal4_harmonyos/ohos_shaders.h` 和 `pal4_harmonyos/vulkan/` 下的 6 个 `.spv`、3 个 `.inc` 放到同一目录（文件名见 [ohos_build_inputs.cmake](ohos_build_inputs.cmake)）。默认目录为本端 `generated_shaders/`，也可用 `-DPAL4_OHOS_GENERATED_SHADERS=<目录>` 指定。

**高清 UI**：从仓库根目录执行 `python tools/portable/prepare_harmonyos_app.py`（Python 3.10+），使用随源码提供的 85 项 `cpks.txt`、`ui.tsv` 与主线 `hd-ui.json`，并校验 UI 清单摘要。仅需重新生成索引时追加 `--ui-dir <高清UI目录>`。无需把 `ui.zip` 放进 HAP。安装时先校验已有 UI，缺失或不匹配才从 Gitee 下载，失败回退 GitHub Releases。完整 `PAL4.pal4data` 仍可离线导入。

### 存档覆盖与回归测试

本地导入按槽位暂存新文件并备份旧文件，再在应用沙箱内逐文件重命名替换，不预先删除旧档。若某个文件替换失败，该文件仍为原件，已替换的同槽文件逆序恢复；新建槽位则撤销已写入的文件。若恢复也失败，停止后续导入，在状态区提示恢复路径，保留 `filesDir/.pal4_import_<时间戳>_backup/`。这是文件操作异常时的回滚，不保证两个文件在进程被强制终止时一起提交。

从仓库根目录执行（CMake 3.22+、Node.js 22.13+）：

```powershell
cmake -P game/ports/harmonyos/test_build_inputs.cmake
node --test game/ports/harmonyos/tests/save_import.test.mjs
```

前者检查快照选择、缺件诊断和 SDL2_mixer 路径；后者在临时目录用宿主文件系统替代平台 API，执行实际存档服务，覆盖自动改名、槽位不足、分块写入、替换与回滚失败。均不接触真实玩家存档，不能替代 HAP 构建与真机回归。

### 资源导入与文件名后缀

把 `PAL4.pal4data`（3.2 GiB）放到手机「下载 / Download」目录，首次启动时点「导入 PAL4.pal4data」，在文件选择器中选中它即可。

- `AssetImporter.ets` **不设置 `fileSuffixFilters`**（默认显示全部文档），因此无论后缀大小写、传输时被追加 `.1`/`.download` 或丢失后缀，都能被选中；合法性由 ZIP 魔数 `PK\x03\x04` 校验，不依赖后缀。
- 导入时用异步 `fs.read`/`fs.write` 分块复制（主线程不阻塞，避免 >6s 触发 XCollie 冻结杀进程）到沙箱 `.pal4_import.zip`（`zlib.decompressFile` 要求后缀为 `.zip`），再解压并删除临时文件，峰值占用约 6.4 GiB。
- 必须选 **`PAL4.pal4data`**（内含 `gamedata/palactor.cpk` + `mods/openpal4/gamedatas/ui/sprites.txt`）；`gamedata.zip` 缺少高清 UI，会被明确拒绝。
- 不能硬编码 `/sdcard/Download/...` 直读（API 16 应用无公共目录直读权限），必须经文件选择器授权。

## 真机验证范围

1. **真机扩展回归**：已覆盖系统菜单、读档、系统设置、ESC 逐级取消、菜单界面纯触屏交互（虚拟控件自动隐藏）、反馈面板与长时间静置稳定性；剩余战斗（技能、胜负结算）、商店/物品与拼图/小游戏（需推进剧情存档后补测，确认这些界面是否同样无需按键辅助）。
2. **在线反馈**：端到端已打通（含截图、标记、场景快照、中文说明、设备派生匿名 ID 与服务器回执），详见 [反馈接收器协议](../../../tools/portable/game_feedback_receiver/README.md)。
