# Removing Velo Terminal

Close the application before uninstalling it. On macOS and Linux, run the local script from the source package to see which files it found.

```sh
bash fincept-qt/packaging/uninstall/uninstall.sh --dry-run
```

On Windows, run the bundled script from the source directory.

```powershell
.\fincept-qt\packaging\uninstall\uninstall.cmd -DryRun
```

| Linux and macOS | Windows | Effect |
|---|---|---|
| `--dry-run` | `-DryRun` | Display the removal plan. |
| `--keep-data` | `-KeepData` | Remove the application and keep the profiles. |
| `--data-only` | `-DataOnly` | Remove profiles and settings for this installation. |
| `--data-dir DIR` | `-DataDir DIR` | Include a custom Velo data directory. |
| `--shared-caches` | `-SharedCaches` | Also clear caches used by other Python applications. |

The default data folder is `com.velo.Terminal` under the platform’s application data directory. Velo uses the `Velo/VeloTerminal` settings store. A custom root supplied with `VELO_DATA_DIR` is also considered. Without the dry-run option, the scripts show the removal plan and ask for confirmation. Files in a developer’s source checkout can be removed separately.
