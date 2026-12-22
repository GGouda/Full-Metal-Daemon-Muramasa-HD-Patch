<p align="center">
  <img src="showcase_assets/cover_banner.webp" alt="Full Metal Daemon Muramasa HD Patch" width="100%">
</p>

# Full Metal Daemon Muramasa: HD Patch

Play Nitroplus's visual novel **Full Metal Daemon Muramasa** (*Soukou Akki Muramasa* / 装甲悪鬼村正 — JAST USA English PC v1.00–v1.04 and GOG) in sharp **1440p HD** (`2560x1440`). This HD remaster patch replaces the original `1024x576` artwork, cutscenes, and UI text with high-definition versions and includes a 4 GiB LAA crash fix for Windows 10/11.

> [!NOTE]
> **GOG version:** Install the official 18+ restoration patch first so `cg.npk` matches before running this installer.
> Upscale model: `4x DAT2 + SD V1b34 Strong`

## Before and After

<p align="center">
  <a href="https://ggouda.github.io/Full-Metal-Daemon-Muramasa-HD-Patch/">
    <img src="https://img.shields.io/badge/OPEN_INTERACTIVE_HD_SLIDER_%26_ZOOM_COMPARISON-DC2626?style=for-the-badge&logo=githubpages&logoColor=white" alt="Open Interactive HD Slider & Zoom Comparison" height="42">
  </a>
</p>

> [!TIP]
> Click the red button above **or click any comparison image below** to open the [interactive HD comparison page](https://ggouda.github.io/Full-Metal-Daemon-Muramasa-HD-Patch/) with a draggable split slider, **Ctrl+scroll / pinch / 1x–4x zoom**, and the **live Opening Movie comparison**.

### Tsurugi Armor CG

<a href="https://ggouda.github.io/Full-Metal-Daemon-Muramasa-HD-Patch/#01_armor"><img src="showcase_assets/01_armor_compare.webp" alt="Tsurugi Armor CG comparison" width="100%"></a>

### Overcast Park & Lake

<a href="https://ggouda.github.io/Full-Metal-Daemon-Muramasa-HD-Patch/#02_park"><img src="showcase_assets/02_park_compare.webp" alt="Overcast Park and Lake comparison" width="100%"></a>

### Professor's Study

<a href="https://ggouda.github.io/Full-Metal-Daemon-Muramasa-HD-Patch/#03_study"><img src="showcase_assets/03_study_compare.webp" alt="Professor's Study comparison" width="100%"></a>

### Event CG

<a href="https://ggouda.github.io/Full-Metal-Daemon-Muramasa-HD-Patch/#04_evcg"><img src="showcase_assets/04_evcg_compare.webp" alt="Event CG comparison" width="100%"></a>

### In-Game Menu

<a href="https://ggouda.github.io/Full-Metal-Daemon-Muramasa-HD-Patch/#05_ui"><img src="showcase_assets/05_ui_compare.webp" alt="In-Game Menu comparison" width="100%"></a>

### HD Font & Text

<a href="https://ggouda.github.io/Full-Metal-Daemon-Muramasa-HD-Patch/#06_text"><img src="showcase_assets/06_text_compare.webp" alt="HD Font and Text comparison" width="100%"></a>

## What You Get

- **HD Artwork (2560x1440):** 5,460 backgrounds, Event CGs, character sprites, effects, and menus upscaled to 1440p HD.
- **HD Cutscenes:** 78 in-game videos upscaled to HD.
- **Sharp HD Text & UI:** High-resolution dialogue fonts, title logo, and opening poem graphics.
- **Extra Launcher Options:** Pick 2560x1440 Borderless, toggle HD assets, or skip the intro from the standard game launcher.
- **Windows 10/11 Crash Fixes:** Expands memory limits to 4 GiB (Large Address Aware) and keeps a backup of your original `muramasa_en.exe` / `muramasa_en_GOG.exe`.

## How to Install

1. Download **`Install_Muramasa_HD_Patch.exe`** from [Latest Releases](https://github.com/GGouda/Full-Metal-Daemon-Muramasa-HD-Patch/releases/latest) and run it.
2. Confirm your auto-detected Muramasa game folder (or click **Browse...** to select the folder containing `muramasa_en.exe` or `muramasa_en_GOG.exe`) and click **Install / Update Patch**.

The installer downloads the HD asset packs one at a time (~8.06 GiB total, with automatic HTTP Range resume on disconnects), verifies every pack's SHA-256 checksum, extracts it, and deletes each temporary zip before starting the next. Launch `muramasa_en.exe` (or `muramasa_en_GOG.exe`) to play.

### Updating, Repairing, or Uninstalling

- **Update:** Run the latest `Install_Muramasa_HD_Patch.exe` on the same game folder. It skips unchanged asset packs and only downloads updated core files (typically < 1 MiB for DLL fixes) while preserving your `muramasa_2k.ini` settings.
- **Verify / Repair:** Click **Verify / Repair** to re-check pack hashes and re-fetch any missing or damaged packs.
- **Offline Packs:** If you already downloaded the `.zip` packs manually from `assets-v1.0`, place them in a `packs/` folder next to `Install_Muramasa_HD_Patch.exe` and the installer will verify and extract them offline.
- **Uninstall:** Open `Install_Muramasa_HD_Patch.exe`, select your game folder, and click **Uninstall Patch**. This restores your original `muramasa_en.exe` / `muramasa_en_GOG.exe` and removes all patch files without touching your saves.

## Known Issues & Troubleshooting

- **Windows Defender / SmartScreen false positive (`Wacatac.B!ml`):** `Install_Muramasa_HD_Patch.exe` is an unsigned indie binary, which can trigger heuristic ML warnings. The complete installer source code and build script are open for inspection in [`installer_src/`](installer_src/) (and built with CI provenance in GitHub Actions). You can verify the `.exe` SHA-256 against the checksum posted on each GitHub Release, or compile it yourself with `.\installer_src\build.ps1`.
- **GOG 18+ restoration patch required:** On the GOG release (`muramasa_en_GOG.exe`), apply the official 18+ restoration patch first so `cg.npk` matches the uncensored archive (`1,480,008,048` bytes). The installer checks this before modifying your game folder.
- **Non-Latin / Unicode game folder paths (Fixed in v1.0.3):** Earlier versions showed a black screen when installed under Cyrillic, Japanese, Chinese, Arabic, or other non-ASCII paths. `v1.0.3` fixes this in `d3d11.dll` using UTF-16 path resolution (`GetShortPathNameW` with UTF-16 working-directory fallback).
- **Save files are safe:** Muramasa stores saves separately in your Windows user profile; installing, updating, repairing, or uninstalling this patch never modifies or deletes your save data.
- **Disk space required:** Keep at least **11 GiB free** on the game's drive for a fresh install (~8.1 GiB extracted assets + ~1.9 GiB peak temporary space for the largest single pack while downloading).
- **Diagnostic log (`patch2k.log`):** Generated inside your game folder on launch, starting with the patch version banner (`=== Muramasa HD Patch v1.0.4 (d3d11) attached ===`). Click **Open / Copy Log** in the installer if you need to attach it to a bug report.
- **Configuration (`muramasa_2k.ini`):** Toggle `Enable2KAssets`, `CrispFonts`, `SharpFiltering`, `Borderless2K`, and `SkipIntro` directly in the installer GUI (saved immediately when the patch is already installed) or by editing `muramasa_2k.ini` in the game folder. Custom keys are preserved across updates.
- **Manual uninstall:** If you ever need to remove the patch manually without the installer, delete `d3d11.dll`, `muramasa_2k.ini`, `muramasa_2k.manifest`, `muramasa_videos.manifest`, `patch2k.log`, `.installed_packs.txt`, and the `hd_assets/` folder, then rename `muramasa_en_stock_backup.exe` (or `muramasa_en_GOG_stock_backup.exe`) back to `muramasa_en.exe` (`muramasa_en_GOG.exe`).
- **Command-line flags (automation / scripting):**
  - `--target "<game_dir>"` — pre-select or target a specific game directory
  - `--silent` — run headless without GUI dialogs
  - `--verify` — verify/repair missing or outdated packs (with `--silent`)
  - `--uninstall` — uninstall the patch and restore stock `.exe`
  - `--no-skip-intro` — set `SkipIntro=0` during silent install
  - `MURAMASA_MANIFEST_URL` (env var) — override the remote `release_manifest.json` URL

## FAQ & Compatibility

- **Which PC versions of Full Metal Daemon Muramasa are supported?**
  Works with both the **JAST USA** English PC release (v1.00–v1.04) and the **GOG** release (after applying the 18+ restoration patch).
- **Does this work on 1080p monitors as well as 1440p/4K?**
  Yes. The native 2560x1440 HD assets downscale cleanly on 1080p displays and look dramatically sharper than the stock 1024x576 visuals on any screen.
- **Does this fix random crashes on Windows 10 and Windows 11?**
  Yes. The patch enables 4 GiB Large Address Aware (LAA) memory support on the executable to prevent out-of-memory crashes while keeping a backup of your original `.exe`.

## License

Original code, installer source, build scripts, and web showcase files are licensed under the [MIT License](LICENSE). All original game assets and trademarks remain the property of Nitroplus and JAST USA.
