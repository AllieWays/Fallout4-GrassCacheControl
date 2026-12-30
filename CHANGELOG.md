# Changelog

All notable changes to **AllieWays - Grass Cache Control (GCC)** will be documented in this file, grouped by **release asset** for direct copy-paste to Nexus Mods uploads.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

---

## [2.2.1] - 2026-12-29

### `AllieWays-GrassCacheControl-F4SE-v2.2.1.zip`
- **Renamed DLL:** `SeasonGrassCache.dll` → **`AllieWays_GrassCacheControl.dll`** (`WIO_PLUGIN_VERSION` author `AllieWays`, version `2.2.1`).
- **Upgrade note:** Remove `Data/F4SE/Plugins/SeasonGrassCache.dll` before installing so both plugins don't run simultaneously. Existing `SeasonGrassCache.ini` and `MCM/Config/SeasonGrassCache/` paths remain unchanged so settings carry over.
- Includes all `v2.2.0` D3D11 renderer, depth/viewport, normal-map, UV, fog, menu/VATS, and performance updates below.

### `AllieWays-GrassCacheControl-Generator-v2.2.1.zip`
- **Renamed release archive** from `GrassCacheBusters-Generator-*.zip` to `AllieWays-GrassCacheControl-Generator-v2.2.1.zip`.
- Updated `README.md` branding to **AllieWays - Grass Cache Control (GCC)**.
- Includes all `v2.2.0` generator fixes below (Creation Engine CW Z-rotation sign, `ACTI` filters, `object-margin 8 → 28`).

### `AllieWays-GrassCacheControl-xEditScanner-v2.2.1.zip`
- **Renamed release archive** from `GrassCacheBusters-xEditScanner-*.zip` to `AllieWays-GrassCacheControl-xEditScanner-v2.2.1.zip`.
- No script logic changes from `v2.2.0` (`WorldspacesWithGrass_FO4.pas`).

---

## [2.2.0] - 2026-12-29

### `AllieWays-GrassCacheControl-F4SE` *(built as `SeasonGrassCache-F4SE-v2.2.0.zip`)*
#### Added
- BC5/DDS `*_n.dds` normal-map relief lighting for Tier-0 near grass.
- NIF vertex normal/color parsing, `NiAlphaProperty` `alphaTestRef`, and `VF_TANGENT` TBN support.
- Tier-2 ambient sky-light blending and live FO4CS weather/fog curve integration.
- Dirty-cached GPU instance buffers (`BuildDrawSnapshot` + resident `instanceVB`) with closest-first cell sorting and early exit at `maxInstances`.
- One-shot post-exit RT transition trace and `rt10Exit` telemetry in heartbeat logs.

#### Fixed
- **Post-water `rt0=10` exit draw:** Waits for the `sawRt10RO_` forward-transparent pass to finish before drawing on the final `rt0=10` exit so water cannot overwrite grass and eliminates `rt0=10` strobing.
- **Depth/viewport:** Unconditionally enforces world `z=0.01..1.00` viewport on hardware-depth passes (never inherits 1st-person `z=0.00..0.01`).
- **Lighting & fog:** Calibrated daytime grass brightness (luminance-preserving Reinhard shoulder), attenuated unshadowed direct sun during dusk/dawn on FO4CS `b5`, pulled morning haze fog curve closer (`2800/12000 → 450/4200`), and lifted clear `liveFogCol` floor to `0.80`.
- **UV sampling:** Switched grass `colorSampler_` to `WRAP` to match vanilla NIF UV range (`-0.30..1.46`).
- **Menus & VATS:** Kept grass visible behind Pause/Pip-Boy/menu mode, guarded exit fallback during VATS while keeping outdoor VATS grass, and skipped `LockpickingMenu`.

### `AllieWays-GrassCacheControl-Generator` *(built as `GrassCacheBusters-Generator-v2.2.0.zip`)*
#### Fixed
- Fixed Creation Engine CW Z-rotation sign in exclusion boxes.
- Added `ACTI` bounds with volume/zone/sound filters.
- Bumped `object-margin` `8 → 28`.

### `AllieWays-GrassCacheControl-xEditScanner` *(built as `GrassCacheBusters-xEditScanner-v2.2.0.zip`)*
- No script changes; rebranded repository to **`AllieWays/Fallout4-GrassCacheControl`**.

---

## [2.1.0] - Previous release
- Earlier unified D3D11 grass renderer, MO2 plugin, and standalone CLI baseline.

## [2.0.1] - Previous Nexus release
- Published as *Grass Cache Busters* (`SeasonGrassCache.dll`).
