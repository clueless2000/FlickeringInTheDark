# Custom IR Patches — Quick Guide (Flickering in the Dark)

You can add your own laser-cut Cordura + SOLAS IR Velcro patches to **Flickering in the Dark** with **zero coding or compiling** — just drop `.png` (or `.bmp` / `.jpg`) images into a folder!

---

## 1. Where to Put Custom Patches

| Method | Folder Path | Survives Workshop Updates? |
| :--- | :--- | :---: |
| **Personal Drop-In *(Recommended)*** | `%LOCALAPPDATA%\KillHouseGames\DoorKickers2\dk2ml\realistic_helmet_ir\patches\` *(click **Settings folder** in Modloader Options → `patches`)* | **Yes** |
| **FitD Mod Folder** | `<FitD Mod Folder>\patches\` *(this folder)* | No (overwritten on update) |
| **Standalone Workshop Patch Pack** | `<Your Own Mod Folder>\fitd_patches\` *(auto-loaded whenever your mod is enabled!)* | **Yes** |

- FitD supports **26 built-in + up to 70 custom/addon patches (96 total)**.
- Files starting with `_` (such as `_template_384x224.png`) are automatically ignored.
- Filenames become in-game names (`_` and `-` become spaces):
  - `Korea_707th.png` → **`Korea 707th`**
  - `TF141-Skull.png` → **`TF141 Skull`**

---

## 2. Three Supported Patch Modes (Auto-Detected!)

| Mode | Files You Drop | Daylight Look | Night NVG Look |
| :--- | :--- | :--- | :--- |
| **A. Laser-Cut Stencil IR** | `MyUnit.png` *(B&W or transparent)* | Cordura fabric *(tinted by Body Color: Black / Tan / Ranger Green / MC Tan)* + warm-silver SOLAS cutout | Crisp white IR retro-reflection on white/opaque parts |
| **B. Full-Color + IR Mask** | `MyUnit.png` + `MyUnit_ir.png` | Exact full-color artwork *(e.g. Multicam fabric + dark honeycomb `SERE` letters)* with Cordura weave | **Only** the white areas in `MyUnit_ir.png` glow bright IR white! |
| **C. Full-Color Morale Patch** | `MyUnit.png` *(colored, no `_ir.png`)* | Exact full-color morale / unit crest / flag artwork | Dark non-reflective fabric *(no accidental IR glow)* |

- **Recommended resolution:** `384 × 224` px *(2× supersampled)* or `192 × 112` px *(native tile size, 3.5" × 2.0" / 89 × 51 mm)*.
  - Non-wide emblems (e.g. `256 × 256` square logos) are automatically centered with clean Cordura margins.
- **Companion IR mask naming:** Append `_ir` to the base filename (`SERE_MC.png` → `SERE_MC_ir.png`). Companion `*_ir.*` files are automatically hidden from the patch list and paired 1:1 with the color artwork!
- **Design tips for crisp in-game readability:**
  1. Leave at least **10–12 px** of border margin around the edges at `384 × 224` (`5–6 px` at `192 × 112`).
  2. Keep stencil lines and bridges at least **4–6 px** thick at `384 × 224` so they stay sharp from Door Kickers 2's top-down camera.
  3. For Mode B (`MyUnit.png` + `MyUnit_ir.png`), make sure both images share the exact same crop/aspect ratio so the IR mask aligns pixel-for-pixel!

---

## 3. Live In-Game Hot-Reload (No Game Restart Needed!)

1. Drop or edit your `.png` in the `patches\` folder while Door Kickers 2 is running.
2. Press **`[`** in-mission to open the **Live Editor** → pick a Helmet or Vest channel → open **`3D Module`** tab → click **`IR Patch`**.
3. Click **`Reload`** next to the patch selector — your updated PNG loads live onto the operator in under 50 ms!

---

## 4. Publishing a Standalone Steam Workshop IR Patch Pack

Other modders can publish **pure-asset IR Patch Packs** on Steam Workshop with **zero DLLs**:

```text
My_Custom_IR_Patch_Pack/
├── mod.xml
├── mod_image.jpg
└── fitd_patches/
    ├── GIGN_Emblem.png
    ├── JTF2_Flag.png
    └── Callsign_A1.png
```

Minimal `mod.xml`:

```xml
<Mod
    title="My Custom IR Patch Pack (for FitD)"
    description="Adds custom laser-cut IR Velcro patches to Flickering in the Dark. Enable alongside FitD — no DLLs required."
    image="mod_image.jpg"
    author="YourName"
    tags="Visual,Realism"
    gameVersion="116"
    version="1.0"
/>
```

Whenever a player enables both **Flickering in the Dark** and your pack in the DK2 Mods menu, FitD automatically scans `fitd_patches\` from `options.xml` and adds every patch to the in-game picker and Modloader Options.
