# OpenPAL4 macOS

最低部署目标为 macOS 12.0，使用支持 Metal 的 GPU。Apple Silicon 和 Intel 使用独立的单架构包。SDL2、SDL2_mixer、MoltenVK、FFmpeg、OpenAL Soft 和 FreeType 静态链接，运行时不需要 Homebrew 或 Vulkan SDK。游戏数据需自行导入。

## 构建和打包

Apple Silicon 和 Intel 共用 [macos.txt](../../../launcher/versions/macos.txt) 和
[macos-code.txt](../../../launcher/versions/macos-code.txt)。发布时递增 macOS 构建号并分别生成两个架构的
[更新清单](../apple/README.md)，不影响 iOS。

需要 macOS SDK、Apple Clang、CMake 3.26 或更新版本、Ninja、Python 3 和主机端的 `glslangValidator`。

从仓库根目录执行以下命令。首次配置和构建会下载固定版本的依赖。FFmpeg 仅启用游戏影片的 Bink 解码和音视频转换。请使用新构建目录，避免沿用旧版 Homebrew 库和系统默认部署目标。

```sh
brew install cmake ninja glslang
for arch in arm64 x86_64; do
  dir="build/mac12/$arch"
  cmake -S game/ports/macos -B "$dir" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES="$arch" -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0 || exit 1
  cmake --build "$dir" --target OpenPAL4 -j 8 || exit 1
  bash game/ports/macos/package.sh "$dir" output/macos || exit 1
done
```

打包脚本检查单一架构、最低系统版本和动态库路径，再用本机临时签名生成 `.app` 和 ZIP。无需 Apple 账号，未做公证。Apple Silicon 和 Intel 包分别命名为 `OpenPAL4-macOS-AppleSilicon.zip` 和 `OpenPAL4-macOS-Intel.zip`。每个同名目录内都有可直接启动的 `OpenPAL4.app`，版本号和构建号保留在应用内。重复打包请更换输出目录或先移走旧包。

打包脚本同时在 `output/macos/updates/` 生成 `macos-arm64.json` 和 `macos-x86_64.json`，每次只写本次构建架构对应的文件，不会自动发布。见 [Apple 更新步骤](../apple/README.md#发布更新)。

## 首次准备资源

双击 OpenPAL4.app 进入[启动器](../apple/README.md)。点「导入游戏数据」，选择[含高清 UI 的 .pal4data 资源包](../../../tools/portable/PAL4_DATA_PACKAGE.md)。应用会校验并解包到 `~/Library/Application Support/OpenPAL4/resources/`，默认跳过包内存档。导入完成后点「启动游戏」。已有完整资源时无需重新导入。游戏内可点悬浮箭头或按 F10 展开面板。

也可以提前用命令行解包到新的 resources 目录。

```sh
root="$HOME/Library/Application Support/OpenPAL4"
mkdir -p "$root"
python3 -B tools/portable/pal4_data_package.py extract data/PAL4.pal4data "$root/resources"
open "build/mac12/$(uname -m)/OpenPAL4.app"
```

之后可以双击 OpenPAL4.app 启动。存档放在 `~/Library/Application Support/OpenPAL4/save/`，日志在同级的 `logs/`。需要临时切换资源时，运行应用内的可执行文件并传入 `--data /path/to/gamedata`，会自动查找同级的 `mods/openpal4/gamedatas/ui`。

## 验证

```sh
arch=arm64  # 测试 Intel 包时改为 x86_64
exe="$PWD/build/mac12/$arch/OpenPAL4.app/Contents/MacOS/OpenPAL4"
xcrun vtool -show-build "$exe"
otool -L "$exe"
resources="$HOME/Library/Application Support/OpenPAL4/resources"
"$exe" --self-test
python3 -B game/tests/routes/run_vk_story_route.py game/tests/routes/vk_story_opening.json \
  "$PWD/output/macos-opening-$arch" --exe "$exe" --data "$resources/gamedata" \
  --ui "$resources/mods/openpal4/gamedatas/ui"
```

自检读取原版数据库、场景和模型。开场路线需要新的输出目录，使用隐藏窗口和独立存档，跳过片头、静音、关闭阴影并加速剧情。正常音画和真实输入需另行验证。

在 Apple Silicon 上通过 Rosetta 跑 x86_64 版本可验证转译运行路径。macOS 12 和 Intel 显卡的兼容性仍需在对应硬件与系统上确认。
