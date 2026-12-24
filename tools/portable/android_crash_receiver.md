# Android VK、桌面、iOS 与 Switch 启动器崩溃报告接收

客户端向 `https://pal4.pal4funs.top/openpal4/android/vk/crash-report` POST
UTF-8 `application/json`，上限 2 MiB。成功返回 200 和 JSON `reportId`。
重试需使用同一 ID 和内容。相同 ID 的不同内容返回 409，需要客户端保留冲突诊断。

将 Python 入口放到 `/opt/openpal4-android-crash-receiver/`，安装随附的 systemd
unit 并启用。后端仅绑定 `127.0.0.1:41827`。将 zone 配置置于 Nginx HTTP
作用域，将两个精确匹配的 `location =` 置于 PAL4 公共 HTTPS server 作用域。
不要合并为正则：已有的 `^~ /openpal4/android/vk/` 下载规则会抢先处理旧接口。核对 `nginx -t`
后平滑重载。

报告保存在 `/var/lib/openpal4-android-crash-reports/`，目录 0700，文件 0600。
服务按已归档的文件数量和字节数限制存储，上限分别为 2,000 份和 256 MiB。
管理员可在私有目录归档或清理旧报告。公网接口只接受 POST，不提供查询或下载。

Windows VK、Linux、Switch、iOS、macOS 在玩家主动选择上传后使用
`https://pal4.pal4funs.top/openpal4/launcher/vk/crash-report`。部署时同步更新
接收器与 Nginx 路由。复用 Android 的回执、限流、幂等写入和存储配额，不伪造
Android 设备型号、系统 API 或包名。平台以 `platform` 区分；旧 Android
协议保持不变。见 [客户端契约](../../launcher/core/crash/crash_report.h) 及
[本机回环测试](../../launcher/tests/test_crash_receiver.py)。普通退出不产生报告。

## Apple 客户端

部署前需将接收器更新到允许 `ios` 和 `macos` 的版本（两个 macOS 架构共用一个值），
无需新增路由。旧接收器会返回 HTTP 400。可用
`python3 -B launcher/tests/test_crash_receiver.py -v` 在本机验证两套协议、重试和冲突处理。

Apple 的 `reason=process` 只表示上次运行中断，也可能是系统回收或用户强制关闭。
`version` 取自当次会话（端版本-构建号），`crashTimeMs` 为末次内存采样时间，
无采样时为 0。玩家确认后，客户端只上传设备、内存、加载状态和日志片段等摘要，
不上传存档、截图或系统崩溃堆栈。完整本机报告仍在 `reports/last-interruption.json`。
只有 HTTP 200 且回执 ID 匹配时才在旁边写入 `.sent` 标记；网络或校验失败可重试或导出，
同一份报告沿用同一 ID，新报告不会受旧标记影响。
