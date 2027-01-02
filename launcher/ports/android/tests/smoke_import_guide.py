"""Exercise the Steam-enabled launcher on a test emulator; never start a download."""
import argparse
import re
import subprocess
import time
import xml.etree.ElementTree as ET


def check(adb, device, package="org.pal4.port"):

    def shell(*args):
        return subprocess.check_output([adb, "-s", device, "exec-out", *args], timeout=20).decode("utf8")

    def screen():
        for _ in range(4):
            dump = shell("uiautomator", "dump", "/dev/tty")
            if "</hierarchy>" in dump:
                root = ET.fromstring(dump[:dump.index("</hierarchy>") + len("</hierarchy>")])
                nodes = [node.attrib for node in root.iter("node") if node.get("package") == package]
                if nodes:
                    return nodes
            time.sleep(0.5)
        raise AssertionError("Launcher did not expose a stable UI hierarchy")

    def find(nodes, label):
        for node in nodes:
            if label == node["text"] and node["clickable"] == "true":
                return node
        for node in nodes:
            if label in node["text"] or label in node["content-desc"]:
                return node
        raise AssertionError(f"Missing launcher control: {label}")

    def tap(nodes, label):
        node = find(nodes, label)
        if node["enabled"] != "true" or node["clickable"] != "true":
            raise AssertionError(f"Not actionable: {label}")
        left, top, right, bottom = map(int, re.findall(r"\d+", node["bounds"]))
        shell("input", "tap", str((left + right) // 2), str((top + bottom) // 2))
        time.sleep(0.45)
        return screen()

    if shell("getprop", "ro.kernel.qemu").strip() != "1":
        raise RuntimeError("Use an Android test emulator")
    shell("am", "start", "-W", "-n", package + "/org.pal4.port.AndroidLauncherActivity")
    home = screen()
    card = find(home, "数据与存档")
    assert card["clickable"] == "true"
    assert not any("单独导入存档" in node["text"] for node in home)
    ready = "游戏数据已就绪" in card["content-desc"]
    assert (find(home, "启动游戏")["enabled"] == "true") == ready
    assert re.fullmatch(r"Core +\S+\nAndroid +\S+", find(home, "Core ")["text"])
    theme = find(home, "主题：")
    left, top, right, bottom = map(int, re.findall(r"\d+", theme["bounds"]))
    assert right - left == bottom - top
    for _ in range(3):
        home = tap(home, "主题：")
    assert find(home, "主题：")["content-desc"] == theme["content-desc"]
    for label, method, suffix in (
        ("游戏数据", "从 Steam 下载", ".pal4data"),
        ("仅存档", "Steam 云存档", ".pal4save"),
    ):
        storage = tap(home, "数据与存档")
        find(storage, "内部存储")
        find(storage, "SD 卡")
        # Export is available directly on the first page, even on a fresh
        # installation. Do not write to Downloads during the navigation smoke.
        export = find(storage, "导出存档")
        assert export["enabled"] == "true" and export["clickable"] == "true"
        options = tap(storage, "导入存档" if label == "仅存档" else "导入游戏数据")
        assert not any(node["text"] == "导出存档" for node in options)
        assert find(options, label)["checked"] == "true"
        if label == "仅存档":
            options = tap(options, "游戏数据")
            options = tap(options, "同时下载云存档")
            options = tap(options, label)
            assert not any(node["checkable"] == "true" and "覆盖" in node["text"] for node in options)
        assert not any("方块下载" in node["text"] for node in options)
        find(options, "登录 Steam")
        local = tap(options, "本地导入")
        if label == "仅存档":
            assert find(local, "覆盖同编号存档")["checked"] == "false"
            local = tap(local, "覆盖同编号存档")
        find(local, "选择文件")
        find(local, suffix)
        options = tap(local, method)
        find(options, "登录 Steam")
        find(options, "按提示完成验证")
        overwrite = "覆盖手机同编号存档（先备份）"
        if label == "游戏数据":
            find(options, "先校验已安装数据")
            login = tap(options, "登录 Steam")
            game = find(login, "游戏数据")
            assert game["text"] == "游戏数据" and game["checked"] == "true"
            assert not any("高清" in node["text"] for node in login)
            if find(login, "Steam 云存档")["checked"] != "true":
                login = tap(login, "Steam 云存档")
            find(login, "仅选云存档时可覆盖")
            assert not any(node["text"] == overwrite for node in login)
            login = tap(login, "游戏数据")
            assert find(login, overwrite)["checked"] == "false"
            login = tap(login, overwrite)
            find(login, "将覆盖手机同编号存档")
            login = tap(login, "游戏数据")
            assert not any(node["text"] == overwrite for node in login)
            login = tap(login, "游戏数据")
            assert find(login, overwrite)["checked"] == "false"
        else:
            assert not any(node["checkable"] == "true" and "覆盖" in node["text"] for node in options)
            login = tap(options, "登录 Steam")
            assert not any(node["text"] == "游戏数据" for node in login)
            find(login, "Steam 云存档")
            assert find(login, overwrite)["checked"] == "false"
            login = tap(login, overwrite)
            find(login, "将覆盖手机同编号存档")
        assert find(login, "记住登录")["checked"] == "false"
        assert find(tap(login, "记住登录"), "记住登录")["checked"] == "true"
        shell("input", "keyevent", "BACK")
        time.sleep(0.8)
        home = screen()

    about = tap(home, "关于")
    for name in ("北风7P", "掌机宇宙", "朝闻朝先森", "CV慕容承羿"):
        profile = find(about, name)
        if profile["clickable"] != "true" or "个人空间" not in profile["content-desc"]:
            raise AssertionError(f"Profile is not a link: {name}")
    find(about, "鸿蒙原生移植作者")
    find(about, "复制 QQ 群号")
    notes = tap(about, "鸣谢与许可")
    find(notes, "特别鸣谢")
    tap(notes, "关闭")
    print("PASS: unified guide, launch gating, versions, theme, Steam/local switch, overwrite reset, credits")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--adb", default="adb")
    parser.add_argument("--device", required=True)
    parser.add_argument("--package", default="org.pal4.port")
    args = parser.parse_args()
    check(args.adb, args.device, args.package)
