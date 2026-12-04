#!/usr/bin/env python3
"""Package a staged Velo Terminal x64 Windows application with NSIS 3.11."""
import argparse
import os
from pathlib import Path, PureWindowsPath
import re
import shutil
import struct
import subprocess
import tempfile


def quote(value):
    value = str(value)
    if "\n" in value or "\r" in value or '"' in value or "\x00" in value:
        raise ValueError(f"Unsupported NSIS path or value: {value!r}")
    return '"' + value.replace("$", "$$") + '"'


def validate_component(name):
    if (not name or name in (".", "..") or name[-1] in " ."
            or any(ord(c) < 32 or c in '<>:"/\\|?*' for c in name)
            or PureWindowsPath(name).is_reserved()):
        raise ValueError(f"Invalid Windows file name: {name!r}")


def require_x64_exe(path):
    with path.open("rb") as binary:
        if binary.read(2) != b"MZ":
            raise ValueError(f"{path} is not a Windows executable")
        binary.seek(60)
        (offset,) = struct.unpack("<I", binary.read(4))
        binary.seek(offset)
        if binary.read(6) != b"PE\0\0\x64\x86":
            raise ValueError(f"{path} is not an AMD64 Windows application")
        binary.seek(offset + 24)
        if binary.read(2) != b"\x0b\x02":
            raise ValueError(f"{path} does not contain a PE32+ header")


def collect_files(stage, source):
    files = {}
    directories = set()
    names = {}
    def remember(path):
        for component in path.parts:
            validate_component(component)
        key = str(path).casefold()
        if key in names and path != names[key]:
            raise ValueError(f"Windows path collision: {path} and {names[key]}")
        names[key] = path

    for root, subdirs, filenames in os.walk(stage):
        root = Path(root)
        for item in subdirs + filenames:
            real = root / item
            if real.is_symlink():
                raise ValueError(f"Stage must contain the Windows payload, not a symlink: {real}")
            rel = real.relative_to(stage)
            remember(rel)
            if str(rel).casefold() == "uninstall-velo-terminal.exe":
                raise ValueError(f"Reserved installer filename: {rel}")
            if real.is_dir():
                directories.add(rel)
            elif real.is_file():
                files[rel] = real
            else:
                raise ValueError(f"Unsupported staged entry: {real}")

    notices = {
        "LICENSE-AGPL.txt": "LICENSE",
        "Velo-README.md": "README.md",
        "JetBrains-Mono-OFL.txt": "fincept-qt/resources/fonts/OFL.txt",
        "VADER-LICENSE.txt": "fincept-qt/resources/vader/LICENSE.txt",
        "Strategies-NOTICE.txt": "fincept-qt/scripts/strategies/NOTICE.txt",
        "Strategies-Apache-2.0.txt": "fincept-qt/scripts/strategies/LICENSE-APACHE-2.0.txt",
        "QZip.txt": "fincept-qt/third_party/qzip/README.md",
    }
    folder = Path("Velo-Notices")
    remember(folder)
    if folder in files:
        raise ValueError(f"Stage includes a file named {folder}")
    directories.add(folder)
    for name, origin in notices.items():
        real = source / origin
        if not real.is_file():
            raise ValueError(f"Required notice missing: {real}")
        rel = folder / name
        remember(rel)
        if rel in directories:
            raise ValueError(f"Reserved license file is a directory: {rel}")
        if rel in files and files[rel].read_bytes() != real.read_bytes():
            raise ValueError(f"Different license file already staged at {rel}")
        files[rel] = real
    return files, directories


def target(rel):
    return '"$INSTDIR"' if rel == Path(".") else '"$INSTDIR\\' + str(PureWindowsPath(rel)).replace("$", "$$") + '"'


def compile_setup(args):
    stage = args.stage.resolve(strict=True)
    source = args.source.resolve(strict=True)
    dest = args.output.resolve()
    if dest.is_relative_to(stage):
        raise ValueError("Choose an output outside the staged tree")
    if not re.fullmatch(r"[0-9]+(?:\.[0-9]+){1,3}", args.version):
        raise ValueError("Use a numeric version with two to four components")
    parts = [int(x) for x in args.version.split(".")]
    if any(x > 65535 for x in parts):
        raise ValueError("Windows version components must fit in 16 bits")
    numeric = ".".join(str(x) for x in (parts + [0] * (4 - len(parts))))
    require_x64_exe(stage / "VeloTerminal.exe")
    files, dirs = collect_files(stage, source)
    template = Path(__file__).with_name("VeloTerminal.nsi")
    compiler = args.makensis or shutil.which("makensis")
    if not compiler:
        bundled = template.parent.parent / "nsis/bin/makensis"
        if bundled.is_file():
            compiler = str(bundled)
    if not compiler:
        raise ValueError("Install NSIS 3.11 or pass --makensis /path/to/makensis")
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="velo-nsis-", dir=dest.parent) as temp:
        temp = Path(temp)
        setup = temp / "VeloTerminal-Installer.exe"
        definitions = {
            "OUTPUT_FILE": setup,
            "APP_VERSION": args.version,
            "NUMERIC_VERSION": numeric,
            "LICENSE_FILE": source / "LICENSE",
            "APP_ICON": source / "fincept_icon.ico",
            "SIZE_KIB": (sum(p.stat().st_size for p in files.values()) + 1023) // 1024,
        }
        (temp / "build-defines.nsh").write_text(
            "".join(f"!define {key} {quote(value)}\n" for key, value in definitions.items()), encoding="utf-8")
        install = []
        grouped = {}
        for path, origin in sorted(files.items()):
            grouped.setdefault(path.parent, []).append((path, origin))
        for directory in [Path(".")] + sorted(dirs):
            install.append(f"SetOutPath {target(directory)}")
            for path, origin in grouped.get(directory, []):
                install.append(f"File {quote('/oname=' + path.name)} {quote(origin)}")
        (temp / "install-files.nsh").write_text("\n".join(install) + "\n", encoding="utf-8")
        remove = [f"Delete {target(path)}" for path in sorted(files)]
        remove.extend(f"RMDir {target(path)}" for path in sorted(dirs, key=lambda d: (-len(d.parts), d)))
        (temp / "remove-files.nsh").write_text("\n".join(remove) + "\n", encoding="utf-8")
        shutil.copyfile(template, temp / template.name)
        subprocess.run([str(compiler), "-V2", "-INPUTCHARSET", "UTF8", template.name], cwd=temp, check=True)
        require_x64_exe(setup)
        os.replace(setup, dest)
    print(f"Built {dest} ({dest.stat().st_size:,} bytes; {len(files):,} installed files).")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True, help="Root of the prepared Windows application")
    parser.add_argument("--source", type=Path, required=True, help="Velo source root containing LICENSE and icon")
    parser.add_argument("--version", required=True, help="Application version; e.g. 4.5.3")
    parser.add_argument("--output", type=Path, required=True, help="Installer executable to create")
    parser.add_argument("--makensis", type=Path, help="Path to the NSIS 3.11 compiler")
    args = parser.parse_args()
    try:
        compile_setup(args)
    except (OSError, ValueError, struct.error, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")

