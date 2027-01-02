# OpenPAL4 · 桌面 Linux VK

这是桌面 Linux 的原生 SDL2 + Vulkan 版本，不是旧 GL3/GLES 版，也不是 R36S 固件包。
使用 ArkOS 掌机及其 Vulkan 1.0 驱动时，见 [R36S 独立测试入口](r36s/README.md)。
需要支持 Vulkan 1.1、图形和计算队列及窗口呈现的驱动，不要求硬件光追。
桌面包提供 Ubuntu 24.04 x86_64 与 ARM64 两种原生构建。程序包不含原版数据、高清界面或存档。

## 高清界面与游戏内面板

在桌面启动器点击「下载并安装高清界面」。独立界面包使用和程序更新相同的下载源：
先取 CNB，传输或大小、SHA-256 校验失败后再取 GitHub；取消后不再切换源。
也可事先从
[独立高清界面包 1.0.0](https://github.com/betesla/OpenPAL4/releases/download/hd-ui-v1.0.0/OpenPAL4-HD-UI-1.0.0.zip)
下载，点击「选择高清 ZIP」；若已解压则点「选择目录」。ZIP 按发布版本校验长度和 SHA-256，
默认安装至 ~/.local/share/pal4/ui/hd-ui-1.0.0/，不覆盖已有目录。单独选择的路径供图形启动器使用，
命令行可指定 --rmlui-data。界面包不含游戏资源，仍需选择本地正版 gamedata。

游戏中按 F10 或点击箭头打开面板，Esc 收起。可显示帧率与曲线、自动推进剧情、快进、
截图反馈和开启调试。反馈需主动提交；调试增加的金钱和数值可能随存档保存。

## 运行

安装对应显卡的 Vulkan 驱动。Ubuntu 24.04 的其余运行依赖：

```sh
sudo apt install libvulkan1 libsdl2-2.0-0 libsdl2-mixer-2.0-0 libmpv2 python3 python3-tk libcurl4t64 libssl3t64 ca-certificates
```

解压后在程序目录运行 `./OpenPAL4`，从启动器「数据与存档」选择本地游戏目录或单独导入编号存档。
主页显示资源检查结果，已有存档不会被覆盖。「设置」会直接进入游戏标题画面的设置页。
其中「渲染缩放」可选 50%、67%、75%、85%、100%（默认），按比例调整 3D 场景的宽和高，
不改变界面分辨率。应用后无需重启游戏，设置保存在 `$XDG_DATA_HOME/pal4/pal4-render.cfg`
（默认 `~/.local/share/pal4/pal4-render.cfg`）。本次启动可用 `PAL4_RENDER_SCALE_PERCENT=75 ./OpenPAL4`
覆盖保存值；直接传入 `--render-scale-percent 75` 时，命令行优先于环境变量。

不强制从 PC 导入数据。启动器不需要 Vulkan 即可打开；启动游戏仍需 Vulkan。
无图形环境或未安装 Tk 时无参数入口会回退为直接启动游戏。任何命令行参数均绕过图形界面，保留原有用法：

```sh
./OpenPAL4 "/路径/PAL4.pal4data"           # 校验、导入并启动
./OpenPAL4 "/路径/已解包的 PAL4"          # 直接使用，不复制
./pal4-linux-vulkan --data "/路径/gamedata" --rmlui-data "/路径/高清 UI"
```

导入需要包含运行时 UI 的 v1 数据包和足够的解包空间，使用现有数据包工具逐项校验。
默认写入 `~/.local/share/pal4/resources/`，成功后只需运行 `./OpenPAL4`。
导入不会覆盖已有目录，也不导入包中存档。可直接指定其他已解包目录，无需更换已导入的数据。
未导入时默认尝试工作目录的 `PAL4/gamedata`，自动查找同级
`mods/openpal4/gamedatas/ui` 或 `ui/rmlui`。原版资源会按游戏运行时的规则处理大小写；高清 UI 路径需保持原有大小写。

存档在 `~/.local/share/pal4/save/`，设置在其上一级，日志在 `~/.local/state/pal4/logs/`。
启动器只在观察到游戏由崩溃信号终止时保留错误报告；只有用户确认后才上传信号、时间及版本，
不会自动上传日志或存档。启动器关闭期间无法监测游戏进程。
设置绝对路径的 `XDG_DATA_HOME`、`XDG_STATE_HOME` 可替换这两个基础目录。
`--save-root` 指向包含 `save/` 的目录；`--logs` 指向日志目录。
例如 `./OpenPAL4 --load-slot 1 --fullscreen`。不需要 Python 时可直接使用同目录的 ELF。

桌面启动器的「数据与存档」中可打开「局域网配对与同步」，窗口跟随启动器的深浅色主题。
两台设备都启用后，点击「发现设备」，或填写对方局域网 IP 再查找。选中未配对设备后，
点击「发起配对」，双方核对六位数字并分别确认。选中已配对设备可同步存档、获取游戏数据或解除配对。
传输时底部显示任务状态、有总量时显示百分比；要中止请点「取消传输」，关闭窗口不会取消后台任务。
「自动同步存档」默认开启；「向配对设备共享游戏数据」默认关闭，只需在提供数据的设备上开启。
配对与传输仅在本地网络进行。启动游戏或导入本地存档时会暂停 LAN 服务，返回启动器后恢复。
Linux 的配对密钥与选项保存在 `~/.local/state/pal4/lan/`，不放入游戏数据目录。

## 桌面自动更新

从与本机架构匹配的官方 Linux 发布包解压到当前用户可写的目录。无参数运行 `./OpenPAL4` 时，
图形启动器会在后台按本机 ELF 架构检查更新：x86_64 读取 `linux.json`，ARM64 读取
`linux-arm64.json`。两者都优先读取 CNB（OpenPAL4/OpenPAL4），
清单不可用或校验失败时回退到 GitHub（betesla/OpenPAL4）。有效清单显示已是最新版时不重试。
安装包也按相同顺序下载；下载失败、大小或 SHA-256 不符时清空临时文件，按同一清单重新校验备用源。
取消不重试。重定向仅允许各自的 HTTPS 附件域名，下载验证完成后才解包。
右上角显示「更新至」时点击并确认，即可下载、校验、安装和重启；也可点击「检查更新」手动重试。
先关闭正在运行的游戏。更新仅替换发布包内指定的程序文件，不移动游戏数据、高清界面、存档或个人设置。
下载大小、SHA-256、包内路径或版本不符时不安装。替换或启动失败会尝试回滚，
若回滚未完成，错误提示会列出保留的备份目录。解包前验证游戏 ELF 架构，拒绝交叉架构包；
无需 sudo。
命令行直接启动、无图形界面、源码目录与 R36S 不运行自动更新。

x86_64 更新清单/文件名保持 `linux.json` 与 `OpenPAL4-Linux-x86_64.tar.gz`。
ARM64 使用 `linux-arm64.json`、`OpenPAL4-Linux-arm64.tar.gz` 和
`linux-arm64-v<version>` release tag；两个通道互不覆盖。通用 ARM64 包以 Ubuntu 24.04
ARM64 原生 runner 构建，不复用 R36S 的 ArkOS/Mali GBM sysroot 或 DRM 启动方式；安装包仍
依赖目标发行版提供 ABI 兼容的 Vulkan 驱动/loader、SDL2、MPV、OpenSSL 和 libcurl。

## 从公开源码构建

使用 CMake 3.26+ 和 C++20 工具链。共享碰撞检测不再依赖 RenderWare SDK。
共享构建会获取固定版本的 FreeType 和 OpenAL Soft。以下命令在仓库根目录执行：

```sh
sudo apt install build-essential cmake ninja-build pkg-config glslang-tools libvulkan-dev libsdl2-dev libsdl2-mixer-dev libmpv-dev libcurl4-openssl-dev libssl-dev
cmake -S game/ports/linux -B build/linux-vk -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux-vk --target pal4-linux-vulkan -j10
cmake --install build/linux-vk --prefix "$PWD/OpenPAL4-Linux" --strip
```

首页仅显示 Linux 端版本（默认读取 `launcher/versions/linux.txt`，未正式发版时为 `dev`）。
「关于」同时显示 `launcher/versions/core.txt` 中的核心版本和 Linux 端版本。
发行包可用 `-DPAL4_LINUX_PORT_VERSION=实际版本号` 单独覆盖本端版本。
旧构建目录若缓存过端版本，首次用 `-U PAL4_LINUX_PORT_VERSION` 重新配置以恢复文件默认值。

安装目录是可移动的，请保留程序旁的五个 `.spv` 文件，以及启动器和游戏窗口共用的
`openpal4.png`。直接构建的 ELF 在
`build/linux-vk/vulkan/`。运行 `./OpenPAL4 --self-test` 可在不创建窗口的情况下
核对原版数据库、N01 场景和 OJ29 模型；它不能验证 GPU 渲染。

安装入口的参数、XDG 路径、坏包、不覆盖存档和主题切换由启动器测试检查。
安装 `python3-tk xvfb xauth` 后运行
`xvfb-run -a ctest --test-dir build/linux-vk -R '^pal4-linux-launcher$' --output-on-failure`，
可在独立虚拟屏幕验证已打开的弹窗跟随换色。没有 Tk 或显示环境时对应测试会跳过。

## 隔离回归

在仓库根目录指定真实资源、已安装的可执行文件和新的私有输出目录：

```sh
python3 game/tests/routes/run_vk_story_route.py game/tests/routes/vk_story_opening.json \
    "$PWD/output/linux-opening" --exe "$PWD/OpenPAL4-Linux/pal4-linux-vulkan" \
    --data "$PAL4_ROOT/gamedata" --ui "$PAL4_ROOT/mods/openpal4/gamedatas/ui"
```

路线使用隐藏窗口、隔离存档和静音设备。无桌面环境可使用 Xvfb 和 Mesa lavapipe，
不代表显卡性能或音频输出已验证。普通试玩不要设置 `PAL4_TEST_DISPLAY`。
可见自动测试按仓库约定设置 `PAL4_TEST_DISPLAY=1`，使用没有显示器偏好的私有配置；
每次启动重新枚举当前 3840×2160 的显示器。

2026-12-17 的 x86-64 回归使用 Ubuntu 24.04 / WSL2、Xvfb、Mesa lavapipe，
由真实 v1 包导入资源。标题菜单新游戏 → 青鸾峰取弓回到户外（10300）→
另存 99 号档 → 新进程读回 → 石沉溪洞一层（10600）通过。该路线跳过片头、
关闭场景阴影；另测了 Vulkan 窗口重建和阴影纹理计算。不是整章或全剧情验收。
