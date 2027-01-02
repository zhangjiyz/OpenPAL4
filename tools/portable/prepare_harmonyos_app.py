"""Prepare a clean HarmonyOS DevEco project without signatures or game assets.

Generates:
  * ohos-app/build-profile.json5 from build-profile.json5.template if absent
    (never writes signing credentials)
  * AppScope/resources/base/media/app_icon.png, the standard OpenPAL4 icon
    (not extracted from the game; overwritten only when missing)
  * entry/src/main/resources/rawfile/steam/{cpks.txt,ui.tsv,hd-ui.json} indexes
"""
import argparse
from pathlib import Path
import shutil
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
APP = ROOT / "game/ports/harmonyos/ohos-app"
sys.path.insert(0, str(HERE))
import stage_harmonyos_steam


def prepare(ui_dir: Path | None = None):
    template = APP / "build-profile.json5.template"
    profile = APP / "build-profile.json5"
    if not profile.is_file():
        if not template.is_file():
            raise FileNotFoundError(template)
        profile.write_bytes(template.read_bytes())
    icon = APP / "AppScope/resources/base/media/app_icon.png"
    if not icon.is_file():
        icon.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / "assets/branding/openpal4.png", icon)
    stage_harmonyos_steam.stage(ui_dir, stage_harmonyos_steam.DEFAULT_RAWFILE)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ui-dir", "--prepared", type=Path,
                        help="Optional prepared HD UI directory to generate ui.tsv")
    args = parser.parse_args()
    prepare(args.ui_dir)
