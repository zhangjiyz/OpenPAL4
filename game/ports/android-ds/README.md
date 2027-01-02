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

## 交换双屏显示

在启动器的「设置 → 画面」开启「双屏模式」，按需要选择「交换双屏显示」，保存后启动游戏。
启动器会记住选择。外接屏需要被 Android 识别为独立副屏，仅支持镜像的连接无法分屏。

| 交换双屏显示 | 本机屏幕 | 副屏 |
| --- | --- | --- |
| 关闭（默认） | 游戏画面和剧情 | 地图、菜单和战斗操作 |
| 开启 | 地图、菜单和战斗操作 | 游戏画面和剧情 |

交换后可用本机触屏操作菜单，手柄继续控制游戏。断开副屏后游戏回到本机屏幕，重新连接后恢复所选布局。

## CNB 手动发布

在 [PalmMuse/OpenPAL4DS](https://cnb.cool/PalmMuse/OpenPAL4DS) 切到 `dev` 分支，
由管理员或负责人点击「发布安卓双屏正式版」。推送代码、合并请求或打标签均不会触发发布。
流水线使用 8 核 Linux 节点，首次构建准备 JDK 17、Android SDK 35、NDK、CMake、Gradle、
SDL 和 FFmpeg，后续可复用构建镜像及节点上的 Gradle 缓存。

### 首次配置签名

1. 在 PalmMuse 组织中创建名为 `OpenPAL4DS-Secrets` 的 **CNB 密钥仓库**。
   参阅 [CNB 密钥仓库说明](https://docs.cnb.cool/zh/repo/secret.html)。
   限制发布分支的写权限，尤其要检查流水线和签名脚本的变更。
2. 在持有原双屏签名的 Mac 上，从项目根目录执行 `python3 .cnb/prepare_signing.py`。
   脚本核对旧包证书，仅将本机 `~/.android/debug.keystore` 中对应的密钥用随机密码重新封装，
   将密钥配置复制到剪贴板。原文件不变。请妥善备份原始密钥。
3. 仅在上述密钥仓库的网页编辑器中创建 `main` 分支根目录的 `android-ds.yml`，
   粘贴并保存，再用 `pbcopy < /dev/null` 清空剪贴板。内容含私钥和密码，禁止放入源码或构建日志。
   访问范围限定在本项目 `dev` 分支的手动发布事件。密钥仅由签名阶段导入。
   发布阶段读取平台自动提供的临时 `CNB_TOKEN`，需要本仓库的 Release 和代码写权限。

### 发布前检查

- 双屏版与普通 Android 共用版本名 `android.txt`。每次发布双屏新包时递增
  [双屏构建号](../../../launcher/versions/android-ds-code.txt)，保留普通版的 `android-code.txt`。
  在[双屏更新说明](../../../launcher/versions/android-ds-notes.txt)顶部添加对应版本名和构建号的记录。
- 正式包使用 `org.pal4.port.dual`，仅包含 ARM64，关闭调试、开启双屏在线更新，不带游戏数据。
  签名必须匹配双屏 0.1.39 c41 证书，校验 v2、v3 签名和 APK 对齐后生成清单。
- 流水线为本次提交创建 CNB Release，上传签名 APK、`latest.json` 和 `SHA256SUMS.txt`。
  匿名下载并核对大小与哈希后，才将同一清单写入 `updates` 分支根目录的
  [android-ds.json](https://cnb.cool/PalmMuse/OpenPAL4DS/-/git/raw/updates/android-ds.json)。
  首次发布自动创建该分支，后续保留分支中的其他文件。回读确认后才算完成。
- 如果附件上传或回读失败，先检查 Release 和 `updates` 分支各自的状态。
  已发布的标签和同名附件不会被覆盖。重新构建产生不同文件时需使用新构建号。
  旧包若关闭了在线更新，需先手动覆盖安装一次已签名的新版本。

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

双屏版从 [PalmMuse/OpenPAL4DS](https://cnb.cool/PalmMuse/OpenPAL4DS) 获取更新清单、
更新说明和 APK。双屏更新失败时不会回退到普通安卓仓库。普通安卓更新和高清 UI 资源
仍使用上游 CNB 和 GitHub 双源。

普通版使用 `-Ppal4OnlineUpdates=true`，双屏版单独使用 `-Ppal4DsOnlineUpdates=true`。
两个开关默认关闭。GitHub Actions 测试包保持关闭，CNB 手动发布仅开启双屏开关。

| 版本 | 清单路径 | 标签示例 | 已签名更新包示例 |
| --- | --- | --- | --- |
| 普通版 | `updates/android.json` | `android-v0.1.27-c28` | `OpenPAL4-Android-0.1.27-arm64-update.apk` |
| 双屏版 | `updates/android-ds.json` | `android-ds-v0.2.0-c45` | `OpenPAL4-Android-DS-0.2.0-c45.apk` |

清单字段沿用[安卓发布格式](../../../launcher/ports/android/ANDROID_RELEASE_UPDATES.md)。双屏 APK 文件名中的版本和构建号须与清单一致，
可选的 `platform` 字段须为 `android-ds`。发布时沿用原应用 ID 和签名。GitHub Actions 的未签名测试包不能用作在线更新。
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

在启动器的「游戏设置」中选择「画面」，开启「双屏模式」并点击「保存」，再启动游戏。默认关闭。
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
启动器设置里的「调试」页的「启用调试功能」只控制额外的调试选项。
剧情期间不可用的入口会变灰。

地图与战斗界面按下屏可用区域等比缩放控件，4:3 下保持原布局。场景地图利用多出的空间
显示更多地形，标题和工具栏分别贴顶、贴底，快捷键在右侧居中。战斗行动条贴顶，
队员卡片按可用高度分布，指令与列表在操作区居中，底部信息栏和返回按钮贴底。

从副屏或手柄打开系统菜单，主屏保留进入菜单前的场景。系统菜单沿用单屏的 RmlUi
全屏布局，按下屏宽高比排版。主屏渲染区域容纳不下时，先等比缩小渲染尺寸，
再等比显示到下屏。触摸坐标按菜单实际显示区域换算。点击原版关闭按钮或
使用手柄返回。副屏菜单画面约每 60 毫秒更新一次。没有可用场景快照或 Vulkan
表面不支持恢复场景时，菜单在主屏显示。手柄映射和游戏存档格式不变。

地图底部的菜单按钮与原版工具栏共用贴底位置和间距。回归时分别轻点、长按后松开、
滑出取消，并尝试灰色按钮。有效点击应从按下到菜单首帧连续保持金色，切换时位置不跳动。
关闭菜单或取消点击后应恢复原色。分别测试读档后首次打开和重复打开。用触屏和手柄
关闭菜单时，地图首帧应同时恢复头像、帮助和当前可用的右侧按钮。剧情或场景禁用的
功能应保持禁用，不能沿用打开菜单前的权限。

战斗时下屏显示行动顺序、队员状态和原版指令菜单，上屏保留战斗场景和剧情提示。
怪物信息栏和选敌列表按个体显示当前血量和最大血量。胜利动画在下屏居中显示。
评级、经验、升级提示和奖励沿用原版结算页，顶部对齐、左右居中。轻触下屏或使用手柄
确认键推进。人物动作和特效仍在上屏。

### 下屏适配与回归

修改下屏时按当前可用宽高计算布局和触摸范围，随窗口尺寸变化重新计算。原版结算页
使用能完整放下的最大整数 4:3 画面，剩余区域显示场景背景。检查 Duo 的 1280×960、
索尔的 1240×1080 和缩放后的 827×720，并覆盖宽屏。检查四张角色卡、长怪物名、
多目标各自的血量、升级与掉落提示，连续战斗时复查精气神比例。
真机回归时分别检查关闭和开启双屏、后台恢复、副屏断开、手柄和下屏触控、
切换地图、打开菜单以及进入战斗的第一帧。
交换前后分别检查两屏分辨率、菜单点击位置和手柄输入。游戏过程中拔插副屏，
确认主画面能在两块屏幕间恢复，浮层不重复，已选移动速度不变。
