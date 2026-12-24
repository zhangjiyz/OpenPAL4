"""Package an NRO and update manifest. Legacy HOME repair ZIP is local opt-in."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
from zipfile import ZIP_DEFLATED, ZipFile

INSTALL = "switch/pal4-vulkan/pal4_vulkan.nro"
HOME = "switch/pal4-dev/pal4_dev_launcher.nro"
VERSIONS = Path(__file__).resolve().parents[3] / "launcher" / "versions"


def version(text):
    if not isinstance(text, str) or not re.fullmatch(r"(?:0|[1-9][0-9]{0,5})(?:\.(?:0|[1-9][0-9]{0,5})){2}", text):
        raise ValueError("Invalid launcher version")
    return tuple(map(int, text.split(".")))


def source_versions():
    """Read the same single-line values used by the launcher CMake build."""
    core, port = ((VERSIONS / name).read_text(encoding="utf8").strip()
                  for name in ("core.txt", "switch.txt"))
    version(core)
    version(port)
    if len(port) >= 16:
        raise ValueError("Switch version does not fit the NACP display version")
    return core, port


def version_from_nro(data):
    if data[16:20] != b"NRO0":
        raise ValueError("expected a Switch NRO")
    aset, = struct.unpack_from("<I", data, 24)
    if data[aset:aset+4] != b"ASET":
        raise ValueError("missing NRO assets")
    offset, size, romfs, length = struct.unpack_from("<4Q", data, aset+24)
    if size != 0x4000 or not length or offset+size > romfs or aset+romfs+length > len(data):
        raise ValueError("invalid NACP/RomFS range")
    nacp = data[aset+offset:aset+offset+size]
    if not nacp.startswith(b"PAL4 Vulkan\0"):
        raise ValueError("not a PAL4 Vulkan release")
    shaders = data[aset+romfs:aset+romfs+length]
    for shader in ("atomic_basic.vert", "atomic_basic.frag", "combat_oldtv.frag",
                   "scene_invert.frag", "scene_blur.frag"):
        if (shader + ".spv").encode() not in shaders:
            raise ValueError(f"missing {shader}")
    port = nacp[0x3060:0x3070].split(b"\0")[0].decode("ascii")
    version(port)
    return port


def home_entry(source, version):
    data = source.read_bytes()
    if data[16:20] != b"NRO0":
        raise ValueError("expected the HOME entry NRO")
    aset, = struct.unpack_from("<I", data, 24)
    if data[aset:aset+4] != b"ASET" or aset+56 > len(data):
        raise ValueError("missing HOME entry assets")
    offset, size = struct.unpack_from("<QQ", data, aset+24)
    nacp = data[aset+offset:aset+offset+size]
    if (size != 0x4000 or len(nacp) != size or not nacp.startswith(b"OpenPAL4 HOME\0") or
            nacp[0x3060:0x3070].split(b"\0")[0] != version.encode("ascii") or
            ("sdmc:/" + INSTALL).encode() + b"\0" not in data[:aset]):
        raise ValueError("HOME entry must forward to this PAL4 Vulkan release")
    return data


def package(source, directory, notes, home=None):
    core, port = source_versions()
    data = source.read_bytes()
    if version_from_nro(data) != port:
        raise ValueError("NRO version differs from launcher/versions/switch.txt")
    overlay = {INSTALL: data}
    if home is not None:
        overlay[HOME] = home_entry(home, port)
    if len(notes.encode("utf-16le")) > 2400 or any(
            (ord(c) < 32 and c not in "\n\r\t") or 127 <= ord(c) <= 159 for c in notes):
        raise ValueError("invalid release notes")
    name = f"OpenPAL4-Switch-{port}"
    manifest = dict(platform="switch", versionName=port, coreVersion=core, portVersion=port, tag="switch-v"+port,
                    file=name+".nro", size=len(data), sha256=hashlib.sha256(data).hexdigest(),
                    releaseNotes=notes)
    payload = json.dumps(manifest, ensure_ascii=False, separators=(",", ":")).encode()
    if len(payload) > 4096 or len(data) > 512*1024*1024:
        raise ValueError("update exceeds launcher limits")
    directory.mkdir(parents=True, exist_ok=True)
    if any(directory.iterdir()):
        raise FileExistsError("use an empty output directory to avoid mixing release and repair files")
    nro = directory / manifest["file"]
    index = directory / "latest.json"
    files = [nro, index]
    nro.write_bytes(data)
    index.write_bytes(payload)
    if home is not None:
        repair = directory / (name+"-SD.zip")
        with ZipFile(repair, "x", compression=ZIP_DEFLATED) as archive:
            for path, payload_data in overlay.items():
                archive.writestr(path, payload_data)
        with ZipFile(repair) as archive:
            if archive.namelist() != list(overlay) or any(
                    archive.read(path) != chunk for path, chunk in overlay.items()):
                raise ValueError("SD overlay verification failed")
        files.append(repair)
    sums = "".join(f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n" for p in files)
    with (directory/"SHA256SUMS.txt").open("x", encoding="ascii") as output:
        output.write(sums)
    print(sums, end="")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--notes", required=True)
    parser.add_argument("--home-entry", type=Path,
                        help="also create a local repair ZIP for a legacy HOME entry; do not publish it")
    args = parser.parse_args()
    package(args.source, args.output, args.notes, args.home_entry)
