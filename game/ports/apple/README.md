# Apple 启动器

macOS 和 iOS 共用启动器和存档导入逻辑。游戏内悬浮菜单在 macOS 上使用 RmlUi，在 iOS 上使用 UIKit 实现安卓版的布局和触控方式。版本和构建号在 [version.cmake](version.cmake) 中统一维护，当前对应上游标签 `android-v0.1.27-c28`。双击 Mac 应用或打开 iOS 应用进入启动器。Mac 命令行传入测试参数时跳过启动器。

| 入口 | 操作 |
| --- | --- |
| 启动游戏 | 检查资源和高清界面后进入游戏。已有资源不重复解包。 |
| 检查更新 | 查询与当前平台、架构匹配的 Apple 发布包。 |
| 设置 | 可设置帧率、帧率曲线、移动端 UI 优化、陀螺仪切换战斗目标和调试功能。场景抗锯齿可选关闭、2×、4×，不支持时由 Vulkan 降级。点「确定」保存。 |
| 导入游戏数据 | 选择含高清界面的 `.pal4data`。默认跳过存档，勾选同时导入时会跳过已有槽位。通过访达传入的资源包也需在启动器中手动选择。 |
| 单独导入存档 | 选择 `.pal4save`。默认跳过已有存档，勾选覆盖后会先将同编号存档和配图备份至 `save/.openpal4-save-backups/`。 |

启动器支持手柄方向键、左摇杆和 A/B。文件选择器使用系统控件。应用异常结束后，下一次启动尝试将上次运行的日志尾部和场景状态保存到应用数据目录下的 `reports/last-interruption.json`。有报告时显示「导出崩溃报告」。系统回收后台进程或强制关闭也可能留下记录。这是本机诊断信息，未连接安卓专用崩溃接口，也不包含系统崩溃堆栈。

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

拖动箭头可调整位置，点击展开或收起。也可点击面板首行的「收起」，无需拖动箭头。自动剧情推进和自动 10 倍速分别记住选择，同时开启才会自动快进。长按 10× 可手动快进。影片播放期间显示长按跳过。返回主界面需确认，未保存的进度会丢失。

面板和启动器共用帧率、帧率曲线开关。每 500 毫秒按实际呈现帧计数采样，保留最近 60 次。启用调试后，进入游戏可给全队精、气、神各加 100，加钱 1000，锁血 100，禁止怪物主动追击或开启一击毙命。后三个开关仅本次运行有效，数值增益会随存档保存。

「问题反馈」会截取游戏画面，允许标记、撤销、填写说明。只有主动点提交才会将截图、标记、场景、昵称、评论和本机生成的匿名测试编号发送到项目共用的 [反馈接口](../../../tools/portable/game_feedback_receiver/README.md)。不会附带存档、日志或 Apple 账号信息。

## 发布更新

本地新构建和 `dev` 自动构建默认关闭在线更新。启动器不会自动联网检查，手动检查时会提示尚未配置。
发布时在 CMake 配置阶段传入 `-DPAL4_APPLE_UPDATE_REPO=owner/repo`，或手动运行 Apple builds 时填写 `update_repo`。
如果复用已配置的构建目录，传入空值 `-DPAL4_APPLE_UPDATE_REPO=` 可关闭更新。

配置后启动器自动或手动读取 `https://gitee.com/owner/repo/raw/<分支>/latest.json`。
iOS、Apple Silicon 和 Intel 分别检查自己的渠道。所有构建仍会在 Actions 中生成并验证清单。

| 构建目标 | 清单分支 | Release 标签示例 | 同一轮构建的附件 |
| --- | --- | --- | --- |
| iOS arm64 | `ios-update` | `ios-v0.1.27-c28` | `OpenPAL4-0.1.27-28-iOS-arm64-unsigned.ipa` |
| macOS Apple Silicon | `macos-arm64-update` | `macos-arm64-v0.1.27-c28` | `OpenPAL4-macOS-AppleSilicon.zip` |
| macOS Intel | `macos-x86_64-update` | `macos-x86_64-v0.1.27-c28` | `OpenPAL4-macOS-Intel.zip` |

### 构建和发布步骤

1. 更新 [version.cmake](version.cmake) 中的版本及构建号。与 [Android 发布流程](../android/GITEE_RELEASE_UPDATES.md) 一样，仅当 `versionCode` 高于已安装的 `CFBundleVersion` 时提示更新。每个渠道的构建号必须递增。
2. [Apple builds](../../../.github/workflows/apple.yml) 从成品内的 Info.plist 读取版本，计算成品大小和 SHA-256。清单字段与安卓一致，包括 `tag`、`versionCode`、`versionName`、`portVersion`、`releaseNotes`、`file`、`size`、`sha256`。手动运行可填写 `release_notes`，留空时使用安装提示。更新说明限 1200 个 UTF-16 代码单元，整份 UTF-8 清单限 4096 字节。
3. 在构建时指定的 Gitee 仓库创建清单 `tag` 对应的 Release，上传同一轮构建的原始 IPA 或 ZIP，保持 `file` 中的文件名。用匿名下载核对大小和 SHA-256 后，再把 Actions 中的 `<分支>-latest.json` 改名为 `latest.json` 放入对应分支根目录。Actions 只生成产物，不写入 Gitee。
4. 用已配置相同仓库的旧版本检查、下载和验证。仅允许同仓库 Release 及其 Gitee 附件和 CDN 跳转，包最大 512 MiB。iOS 通过分享菜单取出 IPA 后自行签名安装，Mac 在访达中定位 ZIP 后手动解压替换应用。旧版仍检查原来的 GitHub 源，需要手动安装一次带 Gitee 支持的版本。

本地打包后也可运行下列命令，脚本在安装包旁创建对应的 `<分支>/latest.json`，可通过环境变量 `RELEASE_NOTES` 指定更新说明。

```sh
python3 game/ports/apple/make_update.py ios output/ios/OpenPAL4-0.1.27-28-iOS-arm64-unsigned.ipa
python3 game/ports/apple/make_update.py macos-arm64 output/macos/OpenPAL4-macOS-AppleSilicon.zip
python3 game/ports/apple/make_update.py macos-x86_64 output/macos/OpenPAL4-macOS-Intel.zip
```
