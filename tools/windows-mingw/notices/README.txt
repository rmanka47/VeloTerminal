Velo Terminal for Windows
Licenses, notices and corresponding source

Velo Terminal is an independent modification of Fincept Terminal, copyright Fincept Corporation and its contributors. The application is distributed under the GNU Affero General Public License version 3 or later. A matching source archive and the instructions for building and installing the modified application accompany the installer download. The application license is in Application/AGPL-3.0.txt.

Qt and the Qt source modules

This build uses the open-source Qt 6.8.3 Windows x86-64 MinGW kit. Qt Charts is licensed under GPL-3.0-only. The Qt Base libraries, Qt Multimedia and the other Qt modules have the open-source licenses recorded in the SBOM for each component. Section 13 of the GNU AGPLv3 and section 13 of the GNU GPLv3 permit linking code governed by the two licenses. The copyright and license notices, including notices for third-party code bundled into Qt, are under Qt/. See Qt/SOURCES.txt for exact versioned source archives. The Qt DLLs can be replaced with binary-compatible builds.

FFmpeg

Qt's media backend uses the FFmpeg n7.1 shared libraries under the GNU Lesser General Public License version 2.1 or later. The Qt-supplied Windows build configuration is in FFmpeg/ffmpeg_config_options.txt and FFmpeg/install-ffmpeg.ps1. FFmpeg/LICENSE.md describes upstream copyright terms and optional configurations.
https://github.com/FFmpeg/FFmpeg/archive/refs/tags/n7.1.tar.gz

Libraries from the application source build

The following links identify the CMake dependency commits used for this build. License texts are in Libraries/. The application source includes the build configuration used to link these components and the Qt-derived QZip source in fincept-qt/third_party/qzip.

QXlsx (MIT).
https://github.com/QtExcel/QXlsx/archive/3192b808a283f8eb18c97b9a087bf085054e9bb0.tar.gz

MD4C (MIT).
https://github.com/mity/md4c/archive/729e6b8b320caa96328968ab27d7db2235e4fb47.tar.gz

QGeoView (LGPL-3.0-or-later), copyright Andrey Yaroshenko and contributors.
https://github.com/AmonRaNet/QGeoView/archive/4b2c52c80940e1073c259ded1a57df83036ba1c9.tar.gz

Qt Advanced Docking System (LGPL-2.1-or-later), copyright Uwe Kindler and contributors. Use the application source and CMake dependency selection to rebuild and relink against a modified version.
https://github.com/githubuser0xFFFF/Qt-Advanced-Docking-System/archive/87cffe5d40307c61141c88b88c10c5e7d181d880.tar.gz

Ed25519 (zlib license), copyright Orson Peters.
https://github.com/orlp/ed25519/archive/b1f19fab4aebe607805620d25a5e42566ce46a0e.tar.gz

OpenSSL 3.6.5 (Apache-2.0), copyright The OpenSSL Project Authors. The accompanying OpenSSL DLLs are the MSYS2 UCRT64 package 3.6.5-1. The exact package build recipe and license are in Libraries/.
https://www.openssl.org/source/openssl-3.6.5.tar.gz
https://github.com/msys2/MINGW-packages/tree/ea8fd74f46dcd41e996349621ca42a8a94f31548/mingw-w64-openssl

Compiler runtimes

The GCC runtime libraries use GPLv3 with the GCC Runtime Library Exception. Its terms are in Runtime/GCC-copyright-and-exceptions.txt. MinGW-w64 and winpthreads notices are in Runtime/MinGW-w64-copyright.txt. See Runtime/SOURCES.txt for the versions and sources of the shipped runtime DLLs.

Application resources

JetBrains Mono is distributed under the SIL Open Font License 1.1. VADER includes its own license. The QuantConnect LEAN strategies carry Apache-2.0 notices and an upstream commit and file list. Their original notices are in Resources/.

KLineChart v9.8.10 is copyright 2019 lihu and licensed under Apache-2.0. The license text is in Common/Apache-2.0.txt.
https://github.com/klinecharts/KLineChart/tree/v9.8.10

The Solana wallet JavaScript bundle is @solana/web3.js 1.95.8. Resources/Solana/ contains its license and the licenses of the JavaScript packages identified in that bundle's matching source map. Exact versioned package archives are listed in Resources/Solana/PACKAGES.txt.

Installer

The installer uses NSIS 3.11 from Debian package 3.11-1. The NSIS license, compression-library notices and exceptions are in Installer/NSIS-copyright.txt.
https://deb.debian.org/debian/pool/main/n/nsis/nsis_3.11.orig.tar.gz
https://deb.debian.org/debian/pool/main/n/nsis/nsis_3.11-1.debian.tar.xz
