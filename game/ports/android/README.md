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
「显示帧率」「帧率曲线」可以在面板或启动器设置中独立切换，两处共用选择。
每 500 毫秒读取一次实际呈现帧计数，曲线保留最近 60 次采样（约 30 秒）。
两项都关时停止采样，失焦或切到后台时暂停，恢复时不把后台时间算作掉帧。

启动器「设置 → 在悬浮箭头中启用调试功能」默认关闭，打开后增加以下操作：
精、气、神分别给全队增加 100 点，不超过各自上限；战斗中直接作用于
战斗成员，非战斗时作用于队伍数据。锁血 100 只给存活成员设置精下限（上限不足
100 时取上限），不会降低更高的精，也不会自动复活。可点「取消锁血」，收起不解除。
「加钱 +1000」每点一次给公共背包增加 1000 文，遵守原有上限。
「怪物不再追击」阻止主动追击，已追击的怪物转为返回；不跳过接触遇敌或剧情战。
「1击毙命」仅在我方对活着的敌人实际扣血时生效，不绕过未命中、护盾或伤害转治疗。
总开关和帧率选项保存在启动器设置中。锁血、停止追击和一击毙命只影响本次运行，
箭头变为金色提示仍有调试开关生效。增益后的数值会随正常存档保存。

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

Android 双屏掌机使用[独立的 Android DS 工程](../android-ds/README.md)。普通 Android
工程不编译副屏代码，修改应用包名也不会启用双屏功能。

## 手机触屏操作

游戏以沉浸全屏显示，系统栏可以从屏幕边缘临时划出。主菜单、战斗界面、
对话和其他窗口使用直接触屏点击。

自由探索时，在屏幕左半边的空白位置按下即可唤出浮动摇杆，初始触点即为中心。
拖动可相对镜头移动，松手收起。右半边拖动旋转镜头，可与移动同时操作。
右下角提供「交互」和按场景开放的「跳跃」（按住蓄力，松手跳跃）。
进入菜单、剧情或切到后台时会释放场景触控输入。

所有使用虚拟摇杆的平台共用左上角小地图布局。指南针底座和地名框紧贴上沿向下延伸，
指南针、北字和地名保持正向。点击指南针可向下展开地图或收起。
地图和场景按钮优先响应点击，不会唤出摇杆。接入实体手柄后切回原版左下角布局，
拔掉后恢复左上角，保留展开状态。PC 和没有虚拟摇杆的触屏平台保持原版布局。

战斗选择指令或目标时也可在左半边按下并拖动摇杆。左右拨动切换目标，A 确认，
B 返回，X 从指令盘发起普通攻击。轻点可直接选择场上的敌人，拖动后松手不会确认。
打开战斗技能或物品列表后，列表接管触摸，避免左侧滚动变成摇杆操作。

游戏画面与触摸都使用当前 Android `SurfaceView` 的实际布局尺寸，而不是整块显示屏
或上一次的缓冲区尺寸。沉浸模式、挖孔区或系统栏改变可用区域后，在帧边界按设备
允许的范围更新 Vulkan 交换链；按上次请求尺寸去重，避免旋转时每帧重建。
该坐标修正独立于下方的 UI 优化开关。排查比例时要对比手机系统截屏和游戏内反馈：
反馈图按渲染区等比缩至最长边 1280，无法单凭它判定系统合成后的显示比例。

### 移动端 UI 优化

启动器「设置 → 移动端 UI 优化」默认开启，保存后在下次启动游戏时生效。
关闭后恢复原字体和触控尺寸，不影响浮动摇杆、小地图布局和陀螺仪开关。
该选项不更改游戏数据或存档；PC 和自动对照测试默认关闭。

- 共享 RmlUi 字体引擎只提高字形内抗锯齿像素的覆盖度，不向笔画间的空隙扩散；
  不改字号、行距和换行宽度。
  图片自带的文字和彩色图标不做加粗。
- 手指轻点小按钮附近时，优先保留直接命中的控件，否则选择最近的可用按钮。
  同距时不猜测。列表和滑轨优先，数量加减键不跨商品行；虚拟按键的大小和间距也随设置调整。
- 音量条可点击定位并接着拖动；列表、读档和说明文字的滚动条更易抓取。
  实体鼠标不经过按钮触摸修正。

### 战斗倾斜选目标与怪物属性

启动器「设置 → 陀螺仪切换战斗目标」默认开启。进入手动选目标时，以当时的握持角度为准：
左侧或右侧向下倾斜约 12°，按原有左右键顺序切换一次，回正至 5° 以内后可再次切换。
倾斜不会确认出招，仍需按 A 或点选目标。仅在前台且有多个合法目标时监听传感器；
没有相应传感器时仍可使用触屏或手柄。

选中怪物时自动显示游戏数据里的名称、等级、属性等说明，切换时同步刷新。
该提示不拦截点选，切到队友或结束选择时收起，不依赖陀螺仪开关。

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
