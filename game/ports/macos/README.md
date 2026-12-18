# OpenPAL4 macOS

Apple Silicon 本机开发版，使用 SDL2、MoltenVK、SDL2_mixer 和 FFmpeg。生成的应用依赖本机 Homebrew 动态库和 Vulkan 驱动。

## 构建

安装 Xcode 命令行工具。准备[构建说明](../../../docs/BUILDING.md)中的 RenderWare 碰撞头文件，保留其依赖和原始换行。默认目录为 `refcode/renderwareGraphics/Graphics/rwsdk/include/null`，也可在配置时指定 `-DPAL4_RW_COLLISION_SDK_INCLUDE=/path/to/include/null`。从仓库根目录执行以下命令，首次配置会下载指定版本的 OpenAL Soft 和 FreeType。

```sh
brew install cmake ninja pkgconf sdl2 sdl2_mixer ffmpeg glslang vulkan-headers vulkan-loader molten-vk
cmake -S game/ports/macos -B build/macos -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build/macos --target OpenPAL4 -j 8
```

## 首次准备资源

双击 OpenPAL4.app。缺少必要资源时，在系统文件选择框中选取[含高清 UI 的 .pal4data 资源包](../../../tools/portable/PAL4_DATA_PACKAGE.md)。应用会校验并解包到 `~/Library/Application Support/OpenPAL4/resources/`，跳过包内存档，然后直接启动游戏。取消选择会退出应用，导入失败可重新选择。已有完整资源时直接启动，更新应用也无需重新导入。

也可以提前用命令行解包到新的 resources 目录。

```sh
root="$HOME/Library/Application Support/OpenPAL4"
mkdir -p "$root"
python3 -B tools/portable/pal4_data_package.py extract data/PAL4.pal4data "$root/resources"
open build/macos/OpenPAL4.app
```

之后可以双击 OpenPAL4.app 启动。存档放在 `~/Library/Application Support/OpenPAL4/save/`，日志在同级的 `logs/`。需要临时切换资源时，运行应用内的可执行文件并传入 `--data /path/to/gamedata`，会自动查找同级的 `mods/openpal4/gamedatas/ui`。

## 验证

```sh
exe="$PWD/build/macos/OpenPAL4.app/Contents/MacOS/OpenPAL4"
resources="$HOME/Library/Application Support/OpenPAL4/resources"
"$exe" --self-test
python3 -B game/tests/routes/run_vk_story_route.py game/tests/routes/vk_story_opening.json \
  "$PWD/output/macos-opening" --exe "$exe" --data "$resources/gamedata" \
  --ui "$resources/mods/openpal4/gamedatas/ui"
```

自检读取原版数据库、场景和模型。开场路线需要新的输出目录，使用隐藏窗口和独立存档，跳过片头、静音、关闭阴影并加速剧情。正常音画和真实输入需另行验证。
