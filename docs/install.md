# Installing OParametricEQ8

## Windows 10 / 11 (x64)

### With the installer

1. Run `OParametricEQ8-<version>-windows-x64-setup.exe`.
2. The installer is not code-signed, so SmartScreen may show "Windows protected your PC". Click
   **More info**, then **Run anyway**.
3. Choose **Install for all users** (needs administrator rights) or **Install for me only**.
4. Pick the formats (both by default):

   | Format | For all users | For you only |
   | --- | --- | --- |
   | CLAP | `C:\Program Files\Common Files\CLAP\OParametricEQ8.clap` | `%LOCALAPPDATA%\Programs\Common\CLAP\` |
   | VST3 | `C:\Program Files\Common Files\VST3\OParametricEQ8.vst3` | `%LOCALAPPDATA%\Programs\Common\VST3\` |

5. Rescan plug-ins in your DAW.

To uninstall, use **Settings > Apps**. The interface size is kept in
`%APPDATA%\OParametricEQ8`; delete that folder to forget it too.

Unattended: `setup.exe /VERYSILENT /SUPPRESSMSGBOXES`, with `/CURRENTUSER` for the current user only
and `/COMPONENTS="clap"` or `"vst3"` for one format.

### From the zip

Copy the `.clap` file and the `.vst3` folder to the folders in the table above.

## macOS 10.15 or later (Apple Silicon and Intel)

1. Open `OParametricEQ8-<version>-macos.pkg`. The package is not notarized by Apple, so a
   double-click says it cannot be opened. Either
   - **Control-click** it in Finder, choose **Open**, then **Open** again; or
   - double-click it once, close the warning, then click **Open Anyway** in
     **System Settings > Privacy & Security** (the way on macOS 15).
2. Follow the installer; **Customize** picks the formats:

   | Format | Installed to |
   | --- | --- |
   | CLAP | `/Library/Audio/Plug-Ins/CLAP/OParametricEQ8.clap` |
   | VST3 | `/Library/Audio/Plug-Ins/VST3/OParametricEQ8.vst3` |
   | Audio Unit (Logic Pro, GarageBand) | `/Library/Audio/Plug-Ins/Components/OParametricEQ8.component` |

3. Rescan plug-ins in your DAW. If Logic Pro does not show it, run
   `killall -9 AudioComponentRegistrar` in Terminal and start Logic again.

A copy that came another way than the installer may be quarantined:

```sh
xattr -dr com.apple.quarantine "/Library/Audio/Plug-Ins/CLAP/OParametricEQ8.clap"
```

To uninstall, delete the three items from the table.
