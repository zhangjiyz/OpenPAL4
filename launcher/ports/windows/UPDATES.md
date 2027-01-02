# Windows 更新

清单和 ZIP 分别按 CNB OpenPAL4/OpenPAL4、GitHub betesla/OpenPAL4 的顺序下载。
清单只接受 Windows 版本、标签和包名，不接受任意 URL。两个清单都返回 404 才判定尚未发布。
只允许一次 HTTPS 跳转：CNB 到 `asset.cnb.cool`，GitHub Release 到
`release-assets.githubusercontent.com` 或 `objects.githubusercontent.com`。GitHub raw 禁止跳转。

网络、解析、大小或 SHA-256 校验失败时切换至下一来源，从零开始，不拼接下载；
两次 ZIP 均对照同一清单。用户取消、本地暂存失败及安装失败不触发再次下载。
仅校验通过后才将暂存文件替换为目标 ZIP，安装器继续执行原有验证和回滚流程。

高清界面包独立于程序更新。点击开始游戏或设置时，若未找到完整资源，启动器会询问
是否下载。版本、大小及 SHA-256 来自构建时嵌入的 `launcher/versions/hd-ui.json`；
复用上述双源下载，不读取 Windows 更新清单。安装器使用同一个文件句柄复验并解压到
独立暂存目录，检查七个入口文件后再重命名，不替换已有目录，不写原版游戏或存档。
启动器离线测试不联网；可选联网复测命令为
`pal4_windows_launcher_contract.exe --download-hd-ui <不存在的测试目录>`。

Windows 构建目录中构建 `pal4_windows_launcher_contract` 和 `pal4_windows_install_driver` 后，
用 `ctest -R "pal4_windows_(launcher_contract|update_install)" --output-on-failure`
验证离线回退、取消、暂存清理及安装保护。
