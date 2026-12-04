# Building the Velo Terminal 4.5.3 Windows x64 package

This source tree includes the five C++ dependencies compiled into or shipped alongside the Windows executable in the `vendor` folder. The desktop application source is in `fincept-qt`. Use the normal CMake project with the Linux-to-Windows build script below.

## Build environment

| Component | Version used |
|---|---|
| Linux build host | Debian 13, x86-64 |
| Target | Windows x86-64, MinGW-w64 POSIX threads |
| CMake | 3.27.7 |
| Ninja | 1.11.1 |
| GCC and libstdc++ | Debian `g++-mingw-w64-x86-64-posix` 14.2.0-19+27+b1 |
| MinGW-w64 headers / runtime | Debian `mingw-w64-x86-64-dev` 12.0.0-5 |
| Binutils | Debian `binutils-mingw-w64-x86-64` 2.44-3+12+b1 |
| Qt host and target kits | 6.8.3, open-source distribution |
| Qt kit downloader | aqtinstall 3.3.0 |
| OpenSSL | MSYS2 `mingw-w64-ucrt-x86_64-openssl` 3.6.5-1 |

The Debian packages are available from [the Debian archive](https://snapshot.debian.org/archive/debian/20261117T190000Z/). Install the development packages using your package manager, or unpack them to a private prefix and set `MINGW_BIN` and `MINGW_SYSROOT`. The GCC cross tools are Linux executables, and the target libraries are Windows binaries.

## Qt and OpenSSL

Use the open-source Qt archive or aqtinstall to obtain the matching Linux host tools and the Windows target kit. The Linux host runs moc, rcc and lrelease, so its Qt system dependencies must be installed, including the matching ICU runtime for the downloaded host kit. Set `LD_LIBRARY_PATH` if you installed those in a private prefix. The following commands may run in a writable tools directory.

```sh
python3 -m venv tools-venv
. tools-venv/bin/activate
python -m pip install aqtinstall==3.3.0 cmake==3.27.7 ninja==1.11.1.1
aqt install-qt linux desktop 6.8.3 gcc_64 -O ./QtHost
aqt install-qt windows desktop 6.8.3 win64_mingw -m qtcharts qtmultimedia qtwebsockets qtspeech -O ./QtWindows
curl -fLO https://repo.msys2.org/mingw/ucrt64/mingw-w64-ucrt-x86_64-openssl-3.6.5-1-any.pkg.tar.zst
echo '773e021ebad83f14b5c103db467411e8ff064663e1c7e7f730e2be72f4117064  mingw-w64-ucrt-x86_64-openssl-3.6.5-1-any.pkg.tar.zst' | sha256sum -c -
mkdir -p openssl
tar --zstd -xf mingw-w64-ucrt-x86_64-openssl-3.6.5-1-any.pkg.tar.zst -C openssl
export QT_HOST_PATH="$PWD/QtHost/6.8.3/gcc_64"
export QT_WINDOWS_PATH="$PWD/QtWindows/6.8.3/mingw_64"
export WINDOWS_OPENSSL="$PWD/openssl/ucrt64"
```

## Compile and stage

From the root of this source tree, with the environment variables above in scope, run the build script. The supplied source uses the lowercase Windows SDK header, the MinGW resource-compiler and import-library conventions, the Windows IP Helper import library, and Qt resources compressed with a codec the target supports. The three request-specific C++ thread-local objects with dynamic initialization have a single definition so MinGW links one initializer per thread. The application requires no keys for compilation.

```sh
bash tools/windows-mingw/build.sh "$PWD/build-windows-x64"
```

The executable is `build-windows-x64/VeloTerminal.exe`. Stage it with its matching Qt plugins, OpenSSL, compiler runtimes, Python scripts and application resources. Use a new, empty stage directory for each run.

```sh
python3 tools/windows-mingw/deploy.py \
    --build "$PWD/build-windows-x64" --qt "$QT_WINDOWS_PATH" --openssl "$WINDOWS_OPENSSL" \
    --gcc-runtime "$(dirname "$(x86_64-w64-mingw32-g++-posix -print-file-name=libstdc++-6.dll)")" \
    --pthread "/usr/x86_64-w64-mingw32/lib" --notices "$PWD/tools/windows-mingw/notices" \
    --stage "$PWD/stage"
```

`deploy.py` copies release DLLs and recursively resolves Portable Executable imports. Windows provides the remaining system libraries, such as Kernel32 and the Windows media APIs. The binary uses dynamically linked Qt and media libraries, which can be replaced in the installed application directory. The Velo app, QXlsx, Qt Advanced Docking System, MD4C and Ed25519 can be rebuilt from this source package. QGeoView is built as a separate DLL. Component license texts, source locations and applicable notices accompany the installer in `licenses`.

## Feature coverage

The MinGW Qt kit includes native charts, Qt Multimedia, SQLite, WebSockets, speech, and the libraries needed for market research, trading and AI tools. Qt does not ship WebEngineWidgets for this target kit. Embedded JavaScript KLine charts and automation of embedded web content require a build with Qt WebEngine. The optional external yt-dlp video helper can be supplied separately for YouTube dashboard streams.

## Build the installer

Install the Debian NSIS 3.11 compiler and run the following from the same source root. The script verifies that the staged executable is a 64-bit Windows PE and checks for path collisions before writing the installer.

```sh
python3 tools/windows-mingw/build_installer.py \
    --stage "$PWD/stage" --source "$PWD" --version 4.5.3 \
    --output "$PWD/Velo-Terminal-4.5.3-Windows-x64-Setup.exe" \
    --makensis /usr/bin/makensis
```

Use the same file set when sharing the installer and its corresponding source. Unpack into an empty folder before building.
