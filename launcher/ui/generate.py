"""Compile the single launcher screen specification for native hosts (no runtime JSON or assets)."""
from pathlib import Path
import argparse
import json
import math
import re

ROOT = Path(__file__).resolve().parents[1]
SPEC = ROOT / "ui/home.json"
NATIVE = ROOT / "ui/home.h"
ANDROID = ROOT / "ports/android/java/org/pal4/port/LauncherUi.java"
LINUX = ROOT / "ports/linux/home_ui.py"


def quote(value):
    return json.dumps(value, ensure_ascii=False)


def upper(key):
    return re.sub("([A-Z])", r"_\1", key).upper()


def credits():
    readme = (ROOT.parent / "README.md").read_text(encoding="utf8")
    block = readme.split("## 鸣谢\n", 1)[1].split("\n## ", 1)[0]
    special = re.findall(r"^- \*\*(.+?)\*\*.*?：([^：]+?)。$", block, re.M)
    testers = re.findall(r"^\| ([^|]+?) \| [0-9]+ \|$", block, re.M)
    if not special or not testers:
        raise ValueError("Expected special thanks and tester names in README.md")
    return "\n".join(name + "：" + role for name, role in special) + "\n测试与反馈：" + "、".join(testers)


def about_text(spec, contributors):
    people = "\n".join(
        f'{person["role"]}：{person["name"]}  {person["url"]}'
        for person in contributors
    )
    return (f'{spec["title"]} · OpenPAL4\n非官方开源项目 · GPL-3.0-or-later\n'
            '程序免费，不含原版游戏资源，请勿购买倒卖版本。\n'
            f'GitHub  {spec["github"]}\nGitee  {spec["gitee"]}\n'
            f'支持 QQ 群：{spec["qq"]}\n{spec["portInvite"]}\n\n'
            f'主要贡献者\n{people}\n\n特别鸣谢\n{spec["thanks"]}\n'
            f'{spec["licenseNote"]}\n完整清单见项目仓库 docs/THIRD_PARTY_NOTICES.md。')


def emit_contributors(java, contributors):
    java.append("    private static final String[][] CONTRIBUTORS = {")
    java.extend("        {" + ", ".join(quote(person[key]) for key in ("role", "name", "url")) + "},"
                for person in contributors)
    java.append("    };")
    java.append("""    static int contributorCount() { return CONTRIBUTORS.length; }
    static String contributorRole(int i) { return i >= 0 && i < CONTRIBUTORS.length ? CONTRIBUTORS[i][0] : ""; }
    static String contributorName(int i) { return i >= 0 && i < CONTRIBUTORS.length ? CONTRIBUTORS[i][1] : ""; }
    static String contributorUrl(int i) { return i >= 0 && i < CONTRIBUTORS.length ? CONTRIBUTORS[i][2] : ""; }""")


def emit_themes(cpp, java, py, colors, labels):
    """Keep the preference (0=system, 1=light, 2=dark) separate from the resolved colors."""
    fields = list(colors["dark"])
    if set(colors) != {"dark", "light"} or set(fields) != set(colors["light"]) or len(labels) != 3:
        raise ValueError("Expected matching dark and light palettes and three theme labels")
    names = ", ".join(map(quote, labels))
    cpp.append("struct Palette { unsigned " + ", ".join(fields) + "; };")
    java.append("    static final class Palette {")
    py += ["from typing import NamedTuple", "", "class Palette(NamedTuple):"]
    for key in fields:
        java.append(f"        final int {upper(key)};")
        py.append(f"    {upper(key)}: str")
    java.append("        private Palette(" + ", ".join("int " + k for k in fields) + ") {")
    java.extend(f"            {upper(k)} = {k};" for k in fields)
    java += ["        }", "    }"]
    for theme in ("dark", "light"):
        values = [colors[theme][k] for k in fields]
        if not all(re.fullmatch("[0-9a-fA-F]{6}", rgb) for rgb in values):
            raise ValueError(f"Invalid RGB triplet in {theme} palette")
        cpp.append(f"inline constexpr Palette {theme}Palette{{" + ", ".join("0x" + v for v in values) + "};")
        java.append(f"    private static final Palette {theme.upper()} = new Palette(" +
                    ", ".join("0xff" + v for v in values) + ");")
        py.append(f"_{theme.upper()} = Palette(" + ", ".join(quote("#" + v) for v in values) + ")")
    cpp += ["inline constexpr const char *themeLabels[] = {" + names + "};", """
inline constexpr int themeMode(int mode) { return mode == 1 || mode == 2 ? mode : 0; }
inline constexpr int nextTheme(int mode) { return (themeMode(mode) + 1) % 3; }
inline constexpr const char *themeLabel(int mode) { return themeLabels[themeMode(mode)]; }
inline constexpr const Palette &palette(int mode, bool systemLight) {
    return (themeMode(mode) == 0 ? systemLight : mode == 1) ? lightPalette : darkPalette;
}"""]
    java += ["    private static final String[] THEME_LABELS = {" + names + "};", """
    static int themeMode(int mode) { return mode == 1 || mode == 2 ? mode : 0; }
    static int nextTheme(int mode) { return (themeMode(mode) + 1) % 3; }
    static String themeLabel(int mode) { return THEME_LABELS[themeMode(mode)]; }
    static Palette palette(int mode, boolean systemLight) {
        return (themeMode(mode) == 0 ? systemLight : mode == 1) ? LIGHT : DARK;
    }"""]
    py += ["_THEME_LABELS = (" + names + ")", """
def theme_mode(mode):
    return mode if type(mode) is int and mode in (1, 2) else 0

def next_theme(mode):
    return (theme_mode(mode) + 1) % 3

def theme_label(mode):
    return _THEME_LABELS[theme_mode(mode)]

def palette(mode, system_light):
    light = system_light if theme_mode(mode) == 0 else mode == 1
    return _LIGHT if light else _DARK
"""]


def theme_icons():
    """Closed contours in a 24-unit square, not dependent on a symbol font."""
    def arc(cx, cy, r, start, sweep, steps):
        angles = (start + sweep * i / steps for i in range(steps + 1))
        return [(cx + r * math.cos(a), cy + r * math.sin(a)) for a in angles]

    # Eight short rays with round ends.
    sun = [arc(12, 12, 5.65, 0, math.tau, 40)[:-1]]
    for i in range(8):
        a = math.tau * i / 8
        ray = []
        for distance, direction in [(10.3, -1), (8.35, 1)]:
            ray += arc(12 + distance * math.cos(a), 12 + distance * math.sin(a),
                       1, a + direction * math.pi / 2, math.pi, 6)
        sun.append(ray)

    # Join the two arcs at the circle intersections so the crescent has a
    # transparent cutout, even over pressed or highlighted backgrounds.
    r, inset, offset = 9.9, 9.55, 6.8
    a = -math.pi / 4
    outer = math.acos((r*r + offset*offset - inset*inset) / (2*r*offset))
    inner = math.acos((inset*inset + offset*offset - r*r) / (2*inset*offset))
    x, y = 12.5, 11.5
    moon = arc(x, y, r, a + outer, math.tau - 2 * outer, 36)
    moon += arc(x + offset*math.cos(a), y + offset*math.sin(a),
                inset, a + math.pi + inner, -2 * inner, 24)[1:-1]
    return {"sun": sun, "moon": [moon]}


def emit_icons(cpp, java, py):
    # Flat xy pairs with a (-1, -1) pen lift between contours.
    for name, contours in theme_icons().items():
        points = []
        for contour in contours:
            if points:
                points.extend(("-1.0", "-1.0"))
            points.extend(f"{v:.3f}" for point in contour for v in point)
        for lines, prefix, suffix, unit in [
            (cpp, f"inline constexpr float {name}Icon[] = {{", "};", "f"),
            (java, f"    private static final float[] {name.upper()} = {{", "    };", "f"),
            (py, f"_{name.upper()} = (", ")", ""),
        ]:
            lines.append(prefix)
            for i in range(0, len(points), 10):
                lines.append("        " + ", ".join(v + unit for v in points[i:i+10]) + ",")
            lines.append(suffix)
    cpp.append("""inline constexpr std::span<const float> themeIcon(int mode) {
    if (mode == 1) return sunIcon;
    if (mode == 2) return moonIcon;
    return {};
}""")
    java.append("""    private static final float[] NO_ICON = {};
    static float[] themeIcon(int mode) {
        return mode == 1 ? SUN : mode == 2 ? MOON : NO_ICON;
    }""")
    py.append("""def theme_icon(mode):
    return ((), _SUN, _MOON)[theme_mode(mode)]
""")


def generate():
    spec = json.loads(SPEC.read_text(encoding="utf8"))
    colors, layout = spec.pop("colors"), spec.pop("layout")
    themes = spec.pop("themeLabels")
    cards, desktop, footer = spec.pop("cards"), spec.pop("desktopData"), spec.pop("footer")
    period = spec.pop("pulseMs")
    contributors = spec.pop("contributors")
    if not contributors or any(set(person) != {"role", "name", "url"} for person in contributors):
        raise ValueError("Each contributor must define role, name, and url")
    if any(not re.fullmatch(r"https://space\.bilibili\.com/[0-9]+", person["url"]) for person in contributors):
        raise ValueError("Invalid Bilibili profile")
    spec["thanks"] = credits() + "\n感谢开源社区及所有参与测试的玩家。"
    spec["about"] = about_text(spec, contributors)
    header = "Generated by launcher/ui/generate.py from home.json + README.md. Do not edit."
    cpp = ["// " + header, "#pragma once", "#include <span>", "namespace pal4::launcher::ui {"]
    java = ["// " + header, "package org.pal4.port;", "final class LauncherUi {", "    private LauncherUi() {}"]
    py = ["# " + header]
    emit_themes(cpp, java, py, colors, themes)
    emit_icons(cpp, java, py)
    for key, value in spec.items():
        cpp.append(f"inline constexpr char {key}[] = {quote(value)};")
        java.append(f"    static final String {upper(key)} = {quote(value)};")
        py.append(f"{upper(key)} = {quote(value)}")
    emit_contributors(java, contributors)
    py.append(f"PULSE_MS = {period}")
    java.append(f"    static final int PULSE_MS = {period};")
    cpp.append(f"inline constexpr unsigned pulseMs = {period};")
    for kind, i in [("Title", 0), ("Hint", 1)]:
        values = [row[0] if i == 0 else quote(row[1]) for row in cards]
        alt = desktop[0] if i == 0 else quote(desktop[1])
        cpp += [f"inline constexpr const char *card{kind}Values[] = {{" + ", ".join(values) + "};",
                f"inline constexpr const char *card{kind}(int i, bool desktop = false) {{",
                f'    return i == 2 && desktop ? {alt} : i >= 0 && i < 4 ? card{kind}Values[i] : "";', "}"]
        java += [f"    private static final String[] CARD_{kind.upper()}S = {{" +
                 ", ".join([upper(x) if i == 0 else x for x in values]) + "};",
                 f"    static String card{kind}(int i) {{ return CARD_{kind.upper()}S[i]; }}"]
        values[2] = alt
        py.append(f'CARD_{kind.upper()}S = (' + ", ".join(upper(x) if i == 0 else x for x in values) + ")")
    labels = ", ".join(map(upper, footer))
    java += ["    private static final String[] FOOTER = {" + labels + "};",
             "    static String footer(int i) { return FOOTER[i]; }"]
    py.append("FOOTER = (" + labels + ")")
    cpp += ["inline constexpr const char *footerLabels[] = {" + ", ".join(footer) + "};",
            "struct Rect { int x, y, w, h; };"]
    for key, val in layout.items():
        name = key + "Base" if key in ("card", "footer") else key
        if type(val) is int:
            cpp.append(f"inline constexpr int {name} = {val};")
            java.append(f"    static final int {upper(name)} = {val};")
        else:
            cpp.append(f"inline constexpr Rect {name}{{" + ", ".join(map(str, val)) + "};")
            java.append(f"    static final int[] {upper(name)} = {{" + ", ".join(map(str, val)) + "};")
        py.append(f"{upper(name)} = {val}")
    cpp += ["""inline constexpr Rect card(int i) {
    Rect r = cardBase;
    r.x += (i % 2) * (r.w + columnGap);
    r.y += (i / 2) * (r.h + rowGap);
    return r;
}
inline constexpr Rect footer(int i) {
    Rect r = footerBase;
    r.x += i * (r.w + footerGap);
    return r;
}
inline constexpr unsigned pulse(unsigned long long elapsedMs) {
    const unsigned t = elapsedMs % pulseMs;
    const unsigned x = (t < pulseMs / 2 ? t : pulseMs - t) * 255 / (pulseMs / 2);
    return x * x * (765 - 2 * x) / (255 * 255);
}
inline constexpr unsigned warningFill(const Palette &p, unsigned long long elapsedMs) {
    const unsigned t = pulse(elapsedMs);
    unsigned rgb = 0;
    for (unsigned shift = 0; shift < 24; shift += 8) {
        const unsigned from = (p.warningPanel >> shift) & 255;
        const unsigned to = (p.warningPulse >> shift) & 255;
        rgb |= ((from * (255 - t) + to * t) / 255) << shift;
    }
    return rgb;
}
} // namespace pal4::launcher::ui"""]
    java.append("}")
    return {file: "\n".join(lines) + "\n" for file, lines in [(NATIVE, cpp), (ANDROID, java), (LINUX, py)]}


if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    cli.add_argument("--check", action="store_true")
    check = cli.parse_args().check
    for path, content in generate().items():
        if path.exists() and path.read_text(encoding="utf8") == content:
            continue
        if check:
            raise SystemExit(f"Outdated: {path}. Run python launcher/ui/generate.py")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content.encode("utf8"))
