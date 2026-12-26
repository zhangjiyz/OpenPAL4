# Android DS 双屏掌机

双屏版由本 fork 在 `dev` 分支维护，定期合并上游 `main` 的游戏和启动器更新。

| 构建目标 | Gradle 工程目录 | 默认应用 ID | 指定 `pal4OutputRoot` 后的输出子目录 |
| --- | --- | --- | --- |
| 普通 Android | `game/ports/android` | `org.pal4.port` | `app/`、`native/` |
| Android DS | `game/ports/android-ds` | `org.pal4.port.dual` | `android-ds/app/`、`android-ds/native/` |

两个工程共享 Android 应用模块和 Gradle 插件版本，分别维护 Gradle 任务记录。
双屏版沿用已有双屏测试包的应用 ID、存档位置和显示设置。普通版和双屏版的数据相互独立。
原来只传 `-Ppal4ApplicationId=org.pal4.port.dual` 的脚本需要切换工程目录，
以免把普通版装到双屏版的位置。

## GitHub Actions 测试包

推送到 `dev` 不会自动构建。手动构建完成后，在 [Dev full build](../../../.github/workflows/dev-build.yml)
的运行记录中下载 `OpenPAL4-VK-android-ds-<提交号>`。解压后可通过 `SHA256SUMS.txt`
校验 APK。工作流使用双屏 Gradle 工程，检查副屏类和 JNI 入口。与普通 Android CI
一样，产物是未签名的 arm64 测试包，安装前需要自行签名。CI 包名为
`org.pal4.port.dual.ci`，与本地双屏版分开安装，数据和存档不共享。

## 构建和检查

依赖和 SDK 版本见[Android 开发说明](../android/README.md)。在仓库根目录执行以下命令，
将 `SDL2_ROOT`、`SDL_MIXER_ROOT` 和 `FFMPEG_ROOT` 设为对应的绝对路径。
首次从旧的混合构建迁移时，使用新的输出目录或先执行普通工程的 `:app:clean`，
避免旧版 Java 类留在增量缓存中。

```sh
out="$PWD/build/ports"
for port in android android-ds; do
    gradle -p "game/ports/$port" :app:assembleDebug \
        -Ppal4OutputRoot="$out" -Ppal4Abis=arm64-v8a \
        -Ppal4Sdl2Root="$SDL2_ROOT" -Ppal4SdlMixerRoot="$SDL_MIXER_ROOT" \
        -Ppal4FfmpegRoot="$FFMPEG_ROOT"
done
python3 tools/ci/verify_apks.py \
    "$out/app/outputs/apk/debug/app-debug.apk" \
    "$out/android-ds/app/outputs/apk/debug/app-debug.apk"
```

覆盖测试包时还要沿用签名，并传入对应的 `-Ppal4VersionName` 和不低于已安装版本的
`-Ppal4VersionCode`。检查脚本默认核对表中的应用 ID、更新分支、DEX、每个 ABI 的 JNI 入口和战斗菜单渲染标记。
检查 CI 包时增加 `--ci`。如未将 Android SDK 的 build-tools 加入 PATH，可用 `--aapt` 指定 aapt 的路径。

## 在线更新与反馈

普通版继续使用 `pal4GiteeReleaseRepo`，双屏版另用 `-Ppal4DsGiteeReleaseRepo=owner/repo`。
双屏构建会拒绝非空的普通版更新参数，包括从 Gradle 环境变量继承的参数。
本地默认不开启更新，CI 强制清空两个仓库参数。两个渠道可以使用同一个仓库，各自维护清单分支和发布标签。

| 版本 | 清单路径 | 标签示例 | 已签名更新包示例 |
| --- | --- | --- | --- |
| 普通版 | `updates/android.json` | `android-v0.1.27-c28` | `OpenPAL4-Android-0.1.27-arm64-update.apk` |
| 双屏版 | `android-ds-update/latest.json` | `android-ds-v0.1.27-c28` | `OpenPAL4-Android-DS-0.1.27-c28.apk` |

清单字段沿用[安卓发布格式](../../../launcher/ports/android/GITEE_RELEASE_UPDATES.md)。双屏 APK 文件名中的版本和构建号须与清单一致，
可选的 `platform` 字段须为 `android-ds`。发布时沿用原应用 ID 和签名。CI 生成的未签名 APK 只能用于测试。
游戏反馈仍使用 `android` 平台字段，双屏版本号以 `ds-` 开头，不影响应用版本或更新比较。

## 平台边界

- `settings.gradle` 复用普通 Android 应用模块，`port.gradle` 只为本工程加入
  `java/` 的副屏窗口、触摸面板、显示设置和浮层实现。
- `port.cmake` 在创建游戏库之前统一启用 `PAL4_ANDROID_DUAL_SCREEN`，以保证类声明一致。
  普通 Android、Windows、Switch 都不定义该宏。新增双屏逻辑放在本目录的 `cpp/` 下。
- 副屏断开或快照传输失败时，游戏将浮层移回主屏。没有新画面时继续轮询，不会关闭副屏。
  切到后台或拔屏时保留本次游戏的移动档位，重新启动游戏后使用默认档位。
- SDL、Vulkan 和 RmlUi 的双屏调用点用专用宏保护。依赖私有实现的战斗面板和帧捕获
  通过 `.inl` 在对应的实现文件内编译。上游原有的 Android 触控仍使用 `__ANDROID__`。

### 战斗菜单回归检查

下屏从原版菜单的选中状态读取仙术、特技、物品分类。列表滚动走原版上下键，
点击坐标按原版 `WinSelect` 窗口换算。菜单关闭时，对应的视图和缓存一同释放。
同步上游时如果分类按钮的名称、顺序或布局发生变化，核对
[`battle_selector.h`](cpp/battle_selector.h) 与原版 `RmlCombatSelectors` 的定义。

在仓库根目录可以单独测试分类、空列表、缓存失效、滚动和点击坐标。

```sh
mkdir -p build
c++ -std=c++20 game/ports/android-ds/tests/battle_selector_tests.cpp -o build/battle-selector-tests
./build/battle-selector-tests
```

## 双屏掌机

在启动器的「设置」中勾选「双屏模式」并确定，再启动游戏。默认关闭。
有可用副屏时，按下手柄按键或移动摇杆即可激活手柄，探索画面随之隐藏常驻小地图、头像和菜单按钮。
强制显示虚拟按键时，主屏保留触控界面。
剧情对白、立绘、选项、场景教学、战斗和需要对齐场景的提示保留在主屏。
没有手柄时主屏保留触屏操作。进入后台或断开副屏会释放副屏窗口，恢复单屏操作。
系统若同时连接投屏设备，副屏内容也可能显示在该设备上。

副屏显示场景、队伍的精气神以及游戏允许打开的菜单入口。点击罗盘展开全图，
可拖动、缩放或点「跟随」回到人物位置。室内没有小地图时显示世界地图装饰。
剧情加速、影片跳过和浮动工具也在副屏。探索和战斗时，点击副屏边缘的小箭头
展开快捷工具，可拖动箭头调整位置。世界地图和全屏系统菜单会暂时隐藏箭头。
点击「返回主界面」并在主屏确认后，回到游戏标题页，不自动存档。
启动器设置里的「在悬浮箭头中启用调试功能」只控制额外的调试选项。
剧情期间不可用的入口会变灰。

地图与战斗界面按下屏可用区域等比缩放控件，4:3 下保持原布局。场景地图利用多出的空间
显示更多地形，标题和工具栏分别贴顶、贴底，快捷键在右侧居中。战斗行动条贴顶，
队员卡片按可用高度分布，指令与列表在操作区居中，底部信息栏和返回按钮贴底。

从副屏或手柄打开系统菜单，主屏保留进入菜单前的场景。系统菜单沿用单屏的 RmlUi
全屏布局，按下屏宽高比排版。主屏渲染区域容纳不下时，先等比缩小渲染尺寸，
再等比显示到下屏。触摸坐标按菜单实际显示区域换算。点击原版关闭按钮或
使用手柄返回。副屏菜单画面约每 60 毫秒更新一次。没有可用场景快照或 Vulkan
表面不支持恢复场景时，菜单在主屏显示。手柄映射和游戏存档格式不变。

战斗时下屏显示行动顺序、队员状态和原版指令菜单，上屏保留战斗场景和剧情提示。
真机回归时分别检查关闭和开启双屏、后台恢复、副屏断开、手柄和下屏触控、
切换地图、打开菜单以及进入战斗的第一帧。
