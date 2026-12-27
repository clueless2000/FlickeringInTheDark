# Flickering in the Dark (Helmet IR Strobes) — v1.0

**Realistic, customizable helmet-mounted IR strobes for Door Kickers 2.**  
Automatically scans loaded 3D helmet models (`.khm`) in memory (vanilla, Blue Vector, and other workshop helmet mods) and mounts a realistic glowing IR strobe right on top—complete with authentic Hel-Star 6 & MS2000 blink patterns, NVG-only "True IR" mode, multi-unit sync, and a live in-mission editor.

## Features
- **Automatic 3D Helmet Scanning:** Scans loaded `.khm` helmet models once per session (cached in memory) to place the IR light directly on modeled helmet strobes or the top-rear helmet crown. Automatically ignores chin straps, headsets, NVG tubes, and patches, and handles multi-skin helmet packs without offset drift.
- **Authentic Tactical Strobe Patterns:** Steady, Single Blink (MS2000), Double-Pulse (Hel-Star 6), Triple-Pulse, and Irregular Flicker—with adjustable flash speed (Hz), flash length, and NVG phosphor afterglow.
- **Multi-Unit Flicker Sync:** Independent (Desynced), Synced (All Units), or Synced by Team Color.
- **True IR (NVG-Aware) or Visible Mode:** Invisible in daylight and active on night maps under NVG by default; toggleable for visible-spectrum strobes on day maps.
- **Full Visual Customization:** RGB color presets (Gen-3 White Phosphor, P43 Green, Amber, Red, Blue), Core Flare Intensity, Outer Glow Intensity, Starburst Lens Flare, Core Size, Glow Radius, and Master Brightness.
- **Live 3D Offset & Per-Helmet Overrides:** Fine-tune placement `(Up/Down, Left/Right, Forward/Back)` live in-mission and bake custom offsets per `.khm` helmet model.
- **Smart Opt-In Filters:** Friendly Only, Require Helmet Equipped, Disable on Downed/Dead, Hide in Fog of War, and optional 3D Wall/Roof Occlusion.

## Controls & In-Game Settings
- **Global IR On/Off:** `I` (customizable)
- **Selected Operator IR Toggle:** Optional keybind (customizable)
- **Live Editor Window:** Click the **Strobe icon** in the in-mission **Esc menu** (or bind a custom hotkey).

## Load Order & Compatibility
- Place **after** unit/helmet mods (e.g., Blue Vector) and **immediately after `NVG & Thermal Customizer`**.
- **100% Client-Side:** Safe for Co-op and Replays. Zero XML edits.
- **Requirement:** Door Kickers 2 Modloader (`dk2ml` 2.0.2+).

## Credits
- Built by **clueless2000** using **dk2ml** by **gabrweu**.
