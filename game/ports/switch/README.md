# Switch 章节测试入口

## Vulkan 开发入口

### 启动器

首次安装只需将下载的主 NRO 改名为 `pal4_vulkan.nro`，放在
`sdmc:/switch/pal4-vulkan/`，从 hbmenu 打开。导入 `.pal4data` 时会自动建立
游戏资源目录。日常在线升级只替换主 NRO，不需要安装额外组件。

[启动器源码](../../../launcher/ports/switch) · [共享流程与测试](../../../launcher/README.md)。本地发行包用
`python game/ports/switch/package_launcher.py pal4_vulkan.nro OUT --notes "更新说明"`
生成；OUT 选空目录。默认只生成主 NRO、`latest.json` 与校验清单。Release
附件仍名为 `latest.json`，在线更新读取 `updates` 分支根目录的 `switch.json`
（`https://gitee.com/betesla/OpenPAL4/raw/updates/switch.json`）。旧启动器通过
`switch-update` 兼容标签读取原路径 `latest.json`，新启动器不回退到旧路径。
默认仓库 betesla/OpenPAL4；本地打包不会自动上传。

「关于」显示[核心版本](../../../launcher/versions/core.txt)和
[Switch 版本](../../../launcher/versions/switch.txt)。NACP、文件名、标签及更新判断
只使用 Switch 版本。打包会核对 NRO 中的 NACP，并将版本文件写入清单的
`coreVersion`、`portVersion` 字段，兼容字段 `versionName` 始终等于 `portVersion`。
旧清单只有 `versionName` 时仍可使用；仅核心版本变化不会提示升级或重发旧包。

如 0.1.2 在检查更新时提示 SSL 证书错误，先检查主机日期和时间。仍失败时，
从 [Gitee 发行版](https://gitee.com/betesla/OpenPAL4/releases) 或
[GitHub 发行版](https://github.com/betesla/OpenPAL4/releases) 下载 0.1.3
或更新的 Switch 主 NRO，按上面的路径手动替换一次，原 HOME 入口和存档不变。
新版本从只读 RomFS 加载更新和反馈服务的[根证书](certs/README.md)，
不需要在 SD 卡安装证书。参见[双端发布](../../../docs/BUILDING.md#switch-releases)。

仅在本地修复缺失的旧 HOME 入口时，追加 `--home-entry pal4_dev_launcher.nro`
生成双 NRO 修复包。使用同一构建的 **OpenPAL4 HOME** 文件，不是旧 P4Dev。
修复包及转发程序不随公开版本分发。

从 hbmenu 打开 PAL4 Vulkan 或从旧 HOME 图标启动，均直接显示同一中文启动器。
原 HOME 图标的固定路径 `sdmc:/switch/pal4-dev/pal4_dev_launcher.nro` 现在只做
无界面转交，不再显示 P4Dev。升级时只需更新 `pal4_vulkan.nro`，无需两套菜单。
方向键或摇杆选择、A 确认、B 返回，也可直接点按四张卡片、底部按钮、文件切换及复选框。
启动前显示数据检查结果；缺少资源时直接指出具体目录、文件或未完成的导入。
首次使用可点按数据提示或进入「使用帮助」；「关于」列出构建日期、Git 短提交号、
发布页、支持群和致谢，并显示可直接扫描的 Gitee 项目二维码（离线内置）。
长文本可用方向键上下滚动，或点按下方的「上翻」「下翻」。
勾选覆盖后，确认操作与「导入」位置分开，避免连点覆盖。
应用内的标题、读档、剧情、战斗和系统界面复用已有点击入口。
触屏只接受单指点击，松手触发一次；不模拟摇杆、滑动或额外的虚拟按键。
启动器第一帧提交后将版本和实际路径写入 `sdmc:/switch/pal4-vulkan/boot.log`。
网络可用且配置发行仓库时自动检查更新；仅发现新版才显示版本号右侧的下载图标。
点按图标或在上排向上选择，查看版本与说明。确认才下载，进度页可取消，校验完成后再次确认安装。
可在首页按 X 手动重新检查。构建参数
`-DPAL4_SWITCH_UPDATE_REPO=owner/repo` 指定公开 Gitee 仓库；
未配置时离线功能仍可用。检查过程中可以先进入数据导入，亦可启动或退出；
启动或退出时会取消联网任务。更新只允许覆盖本次实际启动的
`sdmc:/switch/pal4-vulkan/pal4_vulkan.nro`，其他入口需手动更新。

清单重定向必须使用 HTTPS，保持仓库名及 `/raw/updates/switch.json` 路径；
仅允许 Gitee 主站及其原始文件 CDN。安装包仍按同仓库 Release、编号附件和
Foruda 下载路径分别校验。可在安装了 libcurl 开发包的 Linux 主机上，从仓库根目录运行
`c++ -std=c++20 -I. launcher/ports/switch/tests/update_urls_tests.cpp -lcurl -o /tmp/switch-urls && /tmp/switch-urls`
离线验证，不会访问线上服务。

仅在存在有效且未提交的游戏崩溃记录时，首页显示橙色「上传崩溃记录」。
查看上传说明后，需再次确认才会发送；不会在后台自动上报。普通退出、缺数据和
导入失败不会生成崩溃报告。参见[崩溃记录与回执](ERROR_RECOVERY.md)。

「导入游戏数据」扫描 SD 根目录、`switch`、`switch/pal4-vulkan`
及 `switch/pal4-test/PAL4` 的直接子文件，选择 `.pal4data` 后
可用 X 选择是否导入存档；已有存档不覆盖。「设置」可在原画质与关闭阴影的
性能优先之间切换，保存在 `sdmc:/switch/pal4-vulkan/launcher-settings.txt`；
更多游戏设置仍在游戏内。带私有开发参数的测试启动保留原直入行为。
「导入存档」可从相同目录选择独立的 `.pal4save`，不要求已安装游戏数据。
默认跳过已有槽位；X 勾选「覆盖已有存档（会备份）」后，还需在确认页按 A
才会覆盖，原存档及预览备份到
`sdmc:/switch/pal4-vulkan/save/.openpal4-save-backups/` 下的独立目录。
导入进度显示期间可按 B 取消，结束后显示导入和保留的槽位数量。
2026-12-17 在原 HOME 图标下验收 0.1.2：两个 NRO 均从 SD 读回校验；
中文菜单首帧日志及用户点按「设置」「返回」通过，进入 VK 后控制端报告
`role=pal4, ready=true`，用户确认游戏内触屏和手柄均正常。尚未逐项真机验收
所有玩法、实际导入或在线升级。

Windows VK 和 Switch VK 共用标题页、RmlUI 菜单和语义手柄导航。
标题接入影片、制作名单、介绍、问答和设置。Switch 显示输出由系统管理，
设置页仍可应用音频和游戏选项。图片画廊接入了共享代码，原 Inject
手柄映射没有标题的 Shift 动作，Switch 手柄上还缺图片入口。
游戏内 L/R 切换可用的主分页，ZL/ZR 切换支持的子分页，A 确认，B 返回。
系统背景使用与 PC VK 相同的 BJ 场景。共用接口见
[Vulkan 跨平台边界](../../../docs/runtime/UI_ARCHITECTURE.md#vulkan-播放器的跨平台边界)。

Vulkan 入口复用 `sdmc:/switch/pal4-test/PAL4/gamedata` 与对应 UI 资源，
独立使用 `sdmc:/switch/pal4-vulkan` 保存配置、存档和日志；着色器由
`romfs:/shaders` 提供。网络可用时复用开发控制端口 36780：只有主菜单
或读档后的场景首帧实际呈现后才报告 ready。`RETURN_TO_LAUNCHER` 在主循环边界请求
正常资源退役后返回 HOME 入口。启动器显示期间不启动游戏的调试监听线程。
更新任务在交接前取消并等待退出，防止 NRO 卸载后仍有线程执行。
网络不可用时仍可离线启动；启动异常写入
`logs/startup-error.log`，普通运行记录为 `logs/runtime.log`。

使用 devkitPro Switch 工具链配置本目录（正式入口仅构建 Vulkan），提供
`NVK_ARCHIVE`、`VULKAN_HEADERS` 和主机端 `glslangValidator`，构建
`pal4_switch_vulkan_nro`。将输出的 `vulkan/pal4_vulkan.nro` 安装到
`sdmc:/switch/pal4-vulkan/pal4_vulkan.nro`。同一构建产生的 `vulkan/pal4_dev_launcher.nro`
用于迁移旧 HOME 入口。单独使用旧版 [P4Dev 开发工具](../../../tools/switch_dev_launcher/README.md)
时，其 Play 附带的 `--pal4-dev-build` 仅标记构建，不再跳过菜单；
带有明确读档等参数的测试仍直入游戏。入口和点击回归可在宿主机运行
`c++ -std=c++20 -I. -Igame launcher/ports/switch/tests/launcher_input_tests.cpp -o /tmp/launcher-input && /tmp/launcher-input`
（在仓库根目录执行，另覆盖待上传记录及失败重试，不连接服务器）。

### 复制本机游戏资源

Switch VK 可以从 `gamedata/PALSound.cpk` 读取音效和对白。准备 SD 卡时，先在
电脑上将原版 `gamedata/PALSound` 打成一个未压缩的 CPK，避免经 FTP 或 DBI MTP
逐个传送 WAV 和 MP3。命令中的路径指向本机游戏数据、CPK 工具和一个尚不存在的输出文件。

```powershell
python tools/portable/package_sound.py --cpk-tool 'D:/tools/pal4_cpk_tool.exe' --source-dir 'D:/PAL4/gamedata/PALSound' --output-cpk 'D:/staging/PALSound.cpk'
```

- FTP 用 `deploy-data-ftp.py --sound-archive <staging/PALSound.cpk>`，并提供原有
  `--source`、`--host`、`--user` 和 `--record-root`。归档参与逐文件 SHA-256
  读回校验。密码继续从环境变量 `PAL4_SWITCH_FTP_PASSWORD` 读取。
- DBI MTP 用 `deploy-all-data-mtp.ps1 -GameData <gamedata> -SoundArchive <staging/PALSound.cpk>`。
  校验所有传送文件的大小，并读回声音归档核对 SHA-256。
- 用读卡器时，把该归档放到 SD 卡 `switch/pal4-test/PAL4/gamedata/PALSound.cpk`，
  复制其余原版游戏数据时可跳过 `PALSound/`。保留 SD 上已有的松散音频及存档。

两个部署脚本也会自动采用源 `gamedata` 根目录已有的 `PALSound.cpk`。
源没有归档时仍可复制松散音频，也可显式用 `--loose-sound` 或 `-LooseSound`
部署给旧版播放器。有归档时脚本跳过松散音频目录，不会清理设备上已有文件。

Switch Vulkan 试玩默认关闭需要离屏渲染和读回的原版角色投影阴影。
用 `--original-shadows` 可恢复该路径作对照。原版场景光照贴图独立加载。

实体 A 确认、B 返回。读档页用上下选择存档、左右翻页，确认框内左右选择
确定或取消。播放影片时可用 A 或 X 跳过。场景剧情中按住 X 以十倍速推进动作和
普通对白，松开恢复正常速度。教程及剧情选项需要手动确认。场景可操作时 `+` 打开系统菜单，
B 按层返回，L 开关小地图。支持蓄力跳的场景可按住并松开 A，复用原版跳跃
控制。Switch Vulkan 默认启用 `PAL4_MODERN_GAMEPAD`，采用相机相对左摇杆
移动和具有死区的右摇杆视角控制。Switch UI 使用暂存缓冲上传纹理，
覆盖原版对白头像的非二次幂尺寸。写入 `pal4.set` 时先备份旧设置再安装
新文件，避免 libnx 对重命名覆盖的限制。

触摸上方「问题反馈」，或同时按下 − 和 +，即可截取当前游戏画面。反馈页用方向键
选择字段；选中截图后按 A 进入标记模式，方向键移动、A 放置、B 退出标记。
昵称和评论通过 Switch 的系统键盘输入。提交内容与统计方式见
[游戏内问题反馈](../android/README.md#游戏内问题反馈)。

主菜单的三维场景与原版相机方向一致，石阶从画面左侧通向莲台。战斗切回
主画布时立即同步目标尺寸。伤害数字使用当前相机投影和实际视口坐标，玩家与
怪物行动图标跟随原版行动条所在布局。怪物信息面板默认隐藏，战斗教程确认后
关闭 Rml 文档。战斗选中角色或敌人时显示与安卓 VK 相同的目标标记。武器按角色槽位
选择旋转，并随当前手部动画更新。Windows 和 Switch Vulkan 共用原版 D3D9 半像素
采样校正，避免滤波把战斗投影推离脚底。

2026-11-27 真机上已验证完整游戏主菜单，以及测试槽 90 冷读进入
`Q01/Q01` 石溪沉洞门口、恢复角色控制、远程返回 Dev Launcher。
Switch 由 Vulkan 独占 VI 呈现，SDL 仅初始化事件和控制器。主帧绘制到离屏
颜色图像后再复制给 VI。UI 与场景资源路径识别 libnx 设备前缀。
当前工具链的 SDL2 与 libmpv 静态库仍带有 EGL 符号，播放器的构建入口没有独立的 GL3 或 GLES 目标。
主场景按视锥裁剪地形 BSP 分区，以及树木、岩石和房屋等环境模型。
玩家、NPC、敌人及其他动态模型按提交时的实际姿态裁剪。与视锥相交的模型
继续提交，场景事件、碰撞和动画仍按原逻辑更新。天空与独立渲染目标沿用各自的
绘制规则。Q01 洞口同机位真机样本中，环境层测试了 3746 个静态 Atomic，
剔除 3670 个，环境层由约 31 ms 降到约 4.6 ms。
Switch 呈现默认和主线程更新重叠，`PAL4_SWITCH_ASYNC_PRESENT=0` 可用于同步对照。
2026-11-27 的同档 1280×720 真机稳定样本为 24.3–24.4 FPS。
快速调试使用独立 Debug 构建目录、`-g -O0` 和 `--parallel 8`。用于试玩和帧率
验收的 NRO 使用 Release 构建目录和 `-g -O2 -DNDEBUG`。性能采样应记录实际构建类型、
NRO SHA-256 和分辨率。测试槽 90 可记录 BSP、环境层、Vulkan 提交和显示耗时，
以及绘制数和视锥裁剪数。

2026-12-01 的 Vulkan Debug NRO 使用 `-g -O0` 构建，启用现代手柄。
已通过 FTP 安装到 `/switch/pal4-vulkan/pal4_vulkan.nro`，完整读回
SHA-256 为 `b2ad207f06726d657ece31ad1c0a63fc16d54c05eb237dc1a690867d0d9a71fd`。
旧 NRO 保留带时间戳的备份。设备上的原版资源、UI 文件和存档未被替换。

旧 GL3/GLES 构建、试玩和验收记录见 [Switch 历史记录](../../../docs/history/switch/SWITCH_GL3_GLES_HISTORY.md)。
