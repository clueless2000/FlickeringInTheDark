# Modding Guide: Laser-Cut IR Velcro Patches (Flickering in the Dark)

This guide explains how **artists, players, and C/GLSL modders** can create custom laser-cut Cordura + SOLAS IR Velcro patches for **Flickering in the Dark (FitD)** or reuse the IR patch subsystem in their own Door Kickers 2 (`dk2ml` v3) plugins.

> **한국어 요약:** 코딩 없이 `patches\` 또는 독립 워크샵 애드온 팩(`fitd_patches\`)에 흑백/투명 PNG만 넣으면 인게임에 자동 반영되며, Live Editor의 **`Reload`** 버튼으로 게임 재시작 없이 실시간 테스트할 수 있습니다. C/GLSL 모더는 [ir_patch_system.h](source/ir_patch_system.h)와 [helmet_modules_3d.h](source/helmet_modules_3d.h)를 그대로 참고/재사용할 수 있습니다.

---

## Part 1 — Creating Custom IR Patches (No Coding Required)

### 1.1 Supported Formats & Canvas Specs
- **Formats:** `.png` *(recommended)*, `.bmp`, `.jpg` / `.jpeg`
- **Physical patch dimensions:** `89 × 51 × 2.8 mm` *(real-world 3.5" × 2.0" tactical Velcro patch, aspect ratio `1.745 : 1`)*
- **Recommended resolution:** `384 × 224 px` *(2× supersampled)* or `192 × 112 px` *(native GPU tile size)*
  - Wide images (aspect ratio `1.35` to `2.25`) stretch cleanly to fill the patch face.
  - Square or tall emblems (e.g. `256 × 256` crest/skull) are automatically centered with black Cordura padding.
- **Template included:** Open `Realistic Helmet IR/patches/_template_384x224.png` in Photoshop, GIMP, Krita, or Paint.NET. Files prefixed with `_` are ignored by the loader.

### 1.2 Three Automatic Patch Modes (Stencil / Full-Color + `_ir` Mask / Morale)
FitD automatically detects which mode your image uses — no config or metadata files needed:

| Mode | Files | Daylight Appearance | Night NVG Appearance |
| :--- | :--- | :--- | :--- |
| **1. Stencil IR Patch** | `MyPatch.png` *(grayscale / B&W / transparent)* | Matte woven Cordura *(tinted by user's live Body Color: Black / Tan / Ranger Green / OD / Grey / MC Tan)* + subdued warm-silver SOLAS vinyl | Crisp white retro-reflective IR blaze on white/opaque parts |
| **2. Full-Color + IR Mask** | `MyPatch.png` + `MyPatch_ir.png` | Exact full-color artwork *(e.g. Multicam Cordura + dark navy honeycomb `SERE` letters)* with subtle woven fabric grain | **Only** white areas of `MyPatch_ir.png` blaze IR white; camo/fabric stays dark! |
| **3. Full-Color Morale Patch** | `MyPatch.png` *(colored, no `_ir` file)* | Exact full-color morale patch / colored flag / unit crest | Non-reflective dark fabric under NVG *(zero unwanted glow)* |

> **Tip:** Files ending in `_ir.png` / `_ir.bmp` / `_ir.jpg` are automatically recognized as companion masks and never show up as separate entries in the UI. Both white-on-black and transparent PNGs work for Stencil Mode and `_ir` masks!

### 1.3 Stencil Design Guidelines
1. **Outer Cordura lip:** Leave `10–12 px` dark margin on all 4 sides at `384 × 224` (`5–6 px` at `192 × 112`). FitD also enforces a clean 2 px stitched border at the outer edge.
2. **Minimum stroke thickness:** Keep stencil lines, stars, and letter bars at least `4–6 px` thick at `384 × 224` so they stay crisp from Door Kickers 2's tactical camera height.
3. **Stencil bridges:** Leave small dark Cordura bridges inside enclosed letters (`O`, `D`, `P`, `A`, `R`) to match authentic laser-cut nylon patches.
4. **File naming:** Filenames are converted to display names automatically (`_` and `-` become spaces):
   - `Korea_707th.png` → **`Korea 707th`**
   - `GIGN-Crest.png` → **`GIGN Crest`**
   - Saved configs store `patch_name` (not just numeric index), so adding or removing packs never scrambles existing operator presets.

### 1.4 Preview Tool (Optional)
Run the included Python tool (requires `Pillow`) to preview your PNG in **Daylight (Black / Coyote Tan / Ranger Green Cordura)** and **Night NVG** side-by-side before launching DK2:

```powershell
python tools/ir_patch_tool.py --preview path\to\MyPatch.png
```

### 1.5 Live In-Game Testing (Zero Restarts)
1. Copy your `.png` into `%LOCALAPPDATA%\KillHouseGames\DoorKickers2\dk2ml\realistic_helmet_ir\patches\` *(click **Settings folder** in Modloader → `patches`)*.
2. In-mission, press **`[`** to open the **Live Editor** → select any Helmet or Vest channel → **`3D Module`** tab → click **`IR Patch`**.
3. Click **`Reload`** next to the patch name to hot-reload your edited PNG live on the operator!

---

## Part 2 — Publishing Standalone Steam Workshop Patch Packs

You can distribute a **pure-asset Workshop mod** that adds new IR patches to FitD without shipping any `.dll` or C code:

```text
Your_Workshop_Mod/
├── mod.xml
├── mod_image.jpg
└── fitd_patches/
    ├── Unit_Alpha.png
    ├── Unit_Bravo.png
    └── Medic_Alt.png
```

### `mod.xml` Template (DK2 `gameVersion="116"`)
```xml
<Mod
    title="Custom Tactical IR Patch Pack (FitD Addon)"
    description="Adds custom laser-cut Cordura + SOLAS IR Velcro patches to Flickering in the Dark. Zero DLLs — just enable alongside FitD!"
    image="mod_image.jpg"
    author="YourName"
    tags="Visual,Realism"
    changeNotes="v1.0: Initial release."
    gameVersion="116"
    version="1.0"
/>
```

### Discovery Order & Capacity
At startup (and on **`Reload`**), `ir_patch_scan_all()` scans in this deterministic order, skipping duplicates by case-insensitive filename stem (capacity: **96 total patches** = 26 built-in + 70 custom/addon):
1. Built-in 26 patches (`source/ir_patch_atlas.h`)
2. `<FitD Mod Dir>\patches\*.png|*.bmp|*.jpg`
3. `<GetConfigDir()>\patches\*.png|*.bmp|*.jpg` *(persists across Workshop updates)*
4. `<Every Enabled Mod in options.xml>\fitd_patches\*.png|*.bmp|*.jpg` *(works in both Native & Sandbox AppData)*

---

## Part 3 — C99 / GLSL Architecture Reference (For `dk2ml` Modders)

If you want to integrate a similar 3D Velcro patch renderer into your own native `dk2ml` plugin, the IR patch pipeline is cleanly isolated in two headers:

### 3.1 Modular Files
| File | Responsibility |
| :--- | :--- |
| [source/ir_patch_system.h](source/ir_patch_system.h) | Self-contained C99 header: `IRPatchRegistry`, built-in RLE unpacker, zero-dependency Windows `gdiplus.dll` PNG/BMP/JPG decoder & bilinear resampler, multi-folder & `options.xml` Workshop addon scanner, and dynamic OpenGL `GL_RGBA` atlas uploader (`ir_patch_upload_atlas_gl`). |
| [source/ir_patch_atlas.h](source/ir_patch_atlas.h) | Auto-generated RLE-compressed 26-patch fallback atlas (`192 × 112` per tile). |
| [source/helmet_modules_3d.h](source/helmet_modules_3d.h) | `build_shell_ir_patch()` 3D mesh (`89 × 51 × 2.8 mm` hook-Velcro rim + Cordura top slab) and OpenGL 3.3 Core (`#version 140`) fragment shader branch (`model == 7 && vLocalMm.y > 2.35`). |

### 3.2 Local-Space Coordinate & UV Convention
- **Local patch axes (in millimeters):**
  - `X ∈ [-44.5, +44.5]` = Horizontal width (`89 mm`), `+X` = viewer's left on back plate (`+Y_spine`)
  - `Y ∈ [0.0, +2.8]` = Outward thickness (`0..1.1 mm` black hook-Velcro rim, `1.1..2.8 mm` Cordura/SOLAS laminate)
  - `Z ∈ [-25.5, +25.5]` = Vertical height (`51 mm`), `+Z` = up (`+X_spine`)
- **DK2 Skeleton Attachment Axes (`Bip001 Head` & `Bip001 Spine1`):**
  - `+X` = Up, `+Y` = Operator's Left, `-Z` = Forward (Chest), `+Z` = Back (Rear Plate)
  - For a **front chest patch** to stay right-side-up and left-to-right, rotate `Roll = 180°` around `axisZ` (flips outward normal `+Z → -Z` and horizontal axis `+Y → -Y` while keeping `+X` up).
- **Dual-Mode RGBA8 Atlas Encoding (`uPatchAtlas`):**
  - `A == 0` (**Stencil Mode**): `RGB = mask` (`0..1`), Cordura colored dynamically by `uBodyColor`, SOLAS vinyl at `vec3(0.42, 0.41, 0.36)`, `irMask = pTex.r`.
  - `A >= 128/255` (**Full-Color + Optional IR Mode**): `RGB = sRGB artwork` (converted via `pow(rgb, 2.2)`), `irMask = clamp((pTex.a - 128/255) / (127/255), 0.0, 1.0)`.
- **Dynamic Atlas Sampling Uniform (`uPatchInfo`):**
  - `uPatchInfo = vec4(patchIndex, atlasCols, atlasRows, totalPatchCount)`
  - `pu = clamp(0.5 - vLocalMm.x / 89.0, 0.004, 0.996)`
  - `pv = clamp(0.5 - vLocalMm.z / 51.0, 0.004, 0.996)`
  - `aUV = vec2((col + pu) / cols, (row + pv) / rows)`
- **Retro-Reflective SOLAS Material Equation:**
  - `retro = 0.52 + 0.48 * pow(max(dot(N, V), 0.0), 1.35)`
  - `emissive = mix(lightLin, vec3(1.0), 0.68) * (mask * coreMag * retro * 2.35)`
  - Pass 2 (2D additive strobe billboard) is explicitly skipped for `SHELL_IR_PATCH` so laser-cut details stay razor-sharp with zero circular glow blob.
- **OpenGL Texture Unit Safety:**
  - DK2's scene shader uses `inTex7` for the shadow map and `inTex0..5` for world materials. Bind `uPatchAtlas` on unit `6` (or `5` if shadow uses `6`), save `GL_TEXTURE_BINDING_2D` + `GL_ACTIVE_TEXTURE`, and restore both before returning from `RenderSceneSolid` post-hook.
