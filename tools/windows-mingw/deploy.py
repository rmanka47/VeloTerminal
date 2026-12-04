"""Stage the x86-64 Windows application and resolve its imported DLLs on Linux."""
import argparse
from collections import deque
from pathlib import Path
import re
from shutil import copy2, copytree, ignore_patterns, which
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("build", "qt", "openssl", "gcc-runtime", "pthread", "notices", "stage"):
        parser.add_argument("--" + option, type=Path, required=True)
    parser.add_argument("--objdump", default=which("x86_64-w64-mingw32-objdump"))
    parser.add_argument("--video-helper", type=Path)
    args = parser.parse_args()
    stage = args.stage
    stage.mkdir(parents=True, exist_ok=True)
    # A clean directory prevents DLLs or executable files from unrelated builds
    # being included when the installer bundles the entire stage.
    if any(stage.iterdir()):
        raise SystemExit(f"Use an empty staging directory: {stage}")

    def add(src, subdir=Path(".")):
        dest = stage / subdir / src.name
        dest.parent.mkdir(parents=True, exist_ok=True)
        copy2(src, dest)
        return dest

    seeds = [add(args.build / "VeloTerminal.exe")]
    add(args.build / "velo-edition.txt")
    plugins = {
        "platforms": ["qwindows", "qoffscreen"],
        "styles": ["qmodernwindowsstyle"],
        "imageformats": ["qgif", "qico", "qjpeg", "qsvg"],
        "iconengines": ["qsvgicon"],
        "sqldrivers": ["qsqlite"],
        "tls": ["qcertonlybackend", "qopensslbackend", "qschannelbackend"],
        "networkinformation": ["qnetworklistmanager"],
        "multimedia": ["ffmpegmediaplugin", "windowsmediaplugin"],
        "texttospeech": ["qtexttospeech_sapi"],
    }
    for group, names in plugins.items():
        for name in names:
            seeds.append(add(args.qt / "plugins" / group / (name + ".dll"), Path(group)))

    for filename in ("libssl-3-x64.dll", "libcrypto-3-x64.dll"):
        seeds.append(add(args.openssl / "bin" / filename))

    # Prefer the toolchain used for this build over the Qt kit's older runtime.
    dlls = {}
    directories = [args.qt / "bin", args.openssl / "bin",
                   args.build / "_deps/qgeoview-build/lib", args.gcc_runtime, args.pthread]
    for directory in directories:
        for src in directory.glob("*.dll"):
            dlls[src.name.lower()] = src

    pending = deque(seeds)
    scanned = set()
    os_imports = set()
    while pending:
        binary = pending.popleft()
        if binary in scanned:
            continue
        scanned.add(binary)
        pe = subprocess.check_output([args.objdump, "-p", str(binary)], text=True)
        for name in re.findall(r"DLL Name:\s*([^\s]+)", pe):
            lib = dlls.get(name.lower())
            if lib is None:
                os_imports.add(name.lower())
            elif not (stage / lib.name).exists():
                pending.append(add(lib))
            else:
                pending.append(stage / lib.name)

    for dirname in ("scripts", "resources"):
        copytree(args.build / dirname, stage / dirname,
                 ignore=ignore_patterns("*.qrc.depends", "__pycache__", "*.pyc"))
    if args.video_helper:
        copy2(args.video_helper, stage / "yt-dlp.exe")
    add(Path(__file__).resolve().parents[2] / "LICENSE")
    copytree(args.notices, stage / "licenses")
    (stage / "qt.conf").write_text("[Paths]\nPrefix=.\nPlugins=.\n", encoding="utf-8")
    print("External Windows system imports:", ", ".join(sorted(os_imports)))


if __name__ == "__main__":
    main()
