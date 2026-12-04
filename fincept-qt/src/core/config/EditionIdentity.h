#pragma once
// CMake passes these identifiers to the application and packaging.
// Standalone tests use the following defaults.

#ifndef FINCEPT_EDITION_ID
#    define FINCEPT_EDITION_ID "velo"
#endif
#ifndef FINCEPT_EDITION_DATA_DIR_NAME
#    define FINCEPT_EDITION_DATA_DIR_NAME "com.velo.Terminal"
#endif
#ifndef FINCEPT_EDITION_SETTINGS_ORG
#    define FINCEPT_EDITION_SETTINGS_ORG "Velo"
#endif
#ifndef FINCEPT_EDITION_SETTINGS_APP
#    define FINCEPT_EDITION_SETTINGS_APP "VeloTerminal"
#endif
#ifndef FINCEPT_EDITION_DESKTOP_ID
#    define FINCEPT_EDITION_DESKTOP_ID "velo-terminal"
#endif
#ifndef FINCEPT_EDITION_FLATPAK_ID
#    define FINCEPT_EDITION_FLATPAK_ID "com.velo.Terminal"
#endif
#ifndef FINCEPT_EDITION_BUNDLE_ID
#    define FINCEPT_EDITION_BUNDLE_ID "com.velo.Terminal"
#endif
#ifndef FINCEPT_EDITION_LINUX_PACKAGE
#    define FINCEPT_EDITION_LINUX_PACKAGE "velo-terminal"
#endif
#ifndef FINCEPT_EDITION_LINUX_PREFIX
#    define FINCEPT_EDITION_LINUX_PREFIX "/opt/velo-terminal"
#endif
#ifndef FINCEPT_EDITION_TEMP_PREFIX
#    define FINCEPT_EDITION_TEMP_PREFIX "velo-terminal"
#endif
#ifndef FINCEPT_EDITION_MCP_SERVER_NAME
#    define FINCEPT_EDITION_MCP_SERVER_NAME "velo_terminal"
#endif

namespace fincept::edition {

/// Short edition id ("velo"). Also names the edition's own database lineage.
inline constexpr char kId[] = FINCEPT_EDITION_ID;

/// Folder name of the per-user data root under the platform data location
/// (%LOCALAPPDATA%, ~/Library/Application Support, ~/.local/share).
inline constexpr char kDataDirName[] = FINCEPT_EDITION_DATA_DIR_NAME;

/// QCoreApplication organization / application name. They key every QSettings
/// store (HKCU\Software\<org>\<app>, ~/.config/<org>/<app>.conf,
/// ~/Library/Preferences/com.<org>.<app>.plist), the QStandardPaths App* / Cache
/// locations, and the X11 WM_CLASS class. The organization is not "Fincept": the
/// private build's uninstaller deletes HKCU\Software\Fincept and ~/.cache/Fincept
/// recursively.
inline constexpr char kSettingsOrganization[] = FINCEPT_EDITION_SETTINGS_ORG;
inline constexpr char kSettingsApplication[] = FINCEPT_EDITION_SETTINGS_APP;

/// Prefix of the single-instance key ("<prefix>-<profile>"; InstanceLock hashes it
/// into the local-socket / named-pipe name).
inline constexpr char kInstanceKeyPrefix[] = FINCEPT_EDITION_SETTINGS_APP;

/// Desktop-entry id of the AppImage / .deb / .rpm / IFW installs (Wayland app_id,
/// icon name, <id>.desktop). The Flatpak keeps its published app id.
inline constexpr char kDesktopFileName[] = FINCEPT_EDITION_DESKTOP_ID;
inline constexpr char kFlatpakAppId[] = FINCEPT_EDITION_FLATPAK_ID;

/// macOS CFBundleIdentifier, AppStream id and installer id.
inline constexpr char kBundleId[] = FINCEPT_EDITION_BUNDLE_ID;

/// .deb / .rpm package name, its install prefix (<prefix>/bin/VeloTerminal)
/// and the launcher it puts on PATH (/usr/bin/<package name>). The private build's
/// packages are "fincept-terminal" in /opt/fincept-terminal: with one shared
/// package name dpkg / rpm treated installing either edition as an upgrade or
/// downgrade of the other, and removed one to install the other.
inline constexpr char kLinuxPackageName[] = FINCEPT_EDITION_LINUX_PACKAGE;
inline constexpr char kLinuxInstallPrefix[] = FINCEPT_EDITION_LINUX_PREFIX;

/// Prefix of every name this edition puts in a folder or namespace shared with
/// other programs: the single-instance socket / named pipe, the boot log in the
/// temp folder (EditionNames.h).
inline constexpr char kTempPrefix[] = FINCEPT_EDITION_TEMP_PREFIX;

/// Name of this edition's MCP server entry in the MCP client configs it writes
/// (Claude, Codex, Gemini, ...). The two editions' entries must never share a
/// key: writing one would replace (and removing one would delete) the other's.
inline constexpr char kMcpServerName[] = FINCEPT_EDITION_MCP_SERVER_NAME;

// ── Names shared with the private build (read-only, for adoption) ────────────
inline constexpr char kLegacyDataDirName[] = "com.fincept.terminal";
inline constexpr char kLegacySettingsOrganization[] = "Fincept";
inline constexpr char kLegacySettingsApplication[] = "FinceptTerminal";
inline constexpr char kLegacyInstanceKeyPrefix[] = "FinceptTerminal";
inline constexpr char kLegacyInstanceSocketPrefix[] = "fincept-";
inline constexpr char kLegacyLinuxPackageName[] = "fincept-terminal";
inline constexpr char kLegacyLinuxInstallPrefix[] = "/opt/fincept-terminal";

/// Paths, relative to a data root, that only the private build writes (checked
/// against its source; none occurs in this tree). A folder holding any of them
/// is, or was, the private build's: this edition never adopts it
/// (app/EditionRootDecision.h) and never accepts it as VELO_DATA_DIR
/// (AppPaths::root_override()). graphics.json is written at the root on every
/// start of the private build, before its QApplication.
inline constexpr const char* kPrivateBuildFingerprints[] = {
    "graphics.json",
    "test-settings",
    "data/.fincept_notebooks_seeded_v2",
    "data/algo.db",
    "data/fincept-mcp",
    "data/harness",
    "data/settings_cache.json",
    "data/settings_sync_meta.json",
    "data/chat_archive",
};

} // namespace fincept::edition
