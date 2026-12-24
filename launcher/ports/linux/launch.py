#!/usr/bin/env python3
"""Installed alongside the native Linux player; game data never goes in the bundle."""
import os
from pathlib import Path
import sys
import zipfile


def import_package(source):
    from pal4_data_package import UI_PREFIX, UI_REQUIRED, read_index, verify

    home = Path(os.environ.get("XDG_DATA_HOME", ""))
    if not home.is_absolute():
        home = Path.home() / ".local" / "share"
    root = home / "pal4" / "resources"
    if root.exists() or root.is_symlink():
        raise FileExistsError(f"已有游戏数据：{root}。请直接运行 ./OpenPAL4，未覆盖任何文件。")
    with zipfile.ZipFile(source) as package:
        index = read_index(package)
        if not all(UI_PREFIX + name in index for name in UI_REQUIRED):
            raise ValueError("数据包缺少界面资源，请用包含高清 UI 的制作器重新打包。")
    root.parent.mkdir(parents=True, exist_ok=True)
    print(f"正在校验并导入游戏资源到 {root}（不导入存档）…", flush=True)
    verify(source, root)
    return root / "gamedata"


def launch(args):
    executable = Path(__file__).resolve().with_name("pal4-linux-vulkan")
    if args and not args[0].startswith("-"):
        source = Path(args[0])
        if "--data" in args[1:]:
            raise ValueError("请只指定一个资源路径。")
        if source.is_file() and source.suffix.lower() == ".pal4data":
            data = import_package(source)
        else:
            data = source / "gamedata" if (source / "gamedata").is_dir() else source
            if not data.is_dir():
                raise ValueError(f"找不到游戏资源目录或 .pal4data 文件：{source}")
        args = ["--data", str(data), *args[1:]]
    os.execv(executable, [str(executable), *args])


if __name__ == "__main__":
    try:
        # Arguments keep the established command-line behavior, without importing Tk.
        # A missing graphical environment or Tk also keeps the old direct launch.
        if len(sys.argv) > 1 or not (os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")):
            launch(sys.argv[1:])
        else:
            try:
                import tkinter
                from desktop import run
            except ImportError:
                launch([])
            else:
                try:
                    root = tkinter.Tk()
                except tkinter.TclError as error:
                    print(f"OpenPAL4: 图形启动器不可用（{error}），直接启动游戏。", file=sys.stderr)
                    launch([])
                else:
                    run(root)
    except (OSError, ValueError, zipfile.BadZipFile) as error:
        sys.exit(f"OpenPAL4: {error}")
