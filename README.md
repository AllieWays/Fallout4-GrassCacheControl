# AllieWays - Grass Cache Control (GCC)

> *Formerly Grass Cache Busters — clean-room offline `.gid` grass cache generator, xEdit scanner, and unified D3D11 F4SE 3-tier LOD grass renderer with FO4CS live lighting and 4-season routing for **Fallout 4** (`1.10.163` / `1.10.984` / `1.11.240` / VR).*

[![AllieWays](https://img.shields.io/badge/AllieWays-Modding%20Studio-7C5CFF)](https://github.com/AllieWays)
[![Release](https://img.shields.io/github/v/release/AllieWays/Fallout4-GrassCacheControl)](https://github.com/AllieWays/Fallout4-GrassCacheControl/releases)

## Why Offline?

| Method | Measured Coverage & Time | Game Launch? | Crash / Pip-Boy Risk | RAM |
|---|---:|---|---|---:|
| In-game generation (`bGenerateGrassDataFiles=1`) | **5 hr 42 min** for `2,086` files (~50% of Autumn) | Yes | High | 10–20+ GB |
| **Grass Cache Busters** (1 season, `1.0×`–`1.25×`) | **~11–26 min** for `4,100+` files | **No** | **Zero** | **~1 MB** |
| **Grass Cache Busters** (all 4 seasons, `1.25×` lush) | **1 hr 51 min** for `16,835` files / `1.66 GB` | **No** | **Zero** | **~1 MB** |

## Three Independent Modules

Download only what you need from [GitHub Releases](../../releases):

1. **`AllieWays-GrassCacheControl-F4SE-<tag>.zip`** — Optional F4SE plugin (`AllieWays_GrassCacheControl.dll` + `SeasonGrassCache.ini` + MCM config) for dynamic `Data\Grass\Winter|Spring|Summer|Autumn\` routing and clean-room outer-ring D3D11 rendering. Falls back cleanly to flat `Data\Grass\` when not using a seasons mod.
2. **`AllieWays-GrassCacheControl-Generator-<tag>.zip`** — Offline streaming `.gid` generator with:
   - **MO2 Plugin** (`plugins/grass_cache_generator.py` + `plugins/grass_cache_busters/offline_gen.py`): drop into `<MO2>\plugins\`, open **Tools → Grass Cache Busters**. Includes optional Seasons checkboxes, worldspace manifest picker, and a live **Density** slider (`0.50×`–`2.00×`).
   - **Standalone CLI** (`standalone/run_standalone.py` + `standalone/offline_gen.py`): for Vortex, Wrye Bash, or manual installs.
3. **`AllieWays-GrassCacheControl-xEditScanner-<tag>.zip`** — `Edit Scripts/WorldspacesWithGrass_FO4.pas` for generating a conflict-resolved `GrassWorldspaces-Manifest.json` from custom worldspace mods.

## Standalone Quick Start

```powershell
# Seasonal cache (e.g. Autumn only)
python run_standalone.py --data-dir "C:\Games\Fallout 4\Data" --out-root "C:\Games\Fallout 4\Data\Grass" --seasons Autumn

# Flat (no seasons mod) with higher density
python run_standalone.py --data-dir "C:\Games\Fallout 4\Data" --out-root "C:\Games\Fallout 4\Data\Grass" --flat --density-mult 1.25
```

## Building `AllieWays_GrassCacheControl.dll`

```powershell
$env:COMMONLIBF4RD_DIR = "path/to/commonlibf4rd-xmake"
xmake f -m release -a x64 -y
xmake build -y
```

On GitHub Actions, pushing a `v*` tag automatically checks out `AbbieDoobie/commonlibf4rd-xmake`, builds `AllieWays_GrassCacheControl.dll` from source, packages all 3 zip modules with `SHA256SUMS.txt`, and publishes a GitHub Release.

> **Upgrading from v2.0.1 / v2.1.0:** Remove the old `F4SE/Plugins/SeasonGrassCache.dll` before installing `AllieWays_GrassCacheControl.dll` so both plugins don't run simultaneously. Your existing `SeasonGrassCache.ini` and MCM settings are preserved.

## License

MIT — see [LICENSE](LICENSE).
