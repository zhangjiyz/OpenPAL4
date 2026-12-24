# Apple 启动器

macOS 和 iOS 使用[统一启动器](../../../launcher/README.md)和存档导入逻辑，原生实现位于 [launcher/ports/apple](../../../launcher/ports/apple/)。启动器使用统一首页、主题与关于页；可在 Auto、浅色、深色之间切换。游戏内悬浮菜单在 macOS 上使用 RmlUi，在 iOS 上使用 UIKit 实现触控。双击 Mac 应用或打开 iOS 应用进入启动器。Mac 命令行传入测试参数时跳过启动器。

右上角分两行显示当前端版本（含构建号）和[核心版本](../../../launcher/versions/core.txt)。两端初值均为 `0.1.27`、构建号 `28`，之后各自发布，不读取 Android 版本或构建号。

| 端 | 端版本（CFBundleShortVersionString） | 构建号（CFBundleVersion） |
| --- | --- | --- |
| iOS | [ios.txt](../../../launcher/versions/ios.txt) | [ios-code.txt](../../../launcher/versions/ios-code.txt) |
| macOS（两架构共享） | [macos.txt](../../../launcher/versions/macos.txt) | [macos-code.txt](../../../launcher/versions/macos-code.txt) |

每个文件是一行 UTF-8 文本。端版本和核心版本均为三段数字，构建号是 1 至 2100000000 的整数。[构建配置](version.cmake)会跟踪当前端和核心的版本文件，修改后复用构建目录也会重新配置。

| 入口 | 操作 |
| --- | --- |
| 启动游戏 | 检查资源和高清界面后进入游戏。已有资源不重复解包。 |
| 检查更新 | 查询与当前平台、架构匹配的 Apple 发布包。 |
| 设置 | 可设置帧率、帧率曲线、移动端 UI 优化、陀螺仪切换战斗目标和调试功能。场景抗锯齿可选关闭、2×、4×，不支持时由 Vulkan 降级。点「确定」保存。 |
| 导入游戏数据 | 选择含高清界面的 `.pal4data`。默认跳过存档，勾选同时导入时会跳过已有槽位。通过访达传入的资源包也需在启动器中手动选择。 |
| 单独导入存档 | 选择 `.pal4save`。默认跳过已有存档，勾选覆盖后会先将同编号存档和配图备份至 `save/.openpal4-save-backups/`。 |

启动器支持手柄方向键、左摇杆和 A/B。文件选择器使用系统控件。应用异常结束后，下一次启动尝试将上次运行的日志尾部和场景状态保存到应用数据目录下的 `reports/last-interruption.json`。有待处理的报告时，首页高亮提示。点开后可导出原件或确认上传设备、内存、加载状态及日志摘要。系统回收后台进程或强制关闭也可能留下记录，不含系统崩溃堆栈。不自动上传，收到匹配回执才标记成功，本地原件保留。服务端须部署支持 ios 和 macos 的[共享接收器](../../../tools/portable/android_crash_receiver.md)，与安卓旧接口分开。

### 中断报告

游戏启动时写入第一份快照，之后约每 2 秒更新。切换场景时，每次进入新阶段立即更新，加载期间另有独立计时器约每 250 毫秒采样一次。正常退出会清理临时快照。强制结束后导出的数据来自最后一次写入成功的快照，可能早于实际退出时间。

| 报告字段 | 含义 |
| --- | --- |
| `device` | 硬件型号标识、是否为模拟器、物理内存字节数。模拟器的物理内存可能来自宿主机。 |
| `memory` | 采样时间（Unix 毫秒）、进程实际内存占用 `footprint_bytes` 和系统可提供的进程峰值 `peak_footprint_bytes`。iOS 的 `app_available_bytes` 表示当时应用距离系统内存上限的余量。macOS 另记系统空闲页字节数 `system_free_bytes`。 |
| `loading` | 最近一次加载的目标世界和场景、加载序号、状态、当前阶段、已完成阶段及耗时、失败信息。首次加载前没有此字段。 |
| `phase_memory` | 最近一次加载各阶段开始及结束或失败时的内存快照，最多 32 条。 |

例如 `loading.world=M01`、`loading.scene=1`、`loading.state=loading`、`loading.phase=resource-read` 表示正在读取石沉溪洞第一层资源。此时 `status.json` 仍可能显示青鸾峰。iOS 和 macOS 的 `runtime.log` 还会记录最近的修改器操作（`party debug`）。单凭快照无法确认系统终止原因。

## 游戏内

悬浮菜单的「返回主界面」回到游戏标题页。在标题页选择「退出游戏」会结束本次运行并回到启动器，可重新调整设置或再次启动。macOS 关闭窗口仍会退出应用。通过命令行跳过启动器的测试运行结束后直接返回。

「移动端 UI 优化」在 iOS 默认开启，在 Mac 默认关闭。点「确定」后下次进入游戏生效。开启后文字笔画更清晰，滑条和滚动条更容易操作。iOS 还会放大虚拟按键，轻点小按钮附近时辅助选取。鼠标点击保持原来的命中规则。

「陀螺仪切换战斗目标」默认开启。iOS 使用设备传感器，Mac 使用 SDL 识别到的带陀螺仪的游戏手柄。只有在前台手动选择多个可切换目标时才会读取传感器。以开始选目标时的姿势为准，向左或向右倾斜约 12° 切换一次，回到 5° 以内后可以再次切换。仍需手动确认。没有可用传感器时沿用原有操作。选择怪物时显示游戏数据中的属性说明，切换到队友或退出选择后隐藏。关闭陀螺仪不影响提示。

拖动箭头可调整位置，点击展开或收起。也可点击面板首行的「收起」，无需拖动箭头。自动剧情推进和自动 10 倍速分别记住选择，同时开启才会自动快进。右上角 10× 图标缩至一半，首次显示 1 秒后用 0.6 秒淡出。轻点原区域唤回，直接长按仍可手动快进。影片播放期间显示长按跳过。返回主界面需确认，未保存的进度会丢失。

面板和启动器共用帧率、帧率曲线开关。每 500 毫秒按实际呈现帧计数采样，保留最近 60 次。启用调试后，进入游戏可给全队精、气、神各加 100，加钱 1000，锁血 100，禁止怪物主动追击或开启一击毙命。后三个开关仅本次运行有效，数值增益会随存档保存。

「问题反馈」会截取游戏画面，允许标记、撤销、填写说明。只有主动点提交才会将截图、标记、场景、昵称、评论和本机生成的匿名测试编号发送到项目共用的 [反馈接口](../../../tools/portable/game_feedback_receiver/README.md)。不会附带存档、日志或 Apple 账号信息。

## 发布更新

推送到 `main` 时，[iOS VK](../../../.github/workflows/vk-ios.yml) 自动构建设备 IPA，[macOS VK](../../../.github/workflows/vk-macos.yml) 自动构建 Apple Silicon 和 Intel 两份 ZIP。单端改动只构建对应端，共享运行时或 Apple 公共代码改动构建两端。各端可单独重跑，也可以手动运行 Apple builds 一次构建三个目标。产物和各自的更新清单保留 7 天，不会自动发布或修改 `updates`。

主仓 iOS VK / macOS VK 自动接入 betesla/OpenPAL4 更新渠道。源码本地构建、其他仓库及手动 Apple builds 默认关闭，手动检查时会提示尚未配置。
发布时在 CMake 配置阶段传入 `-DPAL4_APPLE_UPDATE_REPO=owner/repo`，或手动运行 Apple builds 时填写 `update_repo`。
如果复用已配置的构建目录，传入空值 `-DPAL4_APPLE_UPDATE_REPO=` 可关闭更新。

配置后启动器自动或手动读取 `https://gitee.com/owner/repo/raw/updates/<channel>.json`。
所有渠道共用一个 `updates` 分支，iOS、Apple Silicon 和 Intel 各读分支根目录下的一个文件。
未发布的渠道不放占位清单；HTTP 404 表示该渠道暂无更新。表中的版本、构建号和文件名仅作示例。

| 构建目标 | 清单文件 | Release 标签示例 | 同一轮构建的附件 |
| --- | --- | --- | --- |
| iOS arm64 | `ios.json` | `ios-v0.1.27-c28` | `OpenPAL4-0.1.27-28-iOS-arm64-unsigned.ipa` |
| macOS Apple Silicon | `macos-arm64.json` | `macos-arm64-v0.1.27-c28` | `OpenPAL4-macOS-AppleSilicon.zip` |
| macOS Intel | `macos-x86_64.json` | `macos-x86_64-v0.1.27-c28` | `OpenPAL4-macOS-Intel.zip` |

### 构建和发布步骤

1. 修改表中对应端的版本并递增构建号。macOS 的两份清单共用同一组版本和构建号，但标签及安装包按架构区分。仅当本渠道的 `versionCode` 高于已安装的 `CFBundleVersion` 时才提示更新；核心版本变更不会单独触发升级。
2. [Apple builds](../../../.github/workflows/apple.yml) 将成品 Info.plist 与本次构建的版本文件核对，计算成品大小和 SHA-256。清单包含 `tag`、`versionCode`、`versionName`、`portVersion`、`coreVersion`、`releaseNotes`、`file`、`size`、`sha256`。其中 `versionName` 始终等于 `portVersion`。旧清单可省略 `coreVersion` 和 `portVersion`，此时使用 `versionName` 显示端版本，不猜测核心版本。手动运行可填写 `release_notes`，留空时使用安装提示。更新说明限 1200 个 UTF-16 代码单元，整份 UTF-8 清单限 4096 字节。
3. 打包脚本在安装包旁生成 `updates/<channel>.json`。Actions 按原文件名上传安装包和 `<channel>.json`，主仓 iOS 额外生成 altstore.json 供正式发布后订阅；构建本身不写入更新分支。项目正式发布时在 GitHub 和 Gitee 创建清单 `tag` 对应的 Release，上传同一轮构建的原始 IPA 或 ZIP，保持 `file` 中的文件名。
4. 用匿名下载核对附件大小和 SHA-256 后，再用 `python3 tools/ci/promote_update.py CHANNEL JSON_PATH` 发布真实清单。例如：`python3 tools/ci/promote_update.py ios output/ios/updates/ios.json`。不要为端或架构另建分支。
5. 用已配置相同仓库且支持统一清单路径的旧构建检查、下载和验证。仅允许同仓库 Release 及其 Gitee 附件和 CDN 跳转，包最大 512 MiB。iOS 下载并校验后可选择已配置的 SideStore 或 AltStore Classic，交接时工具将自行从同一发布链接下载并重签。没有工具或打开失败时分享 IPA 自行签名，不能静默替换自身。保持原签名团队及 Bundle ID，更新前备份存档。Mac 在访达中定位 ZIP 后手动解压替换应用。仍使用旧路径的客户端需要先手动安装支持新路径的版本。

本地调用 `game/ports/ios/package.sh` 或 `game/ports/macos/package.sh` 时，可通过环境变量 `RELEASE_NOTES` 指定更新说明。若需在发布前根据现有成品重新生成清单，运行：

```sh
python3 launcher/ports/apple/make_update.py ios output/ios/OpenPAL4-0.1.27-28-iOS-arm64-unsigned.ipa --alt-source output/ios/altstore.json --gitee-repo betesla/OpenPAL4
python3 launcher/ports/apple/make_update.py macos-arm64 output/macos/OpenPAL4-macOS-AppleSilicon.zip
python3 launcher/ports/apple/make_update.py macos-x86_64 output/macos/OpenPAL4-macOS-Intel.zip
```

离线校验：在仓库根目录运行 `python3 -B -m unittest discover -s launcher/ports/apple/tests -p 'test_*.py'`。
测试仅使用 Python 标准库、临时模拟包和 CMake 3.26+ 脚本，不需要 Xcode。Apple 构建工作流另用实际产物运行
[`update_tests.mm`](../../../launcher/ports/apple/tests/update_tests.mm)，核对新旧清单、架构、更新判断和下载校验。
