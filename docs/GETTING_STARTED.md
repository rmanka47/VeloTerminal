# Build Velo Terminal

This archive contains the Velo source for Windows, Linux and macOS. Start by extracting it to a writable folder. The commands below use the copy inside that folder. The Linux x86-64 build was verified with Qt 6.8.3. A fresh profile reached sign-in, and offline checks passed for paper trading, chart rendering and live tables. Windows and macOS were not tested for this source handoff.

## Linux and macOS

From the directory where you extracted the ZIP, run the following in a terminal.

```sh
cd Velo-Terminal
bash setup.sh
```

The helper installs development dependencies using your platform's package manager, downloads Qt when needed and builds Velo. A package manager may request administrator access. To use your existing toolchain instead, follow the manual build below.

## Manual build

Use CMake 3.27 or newer, Ninja, a C++20 compiler, OpenSSL development files and Qt 6.8.x (the upstream build uses 6.8.3). The required Qt components include Widgets, Charts, PrintSupport, Network, Sql, Concurrent, Multimedia and LinguistTools. WebSockets enables streaming integrations. WebEngineWidgets and WebChannel enable embedded browser-based views. The desktop also uses Python 3.11 for its analytics. The first configure downloads open-source C++ dependencies.

From the extracted project folder, change into `fincept-qt`, the directory containing the CMake project. With Qt in a nonstandard location, set `QT_DIR` to the platform kit directory, for example `~/Qt/6.8.3/gcc_64` on Linux. The kit contains `lib/cmake/Qt6`.

### Linux

Use GCC 12.3+ or Clang 15+, Qt's SQLite driver and the development files for OpenGL, OpenSSL and zlib.

```sh
cd fincept-qt
cmake --preset linux-release
cmake --build --preset linux-release
./build/linux-release/VeloTerminal
```

### macOS

Use Xcode command-line tools with Apple Clang 15+ and the macOS Qt kit. The CMake preset targets macOS 13 or later.

```sh
cd fincept-qt
cmake --preset macos-release
cmake --build --preset macos-release
open build/macos-release/VeloTerminal.app
```

### Windows

Use the VS 2022 x64 Developer PowerShell with MSVC 19.40+ and the Qt MSVC x64 kit. Set `$env:QT_DIR` to your kit path if necessary.

```powershell
cd fincept-qt
cmake --preset win-release
cmake --build --preset win-release
.\build\win-release\VeloTerminal.exe
```

## First launch

Allow the app to complete its Python setup. Normal access uses a Fincept account and local PIN. Market feeds, hosted AI and live brokers have separate requirements. The Velo source is independent of Fincept's published installers. To update this fork, build a newer Velo source copy.

[Using Velo Terminal](USING_VELO.md) · [Project overview](../README.md)
