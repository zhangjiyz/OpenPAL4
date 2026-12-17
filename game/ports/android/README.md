# 安卓开发与调试

## Android VK 开发包

VK 使用与 Windows、Switch 共用的 SDL 游戏入口和 RmlUi。用本机 Android SDK
的 CMake 3.31.6、NDK 27.2.12479018、SDL2 2.32.10、SDL2_mixer 2.8.1 和相应 ABI 的
Bink FFmpeg 静态库构建。打包只增加从仓库着色器编译的 SPIR-V，游戏数据
和该安装所需的 OpenPAL4 UI 资源由测试者提供。

```powershell
./game/ports/android/android-dev.ps1 build -Abi x86_64 -BuildWorkers 10 `
  -OutputRoot G:/codex-builds/pal4/android-vulkan `
  -FfmpegRoot H:/PAL4/builds/android-runtime-deps/ffmpeg
./game/ports/android/android-emulator.ps1 start -Name pal4_api35_16g -Port 5558 -Gpu auto -RequireVulkan
./game/ports/android/android-emulator.ps1 status -Name pal4_api35_16g -Port 5558 -RequireVulkan
./game/ports/android/android-dev.ps1 deploy -Device emulator-5558 `
  -OutputRoot G:/codex-builds/pal4/android-vulkan
./game/ports/android/android-dev.ps1 run -Device emulator-5558
```

手机用 `-Abi arm64-v8a` 构建，`-FfmpegRoot` 下需有对应 ABI 的 Bink 静态库。
`build-bink-ffmpeg.sh` 可从现有 FFmpeg 源码和 Linux NDK 生成该目录。

### 完整离线安装包

用上面的 `build` 命令指定 `-Abi arm64-v8a -OfflineInstaller`。
将产出的 APK、已有安装的 `gamedata` 和带
`deployment.json` 的高清 UI 目录传给打包脚本。脚本把对白和音效原样合为一个
`PALSound.cpk`，再用 Android SDK Build Tools 对齐并签名。

```powershell
python ./game/ports/android/package_offline_apk.py `
  --base G:/codex-builds/pal4/android-vulkan/app/outputs/apk/debug/app-debug.apk `
  --gamedata I:/Games/original/gamedata --ui H:/PAL4/steamOriginal/ui/rmlui `
  --build-tools H:/PAL4/Tools/android/sdk/build-tools/35.0.0 `
  --cpk-tool D:/tools/pal4_cpk_tool.exe `
  --keystore "$env:USERPROFILE/.android/debug.keystore" `
  --output G:/codex-builds/pal4/android-vulkan/OpenPAL4-arm64-offline.apk
```

首次启动在应用专属目录校验并解包资源，音频只写入一个归档，完成后直接进游戏。设备需同时容纳
APK 和解开的资源。已有资源保留原文件，已有存档也继续读取。此打包方式使用本机调试签名，
供本地试玩。

### 手动准备开发包资源

常规开发包首次启动时创建应用的外部 `PAL4` 数据目录。保留
`PAL4/gamedata` 和 `PAL4/save` 布局，并将这套 UI 资源放在
`PAL4/mods/openpal4/gamedatas/ui`。可用 `run -LoadSlot 0` 检查私有测试档，
或用 `logs` 获取独立的 Vulkan 运行日志。Windows 上默认
从 Android 工具目录的 `downloads` 查找 SDL 源码，可用 `-Sdl2Root` 和
`-SdlMixerRoot` 指定其他位置。

### 启动器和在线更新

从手机桌面打开 PAL4 后，启动器以横屏全屏显示，提供「启动游戏」「检查更新」
「设置」「导入游戏数据」和「单独导入存档」。触屏和实体手柄都可以操作；版本、更新和导入结果
显示在启动器内。发现未处理的崩溃报告时，才显示上传入口。

使用 [制作器 1.2.0](../../../tools/portable/PAL4_DATA_PACKAGE.md) 生成独立的 .pal4save，
通过「单独导入存档」选择文件。默认跳过已有槽位；勾选覆盖仅影响包内同号槽位，
原档与配图备份到 PAL4/save/.openpal4-save-backups/ 的独立目录。
完整 .pal4data 导入仍然不会覆盖存档。见[共享启动器边界](../../core/launcher/README.md)。

游戏内点屏幕边缘的小箭头展开或收起面板，拖动箭头可移动并记住位置。
紧凑面板首行是「问题反馈」「返回主界面」，下面是「自动剧情推进」「自动10倍速」。
「返回主界面」需确认，取消不退出，确认后返回游戏标题页，不自动存档。反馈打开时隐藏箭头，关闭后恢复。
两项勾选默认关闭，分别记住选择。只开「自动剧情推进」时，当前页逐字显示完后
留出阅读时间再翻页，最后一页等待配音结束。只开「自动10倍速」不会自动快进。
同时勾选时，过场按手动长按 10× 的规则快进和翻页，不等待配音，恢复自由移动即停止。
不会代选剧情选项、跳过影片或操作战斗。仍可手动点击或按住 10× 快进。
启动器「设置 → 在悬浮箭头中启用调试功能」默认关闭，打开后同一面板增加四项操作。
精、气、神分别给全队增加 100 点，不超过各自上限；战斗中直接作用于
战斗成员，非战斗时作用于队伍数据。锁血 100 只给存活成员设置精下限（上限不足
100 时取上限），不会降低更高的精，也不会自动复活。可点「取消锁血」，收起不解除。
总开关保存在启动器设置中；锁血不是存档属性。增益后的数值会随正常存档保存。

游戏内「设置 → 显示 → 画质档」默认选「流畅远景」，在植被密集的场景减少远处小型遮罩物件的绘制。
选择「完整远景」并应用即可恢复原来的绘制范围。此项与启动器的抗锯齿设置相互独立。

设置中的场景抗锯齿（MSAA）默认为关闭，可选 2×、4×，保存后下次进入游戏生效。
主画面按颜色和深度附件都支持的倍数创建；不支持或分配失败时降低倍数或关闭，
离屏目标不增加采样。建议先试 2×，帧率不稳或发热时关闭。实际倍数见
运行日志 main MSAA 和 status.json 的 scene_samples（0 表示关闭）。

Android VK 的动态顶点与索引按已完成的命令槽复用映射页，不按每个绘制序号
保留历史最大网格。场景页默认 512 KiB，UI 和特效页 64 KiB，超大网格单独扩容。
排查方向性卡顿时，用隔离存档和 `--profile-frames` 对比转向前后同一段：
M03/1、剧情 20600、MC001 的镜头 132（左侧倒树、右侧坡地）。
核对 `raster.draws`（非空网格提交数）、`raster.alloc`（新建动态缓冲数）、
`raster.bytes`（池容量）及 `dff`（剔除数/测试数），注意区分首次载入与稳定帧。
`shadow.mask_submit` 包含等待之前 GPU 工作的时间，不能直接当成阴影绘制耗时。

从 0.1.16 开始，进入启动器会在后台检查更新。只有发现新版本时，版本号旁才会出现带金色圆点的下载图标。
点图标查看版本、大小和更新说明；选「稍后」不下载，点底部「更新」才开始下载并显示进度。
离线仍能启动游戏；可点「检查更新」手动重试。下载后校验大小和 SHA-256，再显示 Android 的安装确认。
安装完成后尝试重新打开启动器，不会自动进入游戏。0.1.17 起，若系统限制自动打开，可点「更新完成，点击打开」通知返回。
Android 13 及以上仅在首次点「更新」且未授权时请求通知权限。拒绝不影响安装；没有通知权限或从尚不支持该授权的旧版升级时，请从桌面打开。
首次通过启动器更新时，需要在系统里允许 PAL4 安装应用。同包名、同签名覆盖安装会继续使用已有资源和存档。

新构建从公开 Gitee 仓库的固定清单读取更新，APK 从清单指定的安卓 Release 下载。核心、PC、Switch
可以共用该仓库，各平台标签和版本独立。客户端构建参数、Release 附件清单
以及早期测试客户端的一次性迁移见 [Gitee 更新发布流程](GITEE_RELEASE_UPDATES.md)。

### 崩溃报告

启动器发现待处理的闪退时，会保留一份报告并显示「上传崩溃报告」。点击后将 PAL4 的
版本、退出原因、可用堆栈和相关运行日志发往项目服务器，成功后显示报告编号。
上传失败可以重试。系统崩溃记录从 Android 11 起可用，Android 12 起可以附带系统保存的原生堆栈。
SDL 捕获异常后返回启动器时，也会检查游戏日志中的失败记录。

### 游戏内问题反馈

Windows、Switch、Android VK 共用屏幕上方的「问题反馈」。点开即截取当前游戏帧，
点预览图可以编号标记、给标记添加说明，也可以撤销。反馈页预览随报告附带的界面、场景、剧情和角色坐标；
昵称与评论可编辑，只有按下「提交」才会发送到项目服务器。测试员编号以匿名设备标识绑定；
不附加原始内存、系统设备码、存档或日志。Windows 可按 F11；手柄可同时按下
Back/Start（Switch 为 −/+），再用方向键选择操作。服务端管理方法见
[反馈接收器](../../../tools/portable/game_feedback_receiver/README.md)。

## 双屏掌机

在启动器的「设置」中勾选「双屏模式」并确定，再启动游戏。默认关闭。
有可用副屏且连接手柄时，探索画面隐藏常驻小地图、头像和菜单按钮。
剧情对白、立绘、选项、场景教学、战斗和需要对齐场景的提示保留在主屏。
没有手柄时主屏保留触屏操作。进入后台或断开副屏会释放副屏窗口，恢复单屏操作。
系统若同时连接投屏设备，副屏内容也可能显示在该设备上。

副屏显示场景、队伍的精气神以及游戏允许打开的菜单入口。点击罗盘展开全图，
可拖动、缩放或点「跟随」回到人物位置。室内没有小地图时显示世界地图装饰。
剧情加速、影片跳过和浮动工具也在副屏。剧情期间不可用的入口会变灰。

从副屏或手柄打开系统菜单，主屏保留进入菜单前的场景。原版菜单使用副屏内
能容纳的最大 4:3 画布。以 1280 × 960 的下屏为例，文字排版、Vulkan 视口和
副屏位图都使用 1280 × 960，按像素直接显示。如果主屏渲染区域更小，则使用
主屏能容纳的 4:3 尺寸，在副屏等比放大。点击原版关闭按钮或
使用手柄返回。副屏菜单画面约每 60 毫秒更新一次。没有可用场景快照或 Vulkan
表面不支持恢复场景时，菜单在主屏显示。手柄映射和游戏存档格式不变。

开发时可用 Gradle 属性 `-Ppal4ApplicationId=org.pal4.port.dual` 和
`-Ppal4AppLabel=OpenPAL4-Dual` 生成独立测试应用。独立包使用自己的游戏数据、
设置和存档目录。设备验证时先关闭双屏启动一次，再开启并重启游戏，
检查副屏触摸后主屏仍接收输入、切换场景后地图更新、切到桌面后副屏释放及返回时恢复。

## 手机触屏操作

游戏以沉浸全屏显示，系统栏可以从屏幕边缘临时划出。主菜单、战斗界面、
对话和其他窗口使用直接触屏点击。

自由探索时，左下摇杆随按下的位置在活动区内浮动，推向任意方向可相对镜头移动。
在右半边拖动可旋转镜头，可同时操作摇杆和镜头。右下按钮中，A 用于互动，
B 打开系统页，X 使用场景技能，Y 按住蓄力、松手跳跃。可用动作受当前场景和剧情限制。
进入菜单、剧情或切到后台时会释放场景触控输入。

战斗选择指令或目标时仍显示左摇杆。左右拨动切换目标，A 确认，B 返回，
X 从指令盘发起普通攻击。也可直接点选场上的敌人。锁定目标后会显示原版选敌标记。

### USB 和蓝牙手柄

在 Android 系统中连接手柄后，沿用 Switch 版的现代手柄操作。连接时隐藏虚拟摇杆和按键，
断开后恢复。菜单和战斗仍可直接触屏点击。

| 操作 | 按键 |
| --- | --- |
| 场景移动和镜头 | 左摇杆移动，右摇杆旋转镜头 |
| 确认、交互和返回 | A 确认或交互，B 返回 |
| 场景系统菜单和小地图 | Start 打开菜单，LB 开关小地图 |
| 跳跃和剧情快进 | 支持跳跃的场景按住 A 蓄力、松开跳跃，普通剧情按住 X 十倍速 |
| 战斗指令和目标 | 方向键选择，A 确认，B 返回，X 从指令盘发起普通攻击 |
| 游戏内菜单 | LB/RB 切主分页，LT/RT 切子分页 |

## 同机位回归

调试包接受 `parity_case=title` 和 `parity_case=load`。将桌面测试使用的游戏数据
复制到应用外部的 `PAL4/vk-parity/gamedata`，将对应 RmlUI 资源放入应用私有
`files/ui/rmlui`，将同一份 0 号档的 DAT 和 PNG 放入 `files/vk-parity/saves/save`。
测试使用 800×600 逻辑画布，关闭阴影，保留正常标题和读档控制流程。

```powershell
adb -s emulator-5558 shell am start -W -n org.pal4.port/.VulkanActivity --es parity_case load
adb -s emulator-5558 shell run-as org.pal4.port cat files/vk-parity/load/logs/status.json
```

对照读档列表、确认框和首个就绪场景的 BMP，以及 `status.json` 中的剧情、地图、
相机、角色坐标和应用状态。标题有动画，比较标题截图时记录捕获时刻。

石沉溪洞回忆回归使用调试包的 `parity_case=cave_memory`。向应用私有
`files/vk-cave-memory` 放入剧情 10600 的 M01/1 存档 `save/0.dat`，以及
`opening_inputs.txt` 和 `m01_cave_memory_near_waypoints.txt`，分别命名为
`inputs.txt` 和 `waypoints.txt`。脚本从洞内触发回忆。核对 `logs/runtime.log` 中剧情
10601 的 136、137 调用，以及剧情 10602 返回并重新载入 M01/1。

2026-12-01 在 Android 35 模拟器用 x86_64 原生 ABI 和 arm64-v8a 翻译运行
分别完成 0 号档读入 M01/1。x86_64 另测标题触屏进入 Bink 片头和 HOME 热恢复。
这些结果覆盖指定检查点，手机硬件和 Switch 的同档运行需要各自验证。

旧 GLES/CEGUI 路径的构建说明和历史验收记录已归档至 [Android GLES 历史记录](../../../docs/history/android/ANDROID_GLES_HISTORY.md)，不作为当前 VK 构建和验收指南。
