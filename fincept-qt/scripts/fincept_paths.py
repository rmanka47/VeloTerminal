"""Paths for Velo Terminal analytics scripts.

The terminal passes VELO_DATA_DIR to its Python processes. Standalone scripts
use the platform-specific Velo data folder. The optional legacy keyword in
user_data_dir and user_data_file preserves compatibility with bundled callers.
"""

import os
import sys
import tempfile
from pathlib import Path

EDITION_DATA_DIR_NAME = "com.velo.Terminal"
DATA_DIR_ENV = "VELO_DATA_DIR"


def _platform_data_base() -> Path:
    """The platform folder that holds the data root, as AppPaths::platform_data_base()."""
    if os.name == "nt":
        local = os.environ.get("LOCALAPPDATA", "").strip()
        return Path(local) if local else Path.home() / "AppData" / "Local"
    if sys.platform == "darwin":
        return Path.home() / "Library" / "Application Support"
    # AppPaths uses ~/.local/share (not $XDG_DATA_HOME): the Flatpak persists
    # exactly that folder.
    return Path.home() / ".local" / "share"


def data_root() -> Path:
    """The edition's data root: VELO_DATA_DIR, else the platform default."""
    raw = os.environ.get(DATA_DIR_ENV, "").strip()
    if raw:
        return Path(raw).expanduser()
    return _platform_data_base() / EDITION_DATA_DIR_NAME


def _ensure_dir(path: Path) -> Path:
    path.mkdir(parents=True, exist_ok=True)
    return path


def user_data_dir(*parts: str, legacy=None) -> Path:
    """Return and create a folder under this installation's script data."""
    return _ensure_dir(data_root().joinpath("script-data", *parts))


def user_data_file(*parts: str, legacy=None) -> Path:
    """Return a file under this installation's script data, creating its parent."""
    path = data_root().joinpath("script-data", *parts)
    _ensure_dir(path.parent)
    return path


def cache_dir(*parts: str) -> Path:
    """Folder for downloads and caches that can be fetched again; created on demand."""
    return _ensure_dir(data_root().joinpath("cache", "scripts", *parts))


def cache_file(*parts: str) -> Path:
    """A cache file under cache_dir(); its folder is created on demand."""
    target = data_root().joinpath("cache", "scripts", *parts)
    _ensure_dir(target.parent)
    return target


def log_dir() -> Path:
    """The edition's log folder (the default profile's), created on demand."""
    return _ensure_dir(data_root() / "logs")


def atomic_write_text(path, text: str, encoding: str = "utf-8") -> None:
    """Replace `path` with `text` in one step: a reader sees the old or the new
    content, never half a file, and a crash mid-write leaves the old file."""
    target = Path(path)
    target.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix="." + target.name + ".", suffix=".tmp", dir=str(target.parent))
    try:
        with os.fdopen(fd, "w", encoding=encoding, newline="") as fh:
            fh.write(text)
            fh.flush()
            os.fsync(fh.fileno())
        os.replace(tmp, target)
    except BaseException:
        try:
            os.unlink(tmp)
        except OSError:
            pass
        raise
