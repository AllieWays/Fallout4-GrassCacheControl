# Changelog

All notable changes to **AllieWays - Grass Cache Control (GCC)** will be documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [2.2.1] - 2026-12-29
### Changed
- **Standardized output naming under `AllieWays`:**
  - F4SE DLL renamed from `SeasonGrassCache.dll` to **`AllieWays_GrassCacheControl.dll`** (`WIO_PLUGIN_VERSION` author set to `AllieWays`, version `2.2.1`).
  - Release archives renamed to:
    - `AllieWays-GrassCacheControl-F4SE-v2.2.1.zip`
    - `AllieWays-GrassCacheControl-Generator-v2.2.1.zip`
    - `AllieWays-GrassCacheControl-xEditScanner-v2.2.1.zip`
- **Upgrade note:** Remove `Data/F4SE/Plugins/SeasonGrassCache.dll` when upgrading from `v2.0.1` / `v2.1.0`. Existing `SeasonGrassCache.ini` and `MCM/Config/SeasonGrassCache/` paths remain unchanged so current user settings carry over seamlessly.

## [2.2.0] - 2026-12-29
### Added
- Rebranded project & repository from *Grass Cache Busters* to **`AllieWays - Grass Cache Control (GCC)`** (`AllieWays/Fallout4-GrassCacheControl`).
- BC5/DDS `*_n.dds` normal-map relief lighting for Tier-0 near grass.
- NIF vertex normal/color parsing, `NiAlphaProperty` `alphaTestRef`, and `VF_TANGENT` TBN support.
- Tier-2 ambient sky-light blending and live FO4CS weather/fog curve integration.
- Dirty-cached GPU instance buffers (`BuildDrawSnapshot` + resident `instanceVB`) with closest-first cell sorting and early exit at `maxInstances`.
- One-shot post-exit RT transition trace and `rt10Exit` telemetry in heartbeat logs.

### Fixed
- **Post-water `rt0=10` exit draw:** Waits for the `sawRt10RO_` forward-transparent pass to finish before drawing on the final `rt0=10` exit so water cannot overwrite grass and eliminates `rt0=10` strobing.
- **Depth/viewport:** Unconditionally enforces world `z=0.01..1.00` viewport on hardware-depth passes (never inherits 1st-person `z=0.00..0.01`).
- **Lighting & fog:** Calibrated daytime grass brightness (luminance-preserving Reinhard shoulder), attenuated unshadowed direct sun during dusk/dawn on FO4CS `b5`, pulled morning haze fog curve closer (`2800/12000 → 450/4200`), and lifted clear `liveFogCol` floor to `0.80`.
- **UV sampling:** Switched grass `colorSampler_` to `WRAP` to match vanilla NIF UV range (`-0.30..1.46`).
- **Menus & VATS:** Kept grass visible behind Pause/Pip-Boy/menu mode, guarded exit fallback during VATS while keeping outdoor VATS grass, and skipped `LockpickingMenu`.
- **Offline generator:** Fixed Creation Engine CW Z-rotation sign in exclusion boxes, added `ACTI` bounds with volume/zone/sound filters, and bumped `object-margin` `8 → 28`.

## [2.1.0] - Previous release
- Earlier unified D3D11 grass renderer, MO2 plugin, and standalone CLI baseline.

## [2.0.1] - Previous Nexus release
- Published as *Grass Cache Busters* (`SeasonGrassCache.dll`).
