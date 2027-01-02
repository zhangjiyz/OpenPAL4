# 安卓更新：CNB 优先，GitHub 备用

正式签名包构建时设置 `-Ppal4OnlineUpdates=true`，或设环境变量
`ORG_GRADLE_PROJECT_pal4OnlineUpdates=true`。默认关闭，开发包仍可离线使用。
开关不接受仓库地址，APK 不含令牌。两个公开源固定为 CNB 的 `OpenPAL4/OpenPAL4`
和 GitHub 的 `betesla/OpenPAL4`，地址由公共更新策略生成。

「关于」分别显示 Android 移植版本、核心版本、UTC 构建日期与 Git 短提交号。
Android 移植版本和版本码默认来自 `launcher/versions/android.txt` 与 `android-code.txt`，
核心版本来自 `launcher/versions/core.txt`。CI 仍可传入 `-Ppal4VersionName`、`-Ppal4VersionCode`
覆盖移植版本与版本码，不改变核心版本。用不包含 `.git` 的源码包构建时，
发布者可传入 `-Ppal4GitCommit=<commit>`；未提供时显示「Git 提交未知」。

源码在 `main`，各端更新清单共用 `updates` 分支。先请求 CNB 的 `android.json`，
请求、解码或清单校验失败才尝试 GitHub；有效清单没有更新时直接结束，不查询 Release API。
下载独立从 CNB 开始；失败、大小或 SHA-256 不符时先放弃安装会话，再创建新会话从 GitHub
获取同一标签、同一文件并按已选清单校验。取消不切换源。隐藏下载弹窗不等于取消。

1. 在 CNB 和 GitHub 发布标签为 `android-v<portVersion>-c<versionCode>` 的正式 Release，上传 APK 和
   `latest.json`（UTF-8，最多 4096 字节）。Release 中的清单附件仍用这个文件名。
   APK 命名为 `OpenPAL4-Android-<版本>-arm64-update.apk`；不附带原版资源、存档或签名私钥。
2. 匿名下载 APK 和清单，核对大小、SHA-256 与版本。确认后从仓库根目录运行
   `python tools/ci/promote_update.py android PATH_TO_LATEST_JSON`，将同一份清单晋级到
   `updates` 分支的 `android.json`。不要提前切换清单或重用已发布的版本码。
3. 匿名读回新版固定地址和旧端兼容地址，确认清单和 APK 对应，再走一遍检查、下载和覆盖安装。

标签用途分开，例如核心 `core-v0.2.0`、安卓 `android-v0.1.5-c6`、Switch
`switch-v0.1.2`、PC `windows-v0.4.0`。各移植平台版本独立，不要求数值一致。
新清单显式写 `platform: "android"`、`portVersion` 和 `coreVersion`，并为旧客户端保留
`versionName`（与 `portVersion` 相同）。Android 标签中的移植版本必须等于这两个字段，
标签 c 后整数等于 APK 的 `versionCode`，不得重用。Android 仅比较本端 `versionCode`；
核心版本只作展示，不影响是否推送更新。旧清单可以没有 `platform`、`portVersion` 或
`coreVersion`，但仍必须指向安卓标签和 APK。PC/Switch/核心发行版不能产生 Android 更新提示。

### 生成正式包的更新清单

发版时在 `launcher/versions/android-notes.txt` 顶部增加一节，首行为
`【0.1.32 · 34】`（移植版本和构建号），次行起为本版说明。只记录正式版，构建号严格递减，
保留旧节。生成器默认读取此文件；可选 `--notes` 用于核对最新一节正文。
兼容清单按从新到旧的顺序放入完整段落，最多 1200 个 UTF-16 单元、整份 JSON 最多 4096 字节。
0.1.31 及更早客户端只会显示同一份清单，可能包含已经安装的版本。
从 0.1.32 起仅显示已装构建号之后至目标版本（含）的各版说明；清单不够时，依次从 CNB、GitHub 的
`main` 的上述文件补齐。历史文件只作展示，离线或内容不符时仍可按清单直接更新。

从构建该 APK 的同一源码快照根目录运行（尤其不要把仅有核心版本更新的新源码用于旧 APK）。
调用 Android SDK Build Tools 的 `aapt`，传入已签名验签的正式 ARM64 APK 和 UTF-8 更新说明
（路径为示例）：

```powershell
python launcher/ports/android/write_update_manifest.py --apk out/OpenPAL4-Android-0.1.32-arm64-update.apk --aapt "H:/PAL4/Tools/android/sdk/build-tools/35.0.0/aapt.exe" --output out/latest.json
```

生成器从上述三份版本文件取值，核对 APK 的包名、移植版本、版本码与 ABI，并计算实际
体积和 SHA-256。它只写本地清单，不签名、不上传、不推进 OTA。打包签名与验签后，仍需按上面的
步骤发布并匿名下载校验。离线资源包和 CI APK 不是正式 OTA 包。可运行
`python -m unittest discover -s launcher/ports/android/tests -p test_update_manifest.py` 验证清单生成器。

```json
{"platform":"android","tag":"android-v0.1.10-c11","versionCode":11,"versionName":"0.1.10","portVersion":"0.1.10","coreVersion":"0.1.9","releaseNotes":"修复部分战斗音乐缺失。\n修复切换领队后模型不同步。","file":"OpenPAL4-Android-0.1.10-arm64-update.apk","size":34154374,"sha256":"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"}
```

以上清单仅为格式示例。用 SDK 的 `aapt dump badging <apk>` 获取
实际版本，用 `apksigner verify --print-certs <apk>` 核对上一版本的签名证书；
清单用实际文件大小和 SHA-256。保持相同 applicationId、签名证书和递增的
versionCode。启动器保留下载大小和 SHA-256 校验，Android 系统安装器会校验
包名与签名。仅允许一次 HTTPS 跳转：`cnb.cool` 到 `asset.cnb.cool`，
`github.com` 到 `release-assets.githubusercontent.com`。GitHub 原始文件直连，
不接受重定向。拒绝 URL 用户信息、非 443 端口和锚点。

### 安装授权和失败恢复

- 主动点「更新」才检查本应用的「安装未知应用」权限。未授权时，先打开「开源仙剑4」的系统授权页；不支持直达时尝试打开来源列表。两者都打不开则提示手动路径。用户自行开启后返回，按实际权限继续，不依赖设置页的返回码，也不替用户确认安装。
- 回归：未授权返回时不下载、不循环跳设置，可点「去设置」重试。授权后即使同时收到活动结果和恢复回调也只下载一次。若下载后权限被撤销，重新授权返回后应提交已校验的会话，不能重复下载。若授权期间进程被回收且没有已下载会话，则重新检查更新，由用户再次选择版本。
- 已有权限但系统安装确认被取消（包括 `INSTALL_FAILED_ABORTED: User rejected permissions`）时，中文弹窗提示在系统窗口点「安装」或「更新」，不再要求开权限。已结束的会话不能复用；仍有版本信息时可点「重新下载并安装」。失败提示可滚动，手动更新应覆盖安装，不要卸载旧版。
- 用 `tests/test-android-update-source.ps1` 验证安装结果中文映射与未知错误兜底；授权界面、回调顺序和系统确认须另做设备回归。

### 0.1.16 起的启动器行为与验收

- 可选字段 `releaseNotes` 是纯文本，最多 1200 个 UTF-16 代码单元，允许换行及制表符，不使用 HTML。整份 UTF-8 清单仍须 ≤4096 字节。旧清单无此字段时显示「暂无更新说明」；旧客户端会忽略新字段。
- 启动时只异步检查清单，不占用游戏数据检查队列。主界面不提供手动检查按钮。同版本、低版本和离线时不弹窗，不显示下载进度。更高的 `versionCode` 才显示图标；点图标、滚动、返回或点「稍后」均不得创建安装会话，只有「更新」发起下载。
- 点「更新」后保留详情弹窗，长说明单独滚动。百分比和唯一的更新进度条固定在说明下方；主页进度条仅在导入时显示。「隐藏」或返回后可再点图标查看同一下载，不得重复下载。下载失败时在弹窗内提示并允许重试；校验完成后关闭弹窗再交给系统安装。
- 保留系统授权和安装确认。只有校验通过且即将提交的会话才保存目标版本、会话号、随机回调标识和时间。系统回调及 `MY_PACKAGE_REPLACED` 复用启动器；后者只在 30 分钟内且版本匹配时尝试打开。安装失败清除记录；普通覆盖安装不主动打开，不请求额外后台启动权限。不能将系统返回安装成功等同于启动器已重新显示。
- 0.1.17 起，替换广播尝试重开后等待 1.5 秒，新启动器未消费该版本回执时才发「更新完成，点击打开」。通知直达启动器，打开即清除；不申请悬浮窗权限。Android 13+ 未授权时仅在用户第一次点「更新」后请求通知权限，拒绝不影响安装；无权限、通知渠道被禁用或旧版尚不支持申请时，提示从桌面打开。
- 回归时用同签名低版本测试包，依次验证无更新、出现图标、稍后、重新查看、下载、确认安装、自动返回或点通知回到新版启动器且不再提示。核对通知在已打开时不重复投递；禁用通知后也能完成安装。用 `tests/test-android-update-source.ps1 -AndroidJar <android.jar>` 检查清单字段、允许地址与重开窗口边界。真机核验包含实际 JSON 解析和系统安装，不能用宿主测试代替。

### 兼容旧客户端

已发布的旧客户端仍从原 Gitee 仓库读取 `updates/android.json` 或
`android-update` 标签下的 `latest.json`。这两个入口保留最后的迁移版本，
不随日常发布更新，不删除其引用的安装包。新版只访问 CNB 和 GitHub。

如果 0.1.9 或更早的客户端显示 HTTP 403，直接下载当前正式 APK 覆盖安装
（同 applicationId、同签名，**不要先卸载**）。旧包的更新请求地址不能由服务器侧修改。
