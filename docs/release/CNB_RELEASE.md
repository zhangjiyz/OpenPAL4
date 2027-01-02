# OpenPAL4 主仓库与更新发布

源码主仓库：[CNB OpenPAL4/OpenPAL4](https://cnb.cool/OpenPAL4/OpenPAL4)。[GitHub](https://github.com/betesla/OpenPAL4) 是构建与下载回退仓库。发布脚本只接受这两个目标。Gitee 仅保留旧客户端使用的历史附件、清单和兼容标签，Switch 停在 0.1.10，不再上传、同步或回读。只从公开仓库工作，不从内部工作区推送。

## 日常发布：一张全平台下载表

- R 是整期编号（launcher/versions/release.txt），与 Core（core.txt）和各系统的 Port（系统名.txt）分别递增。
  Android、iOS、macOS、HarmonyOS 另有平台包递增号（-code.txt）。同一系统的两个 CPU 架构使用相同 Port。
- Core 变化时七个系统全部重编；只有 Port 变化时只重编对应系统；只发新 R 时不重编游戏。
  其他系统从原始发布标签取回包，核对 SHA-256 和大小，原样放到新页面，表格标出沿用的 R 号。
  不修改旧文件的内置版本，不从历史 Actions 临时包猜测旧版本。普通源码 CI 不等于正式发布。
- 两站标签均为 R数字；包名为 OpenPAL4-系统-架构[-类型]-C内核-P移植.ext，x64 表示 x86_64，arm64 表示 AArch64。
  Windows/Linux/macOS 各两种架构，Android 正式 APK、iOS 自签 IPA、HarmonyOS 自签 HAP、
  Switch HOME NSP 及 hbmenu NRO，共 11 个安装包。另有 SHA256SUMS.txt、release.json、altstore.json 和 Switch 许可 NVK-NOTICE.md。
- R1 是旧协议的最后一跳。原九个 updates/<channel>.json 保留指向 0.2.6 的旧标签和旧包名，
  旧客户端先升级到 R1；新客户端读取 updates/<channel>-release.json。不要删除旧标签、覆盖同名文件、
  把旧清单直接改成 R 标签，或再运行旧单平台发布命令代替整期发布。
- 九个频道为 android、windows、windows-arm64、linux、linux-arm64、switch、ios、macos-arm64、macos-x86_64。
  先 CNB 后 GitHub，核验平台、架构、大小和 SHA-256。桌面 Windows/Linux 与 Switch 在两项均不降级且至少一项升高时更新；
  Android 和 Apple 的安装顺序使用系统包递增号。Switch OTA 只替换 NRO；HarmonyOS 无启动器 OTA。

### 操作顺序

1. 在公开仓库更新 launcher/versions/release-notes.txt，再运行以下命令之一（Python 3.11+）。
   命令同步递增整期编号和需重编的原生包递增号，补 Android 历史；可在同一命令指定多个 --port。
   改动系统特有说明时，同时维护 Switch 和 Apple 构建说明。

~~~text
python -B tools/ci/release_catalog.py --core 0.2.7
python -B tools/ci/release_catalog.py --port windows 0.2.7
python -B tools/ci/release_catalog.py --port linux 0.2.7 --port macos 0.2.7
python -B tools/ci/release_catalog.py
~~~

2. 推送公开 CNB main，在同一干净克隆运行 python -B tools/ci/release_git.py，快进 GitHub。
   两站 main 与发布提交的来源必须可核验。不要从内部工作区镜像。版本文件触发各端 Actions；
   Full platform release 工作流只等待选中端、所需 ARM64 任务和 host 契约，普通手动运行只核验。
3. 生产发布需要具备 GH_TOKEN、CNB_TOKEN 和 gh 的可信发布机。先不加 --publish 预演；
   确认后复用同一工作目录追加 --publish。签名和密钥不写入仓库，也不作为 Actions artifact。
   对于仅复用历史包的系统，无需对应 SDK 或签名机。

~~~text
python -B tools/ci/release_pipeline.py --sha 完整公开提交 --wait --work 仓库外缓存目录 --android-apk 已签名正式APK
~~~

4. Android 更新时使用与上版相同的签名和 org.pal4.port 包名，开启 pal4OnlineUpdates，
   设置 PAL4_ANDROID_CERT_SHA256 并在 PATH 提供 apksigner、aapt。CI 的 org.pal4.port.ci 不能发布。
   可用 PAL4_ANDROID_RELEASE_BUILDER 指定本机正式构建程序，入参依次为提交 SHA 和目标 APK 绝对路径。
   Switch 更新需要可信 Windows/WSL 机器的 [HOME 工具链](../../tools/switch_home/README.md)，用户目录
   .openpal4/switch-release.json 中配置 keys 及可选 cache；保留按 NRO 哈希校验的 NSP 缓存，重试禁止重造随机包。
5. 如要全自动发布，使用只允许受信任 main 的 cnb-production 环境和 CNB_TOKEN Secret，
   配置隔离生产 runner 的仓库变量 PAL4_RELEASE_RUNNER，runner 提供 Git Bash、上述工具、
   PAL4_RELEASE_CACHE 及所需本地签名程序。未配置时仅运行只读验证，生产发布在本机执行。
6. 发布器核对两站源码、旧清单、不可变版本和附件；两站全量回读通过后设为 Latest，
   然后一次提交九个更新清单、总目录和 iOS 订阅信息到 updates，逐站快进并匿名回读。
   中断后在原提交和缓存目录重试。若其他发布已抢先推进则先检查，不强推、不删除旧附件。

~~~text
python -B -m unittest discover -s tools/ci -p "test_*.py"
~~~

## 单站历史导入（不是日常发布入口）

目标固定为 `OpenPAL4/OpenPAL4`。输入是在 GitHub 发布阶段核验过的本地文件和对应源码的完整 40 位小写提交 SHA，不是任意工作目录。脚本不下载 GitHub 资产，不同步源码、不移动标签、不修改旧 Release 描述，也不创建 `updates` 分支。先把源码提交同步到 CNB，并初始化独立的 `updates` 分支。

从仓库根运行，使用 Python 3.9+ 标准库；推进更新还需要支持 `GIT_CONFIG_COUNT` 的 Git。通过 CI 密钥或本机进程环境注入 `CNB_TOKEN`（读取仓库代码、读取和写入 Release；推进需允许写入 `updates`）。不要将令牌、预签名 URL 或完整上传响应写入命令、工件或日志。

### 历史单站发布与复核

以下是 Windows 和 Ubuntu 都可用的单行命令。将 `COMMIT_SHA` 和文件路径替换为实际值。

```text
python -B tools/ci/cnb_release.py --channel switch --index dist/latest.json --commit COMMIT_SHA --asset dist/latest.json --asset dist/SHA256SUMS.txt --asset dist/NVK-NOTICE.md
```

默认仅发布和核验，**不会推进 OTA**。若要推进，重复原命令并加 `--promote`；也可首次就指定。主程序按清单 `file` 在 `--index` 同目录查找，或用 `--asset` 显式指定同名文件。其余附件（包括 Release 上的 `latest.json`）逐一列出，不扫描目录。可加 `--name` 和 UTF-8 `--body-file`。清单复用 `promote_update.py` 的各平台校验，最多 4096 字节，主程序大小和 SHA-256 必须匹配。

没有 OTA 清单的独立 Release 用 `--tag TAG --commit COMMIT_SHA --asset PATH`，不能用 `--promote`。自动化也可在 `tools/ci` 模块搜索路径下调用 `cnb_release.Client(token)`、`publish_release(client, tag, commit, assets)` 或 `publish_channel(client, channel, index, commit, assets, promote=True)`。函数返回 Release 记录，不要整条打印。

### 历史单站一致性和失败恢复

1. 按 [CNB 官方 Swagger](https://api.cnb.cool/swagger.json) 用 Bearer 访问 `api.cnb.cool`。已存在的标签必须指向指定提交。对缺失附件请求永久、禁止覆盖的预签名地址，独立 PUT 后确认。认证请求不跟随重定向，存储 PUT 不发送 Bearer。
2. 通过 `https://cnb.cool/OpenPAL4/OpenPAL4/-/releases/download/<tag>/<file>` 匿名下载每个指定附件，流式复核大小和 SHA-256。已存在的同名永久附件必须完全一致，发现冲突先停止，不删除或替换。发布并非事务，失败可能留下部分附件；在源包不变的前提下重跑，可补齐缺失项。
3. 仅所有指定附件验证通过后，在临时裸库读取最新 `updates` 树，单独修改根目录 `<channel>.json`，保留其他所有文件。禁止倒退、同序号换包或改写同版清单。相同 JSON 无需再提交。并发更新时停止，从新分支头重试；不强推。
4. 推送后再次核验远端分支头及 `https://cnb.cool/OpenPAL4/OpenPAL4/-/git/raw/updates/<channel>.json` 匿名原文。若此处失败，远端可能已经更新；检查公开内容，等待缓存刷新后重跑原命令，不回滚到旧版。Git 凭据只在远端子进程环境内设置，不改本地 Git 配置。

离线测试（从仓库根进入下列目录，模拟 HTTP 和 Git，不访问远端）：

```text
cd tools/ci
python -B -m unittest test_cnb_release test_switch_release test_switch_home_release test_updates.PublicEndpoints
```
