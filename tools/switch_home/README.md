# OpenPAL4 HOME（本地打包）

独立应用 ID `01004f50414c6000`。不替换原开发图标、开发启动器或直接运行版 NSP，
正式发布时由[双包发布入口](../../docs/release/CNB_RELEASE.md)自动调用。仅适用于已有 homebrew 安装环境。安装一次生成的 NSP；
不另拷 NRO。包内不含游戏数据、用户存档或本地打包凭据。

## 构建

在仓库根 PowerShell 运行，使用 Python 3.11+、Git、WSL devkitPro
（devkitA64、libnx、make、elf2nso、npdmtool、nacptool、hactool），
以及本机已有的干净 nx-hbloader 82b95122c5ae8dc059bf23893ba7623c72c86773
和 hacBrewPack。下列路径为工具默认值，可省略最后两项。
变量分别指向当前版本正式玩家 NRO、已有本地打包文件、全新输出目录。

```powershell
python -B tools/switch_home/build.py `
    --nro $PlayerNro --keys $LocalPackagingFile --output-dir $NewOutput `
    --loader-source H:\PAL4\Tools\switch\nx-hbloader `
    --hacbrewpack H:\PAL4\Tools\switch\hacBrewPack\hacbrewpack
```

构建的 loader 使用 4 个作业。不要与其他构建叠加超过工程并发上限。
输入 NRO 必须是 PAL4 Vulkan/OpenPAL4，显示版本与 launcher/versions/switch.txt
一致，含正式版 shader 和截图/录屏标记。脚本只修改输出内的 loader 副本；
保留上游许可于 Program RomFS。打包器仅接收现有凭据文件路径，私有工具输出不落日志。
核验 PFS0、NCA 类型/ID/哈希，并回读 ExeFS、Program RomFS 的完整 NRO 和许可、
Control 图标及 NACP。成功后输出 OpenPAL4-HOME-版本.nsp、.sha256 和 verification.json。
重复构建使用新目录；第三方打包器可能引入随机性，不保证两个 NSP 逐字节相同。
不要分发中间目录。

## 启动与恢复

每次从 HOME 冷启动，loader 在交出控制权前检查
sdmc:/switch/pal4-vulkan/pal4_vulkan.nro：

- 缺失则建目录部署；已有标准正式版且版本较旧才备份并升级。同版本包括不同构建
  和更高版本一律从 SD 启动，故升级发布必须递增版本号。
- 身份检查只识别文件结构和元数据，不是对任意 SD 内容的身份认证。未知、
  截断或 QA/Dev 文件拒绝覆盖和启动。需要保留非标准文件时先另行移走。
- 仅在需要写入时挂载宿主 RomFS；独占临时名为目标路径后缀 .home-installing。
  预分配、写入、flush、关闭并重新读取核对 SHA-256，之后才把旧版改名到
  .previous.0 至 .previous.999 中首个空位。需要至少一份新 NRO 的额外空间。
  发布改名失败会尝试回滚；若两次改名之间中断，旧版留在备份中，目标缺失时重试部署。
  失败时不执行暂存文件。可写时在主程序同目录生成 `home-error.log`：
  405 为原文件、目录或备份检查；406–413 为挂载、复制、刷盘或卸载；
  414–416 为回读或摘要检查；420–421 为备份或发布改名。
- 显式 NextLoadPath（如更新后重启）不再次部署。正常退出且无下次路径时，
  由宿主执行 libnx 应用退出流程返回 HOME，而非直接终止进程或重新加载。
  原玩家自己的 NRO RomFS、游戏数据与存档路径不变。

## 验证

```powershell
python -B tools/switch_home/test_build.py
```

WSL 在仓库根执行下列命令；测试在 Linux 临时目录模拟 SD，不接触玩家文件：

```sh
src="$PWD/tools/switch_home/test_install.c"
dir=$(mktemp -d) && cd "$dir" && cc -std=gnu11 -Wall -Wextra "$src" -o test_install && ./test_install
```

主机用例覆盖路径与打包元数据校验、空路径退出钩子、首次部署、数字版本比较、
未知文件、备份碰撞、暂存失败、改名回滚与中断重试；不能替代真实 RomFS、FS
和 NextLoad 验证。真机另验：空 SD 应用目录首次启动、正常退出回 HOME、旧版升级与
备份、较新 SD 版本不回退、启动器在线升级重载后再从 HOME 进入。
