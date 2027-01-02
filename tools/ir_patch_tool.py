#!/usr/bin/env python3
"""
ir_patch_tool.py — Modder Utility for Flickering in the Dark (FitD) IR Patches

Usage:
  1. Generate blank 384x224 Photoshop/GIMP template:
       python tools/ir_patch_tool.py --template

  2. Preview any custom PNG patch in Daylight (Black / Coyote Tan / Ranger Green) + Night NVG:
       python tools/ir_patch_tool.py --preview MyPatch.png

Requires: Pillow (`pip install pillow`)
"""

import argparse
import math
import os
import sys

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:
    print("ERROR: Pillow is required. Install with: pip install pillow")
    sys.exit(1)

TILE_W = 192
TILE_H = 112
TMPL_W = 384
TMPL_H = 224


def load_font(size: int):
    for name in ("arialbd.ttf", "DejaVuSans-Bold.ttf", "segoeui.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    return ImageFont.load_default()


def generate_template(out_path: str) -> None:
    """Create a 384x224 visual guide template (ignored by FitD because of '_' prefix)."""
    img = Image.new("RGB", (TMPL_W, TMPL_H), (12, 13, 15))
    d = ImageDraw.Draw(img)

    # Outer 4px stitched lip warning zone (2px at 192x112)
    d.rectangle([0, 0, TMPL_W - 1, TMPL_H - 1], outline=(110, 40, 40), width=4)
    # Recommended safe laser-cut margin (12px at 384x224)
    d.rectangle([12, 12, TMPL_W - 13, TMPL_H - 13], outline=(55, 135, 95), width=2)

    # Subtle center crosshair
    cx, cy = TMPL_W // 2, TMPL_H // 2
    for x in range(16, TMPL_W - 16, 12):
        d.line([(x, cy), (min(x + 5, TMPL_W - 16), cy)], fill=(38, 48, 56), width=1)
    for y in range(16, TMPL_H - 16, 12):
        d.line([(cx, y), (cx, min(y + 5, TMPL_H - 16))], fill=(38, 48, 56), width=1)

    f_big = load_font(17)
    f_med = load_font(12)
    f_sml = load_font(10)

    lines = [
        ("FitD IR PATCH TEMPLATE (384 x 224)", f_big, (215, 225, 232), 44),
        ("BLACK / TRANSPARENT = Cordura Fabric (Body Color)", f_med, (150, 215, 180), 92),
        ("WHITE (#FFFFFF) = SOLAS IR Reflective Cutout", f_med, (235, 232, 214), 116),
        ("Keep design inside GREEN safe box | Erase guides first", f_sml, (145, 160, 174), 152),
        ("Save as MyPatch.png (no '_') in patches\\ or fitd_patches\\", f_sml, (125, 180, 215), 174),
    ]
    for txt, font, col, y in lines:
        bbox = d.textbbox((0, 0), txt, font=font)
        tw = bbox[2] - bbox[0]
        d.text(((TMPL_W - tw) // 2, y), txt, fill=col, font=font)

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    img.save(out_path)
    print(f"Saved template: {out_path} ({TMPL_W}x{TMPL_H})")


def load_stencil_mask(path: str) -> Image.Image:
    """Match FitD's C loader (ir_patch_system.h): luminance*alpha, auto-letterbox, 2px Cordura lip."""
    src = Image.open(path).convert("RGBA")
    w, h = src.size
    px = src.load()

    has_alpha = False
    max_lum = 0
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if a < 245:
                has_alpha = True
            lum = (r * 77 + g * 150 + b * 29) >> 8
            if lum > max_lum:
                max_lum = lum

    alpha_only = has_alpha and max_lum < 32
    mask_src = Image.new("L", (w, h), 0)
    mpx = mask_src.load()
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if alpha_only:
                val = a
            else:
                lum = (r * 77 + g * 150 + b * 29) >> 8
                val = (lum * a) // 255 if has_alpha else lum
            mpx[x, y] = max(0, min(255, val))

    src_asp = w / float(h)
    dst_asp = TILE_W / float(TILE_H)
    out = Image.new("L", (TILE_W, TILE_H), 0)
    if 1.35 <= src_asp <= 2.25:
        resized = mask_src.resize((TILE_W, TILE_H), Image.Resampling.BILINEAR)
        out.paste(resized, (0, 0))
    else:
        pad_w, pad_h = TILE_W - 8, TILE_H - 8
        if src_asp > dst_asp:
            dw = pad_w
            dh = max(1, int(round(pad_w / src_asp)))
        else:
            dh = pad_h
            dw = max(1, int(round(pad_h * src_asp)))
        resized = mask_src.resize((dw, dh), Image.Resampling.BILINEAR)
        out.paste(resized, ((TILE_W - dw) // 2, (TILE_H - dh) // 2))

    # Enforce 2px outer stitched Cordura border
    opx = out.load()
    for y in range(TILE_H):
        for x in range(TILE_W):
            if x < 2 or x >= TILE_W - 2 or y < 2 or y >= TILE_H - 2:
                opx[x, y] = 0
    return out


def render_patch_preview(mask_img: Image.Image, body_rgb, nvg: bool = False) -> Image.Image:
    """Simulate FitD's GLSL Cordura + SOLAS IR retro-reflective shader."""
    w, h = TILE_W * 2, TILE_H * 2
    m_big = mask_img.resize((w, h), Image.Resampling.BILINEAR)
    mpx = m_big.load()
    out = Image.new("RGB", (w, h), (0, 0, 0))
    opx = out.load()

    br, bg, bb = [c / 255.0 for c in body_rgb]
    for y in range(h):
        mm_z = (0.5 - y / float(h)) * 51.0
        for x in range(w):
            mm_x = (0.5 - x / float(w)) * 89.0
            m = mpx[x, y] / 255.0
            weave = math.sin(mm_x * 7.5) * math.sin(mm_z * 7.5) * 0.06
            cell = 0.92 + 0.08 * math.sin(mm_x * 3.1) * math.cos(mm_z * 3.1)
            cut_edge = max(0.0, min(1.0, (m - 0.08) / 0.40)) * (1.0 - max(0.0, min(1.0, (m - 0.52) / 0.40)))

            if nvg:
                # Night NVG white-phosphor retro-reflection
                cr, cg, cb = br * 0.20, bg * 0.23, bb * 0.26
                ir_r, ir_g, ir_b = 0.86 * cell, 0.96 * cell, 1.00 * cell
                r = (cr * (1.0 - m) + ir_r * m) * (1.0 - cut_edge * 0.30)
                g = (cg * (1.0 - m) + ir_g * m) * (1.0 - cut_edge * 0.30)
                b = (cb * (1.0 - m) + ir_b * m) * (1.0 - cut_edge * 0.30)
            else:
                # Daylight Cordura + subdued warm-silver SOLAS vinyl
                cr = br * (1.0 + weave)
                cg = bg * (1.0 + weave)
                cb = bb * (1.0 + weave)
                vr, vg, vb = 0.67 * cell, 0.66 * cell, 0.60 * cell
                r = (cr * (1.0 - m) + vr * m) * (1.0 - cut_edge * 0.42)
                g = (cg * (1.0 - m) + vg * m) * (1.0 - cut_edge * 0.42)
                b = (cb * (1.0 - m) + vb * m) * (1.0 - cut_edge * 0.42)

            opx[x, y] = (
                max(0, min(255, int(r * 255.0))),
                max(0, min(255, int(g * 255.0))),
                max(0, min(255, int(b * 255.0))),
            )
    return out


def find_companion_ir(in_path: str) -> str:
    stem, _ = os.path.splitext(in_path)
    for ext in (".png", ".bmp", ".jpg", ".jpeg"):
        cand = f"{stem}_ir{ext}"
        if os.path.isfile(cand):
            return cand
    return ""


def load_color_tile(path: str):
    """Match FitD's full-color detection & bilinear resampling into 192x112 RGB."""
    src = Image.open(path).convert("RGBA")
    w, h = src.size
    px = src.load()
    opaque_px = 0
    colored_px = 0
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if a > 128:
                opaque_px += 1
                if max(r, g, b) - min(r, g, b) > 28:
                    colored_px += 1
    is_color = opaque_px > 0 and colored_px * 100 >= opaque_px * 2

    bg = Image.new("RGB", (w, h), (20, 22, 25))
    bg.paste(src, (0, 0), src.split()[3])

    src_asp = w / float(h)
    dst_asp = TILE_W / float(TILE_H)
    out = Image.new("RGB", (TILE_W, TILE_H), (20, 22, 25))
    if 1.35 <= src_asp <= 2.25:
        out.paste(bg.resize((TILE_W, TILE_H), Image.Resampling.BILINEAR), (0, 0))
    else:
        pad_w, pad_h = TILE_W - 8, TILE_H - 8
        if src_asp > dst_asp:
            dw, dh = pad_w, max(1, int(round(pad_w / src_asp)))
        else:
            dh, dw = pad_h, max(1, int(round(pad_h * src_asp)))
        out.paste(bg.resize((dw, dh), Image.Resampling.BILINEAR), ((TILE_W - dw) // 2, (TILE_H - dh) // 2))

    opx = out.load()
    for y in range(TILE_H):
        for x in range(TILE_W):
            if x < 2 or x >= TILE_W - 2 or y < 2 or y >= TILE_H - 2:
                opx[x, y] = (20, 22, 25)
    return out, is_color


def render_fullcolor_preview(color_img: Image.Image, ir_mask: Image.Image, nvg: bool = False) -> Image.Image:
    """Simulate FitD's Full-Color + companion _ir.png shader branch."""
    w, h = TILE_W * 2, TILE_H * 2
    c_big = color_img.resize((w, h), Image.Resampling.BILINEAR)
    m_big = ir_mask.resize((w, h), Image.Resampling.BILINEAR) if ir_mask else None
    cpx = c_big.load()
    mpx = m_big.load() if m_big else None
    out = Image.new("RGB", (w, h), (0, 0, 0))
    opx = out.load()

    for y in range(h):
        mm_z = (0.5 - y / float(h)) * 51.0
        for x in range(w):
            mm_x = (0.5 - x / float(w)) * 89.0
            ar, ag, ab = [c / 255.0 for c in cpx[x, y]]
            m = (mpx[x, y] / 255.0) if mpx else 0.0
            weave = math.sin(mm_x * 7.5) * math.sin(mm_z * 7.5) * 0.05
            cell = 0.92 + 0.08 * math.sin(mm_x * 3.1) * math.cos(mm_z * 3.1)
            cut_edge = max(0.0, min(1.0, (m - 0.08) / 0.40)) * (1.0 - max(0.0, min(1.0, (m - 0.52) / 0.40)))
            if nvg:
                lum = (ar * 0.30 + ag * 0.59 + ab * 0.11) * 0.28
                cr, cg, cb = lum * 0.85, lum * 0.96, lum * 1.05
                r = (cr * (1.0 - m) + 0.88 * cell * m) * (1.0 - cut_edge * 0.25)
                g = (cg * (1.0 - m) + 0.97 * cell * m) * (1.0 - cut_edge * 0.25)
                b = (cb * (1.0 - m) + 1.00 * cell * m) * (1.0 - cut_edge * 0.25)
            else:
                mod = (1.0 + weave) * (1.0 - m) + cell * m
                r = ar * mod * (1.0 - cut_edge * 0.35)
                g = ag * mod * (1.0 - cut_edge * 0.35)
                b = ab * mod * (1.0 - cut_edge * 0.35)
            opx[x, y] = (
                max(0, min(255, int(r * 255.0))),
                max(0, min(255, int(g * 255.0))),
                max(0, min(255, int(b * 255.0))),
            )
    return out


def generate_preview(in_path: str, out_path: str, ir_path: str = "") -> None:
    comp_ir = ir_path or find_companion_ir(in_path)
    color_img, is_color = load_color_tile(in_path)
    pw, ph = TILE_W * 2, TILE_H * 2
    pad, hdr = 18, 28
    font = load_font(16)

    if comp_ir or is_color:
        ir_mask = load_stencil_mask(comp_ir) if comp_ir else None
        canvas_w = pad * 3 + pw * 2
        canvas_h = pad * 2 + ph + hdr
        sheet = Image.new("RGB", (canvas_w, canvas_h), (18, 22, 27))
        d = ImageDraw.Draw(sheet)
        d.text((pad, pad), "Daylight — Full-Color Cordura", fill=(165, 225, 195), font=font)
        d.text((pad * 2 + pw, pad),
               "Night NVG — Companion _ir Mask" if comp_ir else "Night NVG — Morale (Non-IR)",
               fill=(175, 235, 255), font=font)
        t_day = render_fullcolor_preview(color_img, ir_mask, nvg=False)
        t_nvg = render_fullcolor_preview(color_img, ir_mask, nvg=True)
        sheet.paste(t_day, (pad, pad + hdr))
        sheet.paste(t_nvg, (pad * 2 + pw, pad + hdr))
        d.rectangle([pad - 1, pad + hdr - 1, pad + pw, pad + hdr + ph], outline=(70, 90, 104), width=1)
        d.rectangle([pad * 2 + pw - 1, pad + hdr - 1, pad * 2 + pw * 2, pad + hdr + ph], outline=(70, 90, 104), width=1)
        sheet.save(out_path)
        print(f"Saved full-color preview: {out_path} (companion_ir={comp_ir or 'None'})")
        return

    mask = load_stencil_mask(in_path)
    variants = [
        ("Daylight — Black Cordura",        (34, 36, 40),    False),
        ("Daylight — Coyote Tan Cordura",   (152, 136, 112), False),
        ("Daylight — Ranger Green Cordura", (104, 108, 94),  False),
        ("Night — NVG Retro-Reflective IR", (34, 36, 40),    True),
    ]
    canvas_w = pad * 3 + pw * 2
    canvas_h = pad * 3 + (ph + hdr) * 2
    sheet = Image.new("RGB", (canvas_w, canvas_h), (18, 22, 27))
    d = ImageDraw.Draw(sheet)

    for idx, (label, rgb, is_nvg) in enumerate(variants):
        col = idx % 2
        row = idx // 2
        ox = pad + col * (pw + pad)
        oy = pad + row * (ph + hdr + pad)
        d.text((ox, oy), label, fill=(165, 225, 195) if not is_nvg else (175, 235, 255), font=font)
        tile = render_patch_preview(mask, rgb, nvg=is_nvg)
        sheet.paste(tile, (ox, oy + hdr))
        d.rectangle([ox - 1, oy + hdr - 1, ox + pw, oy + hdr + ph], outline=(70, 90, 104), width=1)

    sheet.save(out_path)
    print(f"Saved stencil preview: {out_path}")


def main() -> None:
    parser = argparse.ArgumentParser(description="FitD Custom IR Patch Template & Preview Tool")
    parser.add_argument("--template", action="store_true", help="Generate _template_384x224.png")
    parser.add_argument("--out", type=str, default="", help="Optional output file path")
    parser.add_argument("--preview", type=str, default="", help="Input custom patch PNG/BMP/JPG to preview")
    parser.add_argument("--ir", type=str, default="", help="Optional companion *_ir.png mask for Full-Color preview")
    args = parser.parse_args()

    script_dir = os.path.dirname(os.path.abspath(__file__))
    if args.template:
        out = args.out or os.path.join(script_dir, "..", "Realistic Helmet IR", "patches", "_template_384x224.png")
        generate_template(out)
    elif args.preview:
        stem, _ = os.path.splitext(args.preview)
        out = args.out or f"{stem}_preview.png"
        generate_preview(args.preview, out, args.ir)
    else:
        parser.print_help()


if __name__ == "__main__":
    main()
