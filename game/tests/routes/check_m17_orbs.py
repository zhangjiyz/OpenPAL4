"""Verify sequential hidden VK runs: yellow, red, blue, then a cold reload."""
import argparse
import json
from pathlib import Path


def check(roots):
    colors = ("yellow", "red", "blue")
    for step, root in enumerate(roots):
        logs = root / "logs"
        if step and (roots[step - 1] / "save/1.dat").read_bytes() != (root / "save/0.dat").read_bytes():
            raise ValueError(f"{root}: not the previous slot 1 export")
        scene = json.loads((logs / "scene-objects-probe.json").read_bytes())
        objects = {obj["name"]: obj for obj in scene["objects"]}
        for index, color in enumerate(colors):
            complete = index <= step
            for i in (1, 2, 3):
                lamp = objects[f"{color}Ball{i:02}"]
                for field in ("visible", "world", "drawable"):
                    if bool(lamp[field]) != complete:
                        raise ValueError(f"{root}: {lamp['name']} {field} expected {complete}")
            if objects[color]["interaction_enabled"] == complete:
                raise ValueError(f"{root}: {color} interaction state incorrect")
        if step == len(colors):
            continue
        receipt = json.loads((logs / "test-machine.json").read_bytes())
        prop, = receipt["properties"]
        if not (receipt["object"] == colors[step] and receipt["scene"] == "M17/5"
                and receipt["applied"] and receipt["boundary"] == "restored"
                and prop["id"] == (3251, 3250, 3252)[step]
                and prop["before"] - prop["after"] == 3
                and "test machine hint visible=1" in (logs / "runtime.log").read_text(errors="replace")):
            raise ValueError(f"{root}: incomplete interaction or wrong inventory delta")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runs", nargs=4, type=Path, help="private run roots with logs/ and save/")
    check(parser.parse_args().runs)
    print("M17/5: three payments, nine lamps and restored interaction gates passed")
