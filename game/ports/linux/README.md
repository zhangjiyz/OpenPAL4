# OpenPAL4 · 桌面 Linux VK

这是桌面 Linux 的原生 SDL2 + Vulkan 版本，不是旧 GL3/GLES 版，也不是 R36S 固件包。
使用 ArkOS 掌机及其 Vulkan 1.0 驱动时，见 [R36S 独立测试入口](r36s/README.md)。
需要支持 Vulkan 1.1、图形和计算队列及窗口呈现的驱动，不要求硬件光追。
测试包面向 Ubuntu 24.04 x86-64。程序包不含原版数据、高清界面或存档。

## 运行

安装对应显卡的 Vulkan 驱动。Ubuntu 24.04 的其余运行依赖：

```sh
sudo apt install libvulkan1 libsdl2-2.0-0 libsdl2-mixer-2.0-0 libmpv2 python3 python3-tk
```

解压后在程序目录运行 `./OpenPAL4`，桌面启动器可选择已有的本地游戏目录、
检查缺失资源和导入编号存档；已有存档不会被覆盖。「设置」会直接进入游戏标题画面的设置页。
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

## 从公开源码构建

使用 CMake 3.26+ 和 C++20 工具链。共享碰撞检测不再依赖 RenderWare SDK。
共享构建会获取固定版本的 FreeType 和 OpenAL Soft。以下命令在仓库根目录执行：

```sh
sudo apt install build-essential cmake ninja-build pkg-config glslang-tools libvulkan-dev libsdl2-dev libsdl2-mixer-dev libmpv-dev
cmake -S game/ports/linux -B build/linux-vk -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux-vk --target pal4-linux-vulkan -j10
cmake --install build/linux-vk --prefix "$PWD/OpenPAL4-Linux" --strip
```

首页仅显示 Linux 端版本（默认读取 `launcher/versions/linux.txt`，未正式发版时为 `dev`）。
「关于」同时显示 `launcher/versions/core.txt` 中的核心版本和 Linux 端版本。
发行包可用 `-DPAL4_LINUX_PORT_VERSION=实际版本号` 单独覆盖本端版本。
旧构建目录若缓存过端版本，首次用 `-U PAL4_LINUX_PORT_VERSION` 重新配置以恢复文件默认值。

安装目录是可移动的，保留程序旁的五个 `.spv` 文件。直接构建的 ELF 在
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
