# Flickering in the Dark (Helmet IR + Dual Visible V-Lite Strobes) — v1.0

**Realistic, customizable helmet-mounted IR strobes and dual visible V-Lite beacons for Door Kickers 2.**  
Automatically scans loaded 3D helmet & Blue Vector skin/cover models (`.khm`) in memory to mount an authentic top-rear IR strobe plus 1 or 2 rear-side visible V-Lite lights—complete with 5 optical light shapes, independent per-light colors & patterns, dedicated IR/Visible hotkeys, multi-unit sync, and a live 3-channel in-mission editor.

## Features
- **3 Independent Light Channels (`IR Strobe` + `Visible #1` + `Visible #2`):**
  - **IR Strobe:** Top-rear helmet crown/Hel-Star 6 anchor, Gen-3 White Phosphor (`218, 246, 255`), True IR (NVG/night-only) by default.
  - **Visible #1 (Primary V-Lite):** Works day & night regardless of night maps; defaults to **Tactical Green** (`95, 255, 115`) steady V-Lite Bar hugging the helmet's rear flank.
  - **Visible #2 (Secondary V-Lite):** Independent second visible light on the opposite rear flank; defaults to **Tactical Blue** (`65, 165, 255`) single-blink V-Lite Bar so a single helmet can run distinct colors, shapes, and patterns simultaneously.
- **Automatic `.khm` Helmet & BV Skin 3D Analysis (1-Slot vs 2-Slot Auto Presets):**
  - Scans loaded `.khm` meshes once per session (cached in RAM) across vanilla helmets, Blue Vector multi-skin helmets, and layered scrim/tape/cover skins.
  - Automatically snaps V-Lite mounts onto the helmet's rear-lateral shell surface and detects side-rail obstructions (flashlights/cameras) to choose **2 symmetric V-Lites** when both flanks are clear or **1 clean V-Lite** on the unobstructed flank/rear shell.
  - Layered BV covers/scrims automatically bump anchor clearance outward so lights never bury inside helmet covers.
- **5 Analytical Optical Shapes (OpenGL 3.3 SDF Shader):**
  - `Round / Dome (Hel-Star)`, `V-Lite Bar (Straight)`, `Curved V-Lite (Arc)`, `Oval / Diffuser`, and `Dual-LED (Twin Diode)`—with helmet-tangent heading rotation plus adjustable aspect ratio and angle per channel.
- **Full Per-Channel Customization:**
  - Independent RGB color & presets, pattern (`Steady`, `Single Blink`, `Double-Pulse`, `Triple-Pulse`, `Irregular`), Hz, Duty, Afterglow, Multi-Unit Sync (`Independent`, `Synced All`, `Synced by Team Color`), Core/Glow/Flare intensity & size, and per-channel `.khm` 3D offset overrides.

## Controls & In-Game Settings
- **Dedicated IR On/Off Key:** `I` (customizable)
- **Dedicated Visible On/Off Key:** `O` (toggles Visible #1 & #2 independently of IR, customizable)
- **Selected Operator IR / Visible Toggle Keys:** Optional keybinds (customizable)
- **Live 3-Channel Editor Window:** Press **`[`** or click the **Strobe icon** in the in-mission **Esc menu** (customizable).

## Load Order & Compatibility
- Place **after** unit/helmet mods (e.g., Blue Vector) and **immediately after `NVG & Thermal Customizer`**.
- **100% Client-Side:** Safe for Co-op and Replays. Zero XML edits.
- **Requirement:** Door Kickers 2 Modloader (`dk2ml` 2.0.2+).

## Credits
- Built by **clueless2000** using **dk2ml** by **gabrweu**.
