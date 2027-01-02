/*
 * ir_patch_system.h
 *
 * Self-contained, reusable Laser-Cut Cordura + SOLAS IR & Full-Color Velcro Patch
 * subsystem for Door Kickers 2 (dk2ml v3) mods.
 *
 * Supports THREE automatic drop-in patch modes (ZERO C code or compilation required):
 *
 *   1. Stencil IR Patch (single B&W or transparent PNG, e.g. `MyUnit.png`):
 *        - Black / Transparent = Cordura fabric (dynamically tinted by Body Color)
 *        - White (#FFFFFF)     = SOLAS IR cutout (warm-silver by day, bright IR under NVG)
 *        - Atlas encoding      : R=G=B=mask, A=0  (Stencil Mode)
 *
 *   2. Full-Color + IR Mask Patch (`MyUnit.png` + `MyUnit_ir.png`):
 *        - `MyUnit.png`        = Full-color artwork (e.g. Multicam Cordura + dark IR letters)
 *        - `MyUnit_ir.png`     = Matching B&W IR mask (black=non-IR, white=NVG retro-reflective)
 *        - Atlas encoding      : RGB=full color, A=128..255 (128 + irMask * 127 / 255)
 *
 *   3. Full-Color Morale Patch (single colored PNG without `_ir.png`, e.g. `Unit_Crest.png`):
 *        - Displays exact full-color artwork in daylight with woven Cordura texture
 *        - Non-reflective under NVG (A=128 -> irMask=0.0)
 *
 * Drop-in folders scanned automatically (up to 96 patches = 26 built-in + 70 custom):
 *   - <FitD mod folder>\patches\*.png|*.bmp|*.jpg
 *   - <ConfigDir>\patches\*.png|*.bmp|*.jpg            (survives Workshop updates)
 *   - <Any Enabled Mod in options.xml>\fitd_patches\*  (Standalone Workshop Patch Packs!)
 *   - Files starting with '_' (templates) and ending with '_ir.<ext>' (masks) are skipped as entries.
 *
 * Zero external library dependencies: decodes PNG/BMP/JPG via Windows built-in gdiplus.dll.
 */

#ifndef IR_PATCH_SYSTEM_H
#define IR_PATCH_SYSTEM_H

#include <windows.h>
#include <GL/gl.h>
#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ir_patch_atlas.h"

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

/* =========================================================================
 * Physical Dimensions & Atlas Capacity
 * ========================================================================= */

#define IR_PATCH_PHYS_W_MM     89.0f   /* 3.5 inches wide (X axis) */
#define IR_PATCH_PHYS_H_MM     51.0f   /* 2.0 inches tall (Z axis) */
#define IR_PATCH_PHYS_THICK_MM 2.8f    /* Velcro base + Cordura/SOLAS laminate (Y axis) */

#define IR_PATCH_MAX_COUNT     96      /* 26 built-in + up to 70 custom / addon patches */
#define IR_PATCH_ATLAS_COLS    IR_PATCH_COLS /* 6 columns -> up to 16 rows = 1152 x 1792 max */
#define IR_PATCH_TILE_PIXELS   (IR_PATCH_TILE_W * IR_PATCH_TILE_H)

typedef struct IRPatchEntry {
    char    id[64];                           /* Stable lookup key (e.g. "USA", "SERE_MC") */
    char    displayName[64];                  /* UI display label  (e.g. "USA", "SERE MC") */
    bool    isCustom;                         /* true if loaded from disk / addon pack */
    bool    isFullColor;                      /* true if RGBA Full-Color mode (A >= 128) */
    bool    hasIrMask;                        /* true if companion *_ir.<ext> mask loaded */
    uint8_t tileRgba[IR_PATCH_TILE_PIXELS * 4]; /* 192x112 RGBA8: A=0 stencil, A=128..255 full-color+IR */
} IRPatchEntry;

typedef struct IRPatchRegistry {
    int          count;
    int          customCount;
    int          addonPackCount;
    int          atlasRows;
    wchar_t      modDir[MAX_PATH];
    wchar_t      configDir[MAX_PATH];
    IRPatchEntry entries[IR_PATCH_MAX_COUNT];
    const char*  names[IR_PATCH_MAX_COUNT]; /* Direct char* array for DK2ML_OPTION_CHOICE & UI */
} IRPatchRegistry;

/* =========================================================================
 * Minimal Windows GDI+ Flat API Bindings (no <gdiplus.h> or extra libs)
 * ========================================================================= */

typedef struct IrGdiplusStartupInput {
    uint32_t GdiplusVersion;
    void*    DebugEventCallback;
    int32_t  SuppressBackgroundThread;
    int32_t  SuppressExternalCodecs;
} IrGdiplusStartupInput;

typedef struct IrGpRect {
    int32_t X, Y, Width, Height;
} IrGpRect;

typedef struct IrBitmapData {
    uint32_t  Width;
    uint32_t  Height;
    int32_t   Stride;
    int32_t   PixelFormat;
    void*     Scan0;
    uintptr_t Reserved;
} IrBitmapData;

#define IR_GP_PIXELFORMAT_32BPP_ARGB 0x0026200A
#define IR_GP_LOCKMODE_READ          0x0001u

typedef int  (WINAPI *PFN_IrGdiplusStartup)(uintptr_t*, const IrGdiplusStartupInput*, void*);
typedef void (WINAPI *PFN_IrGdiplusShutdown)(uintptr_t);
typedef int  (WINAPI *PFN_IrGdipCreateBitmapFromFile)(const wchar_t*, void**);
typedef int  (WINAPI *PFN_IrGdipGetImageWidth)(void*, uint32_t*);
typedef int  (WINAPI *PFN_IrGdipGetImageHeight)(void*, uint32_t*);
typedef int  (WINAPI *PFN_IrGdipBitmapLockBits)(void*, const IrGpRect*, uint32_t, int32_t, IrBitmapData*);
typedef int  (WINAPI *PFN_IrGdipBitmapUnlockBits)(void*, IrBitmapData*);
typedef int  (WINAPI *PFN_IrGdipDisposeImage)(void*);

typedef struct IrGdiplusCtx {
    HMODULE                        dll;
    uintptr_t                      token;
    bool                           ready;
    PFN_IrGdiplusStartup           Startup;
    PFN_IrGdiplusShutdown          Shutdown;
    PFN_IrGdipCreateBitmapFromFile CreateBitmapFromFile;
    PFN_IrGdipGetImageWidth        GetImageWidth;
    PFN_IrGdipGetImageHeight       GetImageHeight;
    PFN_IrGdipBitmapLockBits       BitmapLockBits;
    PFN_IrGdipBitmapUnlockBits     BitmapUnlockBits;
    PFN_IrGdipDisposeImage         DisposeImage;
} IrGdiplusCtx;

static void ir_gp_load_proc(HMODULE dll, const char* name, void* fnOut) {
    FARPROC p = GetProcAddress(dll, name);
    memcpy(fnOut, &p, sizeof(p));
}

static bool ir_gp_init(IrGdiplusCtx* gp) {
    memset(gp, 0, sizeof(*gp));
    gp->dll = LoadLibraryW(L"gdiplus.dll");
    if (!gp->dll) return false;

    ir_gp_load_proc(gp->dll, "GdiplusStartup",           &gp->Startup);
    ir_gp_load_proc(gp->dll, "GdiplusShutdown",          &gp->Shutdown);
    ir_gp_load_proc(gp->dll, "GdipCreateBitmapFromFile", &gp->CreateBitmapFromFile);
    ir_gp_load_proc(gp->dll, "GdipGetImageWidth",        &gp->GetImageWidth);
    ir_gp_load_proc(gp->dll, "GdipGetImageHeight",       &gp->GetImageHeight);
    ir_gp_load_proc(gp->dll, "GdipBitmapLockBits",       &gp->BitmapLockBits);
    ir_gp_load_proc(gp->dll, "GdipBitmapUnlockBits",     &gp->BitmapUnlockBits);
    ir_gp_load_proc(gp->dll, "GdipDisposeImage",         &gp->DisposeImage);

    if (!gp->Startup || !gp->Shutdown || !gp->CreateBitmapFromFile ||
        !gp->GetImageWidth || !gp->GetImageHeight ||
        !gp->BitmapLockBits || !gp->BitmapUnlockBits || !gp->DisposeImage) {
        FreeLibrary(gp->dll);
        gp->dll = NULL;
        return false;
    }

    IrGdiplusStartupInput in;
    memset(&in, 0, sizeof(in));
    in.GdiplusVersion = 1;
    if (gp->Startup(&gp->token, &in, NULL) != 0) {
        FreeLibrary(gp->dll);
        gp->dll = NULL;
        return false;
    }
    gp->ready = true;
    return true;
}

static void ir_gp_shutdown(IrGdiplusCtx* gp) {
    if (gp->ready && gp->Shutdown) {
        gp->Shutdown(gp->token);
    }
    if (gp->dll) {
        FreeLibrary(gp->dll);
    }
    memset(gp, 0, sizeof(*gp));
}

/* =========================================================================
 * Built-in RLE Atlas Unpacker + Dual-Mode Image Resampler
 * ========================================================================= */

static void ir_patch_unpack_builtins(IRPatchRegistry* reg) {
    size_t atlasPx = (size_t)IR_PATCH_ATLAS_W * (size_t)IR_PATCH_ATLAS_H;
    uint8_t* raw = (uint8_t*)calloc(atlasPx, 1u);
    if (!raw) return;

    size_t dst = 0;
    for (size_t r = 0; r + 1u < (size_t)IR_PATCH_RLE_LEN && dst < atlasPx; r += 2u) {
        uint8_t cnt = k_irPatchAtlasRle[r];
        uint8_t val = k_irPatchAtlasRle[r + 1u];
        for (uint8_t k = 0; k < cnt && dst < atlasPx; ++k) {
            raw[dst++] = val;
        }
    }

    for (int i = 0; i < IR_PATCH_COUNT && reg->count < IR_PATCH_MAX_COUNT; ++i) {
        IRPatchEntry* e = &reg->entries[reg->count];
        memset(e, 0, sizeof(*e));
        snprintf(e->id, sizeof(e->id), "%s", k_irPatchNames[i]);
        snprintf(e->displayName, sizeof(e->displayName), "%s", k_irPatchNames[i]);
        e->isCustom    = false;
        e->isFullColor = false;
        e->hasIrMask   = true;

        int col = i % IR_PATCH_COLS;
        int row = i / IR_PATCH_COLS;
        int sx0 = col * IR_PATCH_TILE_W;
        int sy0 = row * IR_PATCH_TILE_H;
        for (int y = 0; y < IR_PATCH_TILE_H; ++y) {
            const uint8_t* srcRow = raw + (size_t)(sy0 + y) * IR_PATCH_ATLAS_W + (size_t)sx0;
            uint8_t* dstRow = e->tileRgba + (size_t)y * IR_PATCH_TILE_W * 4u;
            for (int x = 0; x < IR_PATCH_TILE_W; ++x) {
                uint8_t v = srcRow[x];
                dstRow[x * 4u + 0u] = v;
                dstRow[x * 4u + 1u] = v;
                dstRow[x * 4u + 2u] = v;
                dstRow[x * 4u + 3u] = 0u; /* A=0 -> Stencil Mode */
            }
        }
        reg->names[reg->count] = e->displayName;
        reg->count++;
    }
    free(raw);
}

static int ir_patch_stricmp(const char* a, const char* b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a++);
        int cb = tolower((unsigned char)*b++);
        if (ca != cb) return ca - cb;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static int ir_patch_find_by_id(const IRPatchRegistry* reg, const char* id) {
    if (!reg || !id || !id[0]) return -1;
    for (int i = 0; i < reg->count; ++i) {
        if (ir_patch_stricmp(reg->entries[i].id, id) == 0 ||
            ir_patch_stricmp(reg->entries[i].displayName, id) == 0) {
            return i;
        }
    }
    return -1;
}

static bool ir_patch_has_supported_ext(const wchar_t* name) {
    const wchar_t* dot = wcsrchr(name, L'.');
    if (!dot) return false;
    return (_wcsicmp(dot, L".png")  == 0 ||
            _wcsicmp(dot, L".bmp")  == 0 ||
            _wcsicmp(dot, L".jpg")  == 0 ||
            _wcsicmp(dot, L".jpeg") == 0);
}

/* Companion IR mask files end with "_ir.<ext>" (e.g. "SERE_MC_ir.png") and are skipped as standalone entries */
static bool ir_patch_is_ir_mask_filename(const wchar_t* name) {
    const wchar_t* dot = wcsrchr(name, L'.');
    if (!dot) return false;
    ptrdiff_t stemLen = dot - name;
    if (stemLen <= 3) return false;
    return (_wcsnicmp(dot - 3, L"_ir", 3) == 0);
}

/* Compute destination draw rect inside 192x112 (shared by color & companion IR mask so they align 1:1!) */
static void ir_patch_fit_rect(uint32_t w, uint32_t h,
                              float* outX0, float* outY0, float* outW, float* outH) {
    float srcAsp = (float)w / (float)h;
    float dstAsp = (float)IR_PATCH_TILE_W / (float)IR_PATCH_TILE_H;
    if (srcAsp >= 1.35f && srcAsp <= 2.25f) {
        *outX0 = 0.0f;
        *outY0 = 0.0f;
        *outW  = (float)IR_PATCH_TILE_W;
        *outH  = (float)IR_PATCH_TILE_H;
    } else {
        float padW = (float)(IR_PATCH_TILE_W - 8);
        float padH = (float)(IR_PATCH_TILE_H - 8);
        if (srcAsp > dstAsp) {
            *outW = padW;
            *outH = padW / srcAsp;
        } else {
            *outH = padH;
            *outW = padH * srcAsp;
        }
        *outX0 = ((float)IR_PATCH_TILE_W - *outW) * 0.5f;
        *outY0 = ((float)IR_PATCH_TILE_H - *outH) * 0.5f;
    }
}

/* Decode any PNG/BMP/JPG into a 192x112 single-channel IR stencil mask (0=non-IR, 255=IR) */
static bool ir_patch_load_mask_tile(IrGdiplusCtx* gp, const wchar_t* fullPath,
                                    uint8_t outMask[IR_PATCH_TILE_PIXELS]) {
    if (!gp || !gp->ready || !fullPath) return false;

    void* bmp = NULL;
    if (gp->CreateBitmapFromFile(fullPath, &bmp) != 0 || !bmp) return false;

    uint32_t w = 0, h = 0;
    if (gp->GetImageWidth(bmp, &w) != 0 || gp->GetImageHeight(bmp, &h) != 0 ||
        w < 8u || h < 8u || w > 4096u || h > 4096u) {
        gp->DisposeImage(bmp);
        return false;
    }

    IrGpRect rc = { 0, 0, (int32_t)w, (int32_t)h };
    IrBitmapData bd;
    memset(&bd, 0, sizeof(bd));
    if (gp->BitmapLockBits(bmp, &rc, IR_GP_LOCKMODE_READ, IR_GP_PIXELFORMAT_32BPP_ARGB, &bd) != 0 || !bd.Scan0) {
        gp->DisposeImage(bmp);
        return false;
    }

    uint8_t* srcMask = (uint8_t*)malloc((size_t)w * (size_t)h);
    if (!srcMask) {
        gp->BitmapUnlockBits(bmp, &bd);
        gp->DisposeImage(bmp);
        return false;
    }

    const uint8_t* base = (const uint8_t*)bd.Scan0;
    bool hasAlpha = false;
    uint32_t maxRgb = 0;
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* row = (bd.Stride >= 0)
            ? (base + (size_t)y * (size_t)bd.Stride)
            : (base + (size_t)(h - 1u - y) * (size_t)(-bd.Stride));
        for (uint32_t x = 0; x < w; ++x) {
            uint8_t a = row[x * 4u + 3u];
            if (a < 245u) hasAlpha = true;
            uint32_t lum = ((uint32_t)row[x * 4u + 2u] * 77u +
                            (uint32_t)row[x * 4u + 1u] * 150u +
                            (uint32_t)row[x * 4u + 0u] * 29u) >> 8;
            if (lum > maxRgb) maxRgb = lum;
        }
    }

    bool alphaOnlySilhouette = (hasAlpha && maxRgb < 32u);
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* row = (bd.Stride >= 0)
            ? (base + (size_t)y * (size_t)bd.Stride)
            : (base + (size_t)(h - 1u - y) * (size_t)(-bd.Stride));
        for (uint32_t x = 0; x < w; ++x) {
            uint8_t b = row[x * 4u + 0u];
            uint8_t g = row[x * 4u + 1u];
            uint8_t r = row[x * 4u + 2u];
            uint8_t a = row[x * 4u + 3u];
            uint32_t val;
            if (alphaOnlySilhouette) {
                val = a;
            } else {
                uint32_t lum = ((uint32_t)r * 77u + (uint32_t)g * 150u + (uint32_t)b * 29u) >> 8;
                val = hasAlpha ? ((lum * (uint32_t)a) / 255u) : lum;
            }
            srcMask[(size_t)y * (size_t)w + (size_t)x] = (uint8_t)((val > 255u) ? 255u : val);
        }
    }

    gp->BitmapUnlockBits(bmp, &bd);
    gp->DisposeImage(bmp);

    float drawX0, drawY0, drawW, drawH;
    ir_patch_fit_rect(w, h, &drawX0, &drawY0, &drawW, &drawH);

    memset(outMask, 0, IR_PATCH_TILE_PIXELS);
    for (int ty = 2; ty < IR_PATCH_TILE_H - 2; ++ty) {
        float fy = (((float)ty + 0.5f) - drawY0) / drawH;
        if (fy < 0.0f || fy >= 1.0f) continue;
        float sy = fy * (float)(h - 1u);
        uint32_t y0 = (uint32_t)sy;
        uint32_t y1 = (y0 + 1u < h) ? (y0 + 1u) : y0;
        float wy = sy - (float)y0;

        for (int tx = 2; tx < IR_PATCH_TILE_W - 2; ++tx) {
            float fx = (((float)tx + 0.5f) - drawX0) / drawW;
            if (fx < 0.0f || fx >= 1.0f) continue;
            float sx = fx * (float)(w - 1u);
            uint32_t x0 = (uint32_t)sx;
            uint32_t x1 = (x0 + 1u < w) ? (x0 + 1u) : x0;
            float wx = sx - (float)x0;

            float v00 = (float)srcMask[(size_t)y0 * w + x0];
            float v10 = (float)srcMask[(size_t)y0 * w + x1];
            float v01 = (float)srcMask[(size_t)y1 * w + x0];
            float v11 = (float)srcMask[(size_t)y1 * w + x1];
            float v = (v00 * (1.0f - wx) + v10 * wx) * (1.0f - wy) +
                      (v01 * (1.0f - wx) + v11 * wx) * wy;
            int iv = (int)(v + 0.5f);
            if (iv < 0) iv = 0;
            if (iv > 255) iv = 255;
            outMask[(size_t)ty * IR_PATCH_TILE_W + (size_t)tx] = (uint8_t)iv;
        }
    }

    free(srcMask);
    return true;
}

/* Decode main patch image + optional companion *_ir.<ext> mask into dual-mode 192x112 RGBA8 tile:
 *   - Full-Color Mode (when companion *_ir exists OR image has color saturation):
 *       RGB = full-color artwork (with 2px dark stitched lip), A = 128 + (irMask * 127 / 255)
 *   - Stencil Mode (monochrome / B&W / transparent cutout without *_ir):
 *       RGB = grayscale stencil mask, A = 0 (Cordura dynamically tinted by Body Color!) */
static bool ir_patch_load_dual_tile(IrGdiplusCtx* gp,
                                    const wchar_t* fullPath,
                                    const wchar_t* companionIrPath,
                                    uint8_t outRgba[IR_PATCH_TILE_PIXELS * 4],
                                    bool* outIsFullColor,
                                    bool* outHasIrMask) {
    if (!gp || !gp->ready || !fullPath) return false;

    void* bmp = NULL;
    if (gp->CreateBitmapFromFile(fullPath, &bmp) != 0 || !bmp) return false;

    uint32_t w = 0, h = 0;
    if (gp->GetImageWidth(bmp, &w) != 0 || gp->GetImageHeight(bmp, &h) != 0 ||
        w < 8u || h < 8u || w > 4096u || h > 4096u) {
        gp->DisposeImage(bmp);
        return false;
    }

    IrGpRect rc = { 0, 0, (int32_t)w, (int32_t)h };
    IrBitmapData bd;
    memset(&bd, 0, sizeof(bd));
    if (gp->BitmapLockBits(bmp, &rc, IR_GP_LOCKMODE_READ, IR_GP_PIXELFORMAT_32BPP_ARGB, &bd) != 0 || !bd.Scan0) {
        gp->DisposeImage(bmp);
        return false;
    }

    /* Inspect source color saturation & alpha to auto-detect Full-Color vs Stencil mode */
    const uint8_t* base = (const uint8_t*)bd.Scan0;
    bool hasAlpha = false;
    uint32_t maxRgb = 0;
    size_t opaquePx = 0, coloredPx = 0;

    uint8_t* srcRgba = (uint8_t*)malloc((size_t)w * (size_t)h * 4u);
    if (!srcRgba) {
        gp->BitmapUnlockBits(bmp, &bd);
        gp->DisposeImage(bmp);
        return false;
    }

    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* row = (bd.Stride >= 0)
            ? (base + (size_t)y * (size_t)bd.Stride)
            : (base + (size_t)(h - 1u - y) * (size_t)(-bd.Stride));
        uint8_t* dst = srcRgba + (size_t)y * (size_t)w * 4u;
        for (uint32_t x = 0; x < w; ++x) {
            uint8_t b = row[x * 4u + 0u];
            uint8_t g = row[x * 4u + 1u];
            uint8_t r = row[x * 4u + 2u];
            uint8_t a = row[x * 4u + 3u];
            dst[x * 4u + 0u] = r;
            dst[x * 4u + 1u] = g;
            dst[x * 4u + 2u] = b;
            dst[x * 4u + 3u] = a;

            if (a < 245u) hasAlpha = true;
            uint32_t lum = ((uint32_t)r * 77u + (uint32_t)g * 150u + (uint32_t)b * 29u) >> 8;
            if (lum > maxRgb) maxRgb = lum;
            if (a > 128u) {
                opaquePx++;
                uint8_t mx = (r > g) ? ((r > b) ? r : b) : ((g > b) ? g : b);
                uint8_t mn = (r < g) ? ((r < b) ? r : b) : ((g < b) ? g : b);
                if ((int)mx - (int)mn > 28) coloredPx++;
            }
        }
    }

    gp->BitmapUnlockBits(bmp, &bd);
    gp->DisposeImage(bmp);

    bool hasComp = (companionIrPath && companionIrPath[0] != L'\0');
    bool isColorImg = (opaquePx > 0 && coloredPx * 100u >= opaquePx * 2u);
    bool useFullColor = hasComp || isColorImg;

    float drawX0, drawY0, drawW, drawH;
    ir_patch_fit_rect(w, h, &drawX0, &drawY0, &drawW, &drawH);

    if (useFullColor) {
        uint8_t irMaskTile[IR_PATCH_TILE_PIXELS];
        bool loadedIr = false;
        if (hasComp) {
            loadedIr = ir_patch_load_mask_tile(gp, companionIrPath, irMaskTile);
        }
        if (!loadedIr) {
            memset(irMaskTile, 0, sizeof(irMaskTile));
        }

        /* Fill dark Cordura background + 2px stitched outer border, A=128 (Full-Color, IR=0) */
        for (size_t i = 0; i < IR_PATCH_TILE_PIXELS; ++i) {
            outRgba[i * 4u + 0u] = 20u;
            outRgba[i * 4u + 1u] = 22u;
            outRgba[i * 4u + 2u] = 25u;
            outRgba[i * 4u + 3u] = 128u;
        }

        for (int ty = 2; ty < IR_PATCH_TILE_H - 2; ++ty) {
            float fy = (((float)ty + 0.5f) - drawY0) / drawH;
            if (fy < 0.0f || fy >= 1.0f) continue;
            float sy = fy * (float)(h - 1u);
            uint32_t y0 = (uint32_t)sy;
            uint32_t y1 = (y0 + 1u < h) ? (y0 + 1u) : y0;
            float wy = sy - (float)y0;

            for (int tx = 2; tx < IR_PATCH_TILE_W - 2; ++tx) {
                float fx = (((float)tx + 0.5f) - drawX0) / drawW;
                if (fx < 0.0f || fx >= 1.0f) continue;
                float sx = fx * (float)(w - 1u);
                uint32_t x0 = (uint32_t)sx;
                uint32_t x1 = (x0 + 1u < w) ? (x0 + 1u) : x0;
                float wx = sx - (float)x0;

                const uint8_t* p00 = srcRgba + ((size_t)y0 * w + x0) * 4u;
                const uint8_t* p10 = srcRgba + ((size_t)y0 * w + x1) * 4u;
                const uint8_t* p01 = srcRgba + ((size_t)y1 * w + x0) * 4u;
                const uint8_t* p11 = srcRgba + ((size_t)y1 * w + x1) * 4u;

                float ch[4];
                for (int c = 0; c < 4; ++c) {
                    ch[c] = ((float)p00[c] * (1.0f - wx) + (float)p10[c] * wx) * (1.0f - wy) +
                            ((float)p01[c] * (1.0f - wx) + (float)p11[c] * wx) * wy;
                }
                /* Composite semi-transparent pixels over dark matte Cordura */
                float af = ch[3] / 255.0f;
                int cr = (int)(ch[0] * af + 20.0f * (1.0f - af) + 0.5f);
                int cg = (int)(ch[1] * af + 22.0f * (1.0f - af) + 0.5f);
                int cb = (int)(ch[2] * af + 25.0f * (1.0f - af) + 0.5f);
                if (cr < 0) cr = 0;
                if (cr > 255) cr = 255;
                if (cg < 0) cg = 0;
                if (cg > 255) cg = 255;
                if (cb < 0) cb = 0;
                if (cb > 255) cb = 255;

                size_t idx = (size_t)ty * IR_PATCH_TILE_W + (size_t)tx;
                uint8_t irM = irMaskTile[idx];
                uint8_t encA = (uint8_t)(128u + ((uint32_t)irM * 127u + 127u) / 255u);
                outRgba[idx * 4u + 0u] = (uint8_t)cr;
                outRgba[idx * 4u + 1u] = (uint8_t)cg;
                outRgba[idx * 4u + 2u] = (uint8_t)cb;
                outRgba[idx * 4u + 3u] = encA;
            }
        }
        if (outIsFullColor) *outIsFullColor = true;
        if (outHasIrMask)   *outHasIrMask   = loadedIr;
    } else {
        /* Classic Stencil Mode (A=0): Cordura tinted dynamically by Body Color, white = SOLAS IR */
        bool alphaOnlySilhouette = (hasAlpha && maxRgb < 32u);
        uint8_t* srcMask = (uint8_t*)malloc((size_t)w * (size_t)h);
        if (!srcMask) {
            free(srcRgba);
            return false;
        }
        for (size_t i = 0; i < (size_t)w * (size_t)h; ++i) {
            uint8_t r = srcRgba[i * 4u + 0u];
            uint8_t g = srcRgba[i * 4u + 1u];
            uint8_t b = srcRgba[i * 4u + 2u];
            uint8_t a = srcRgba[i * 4u + 3u];
            uint32_t val;
            if (alphaOnlySilhouette) {
                val = a;
            } else {
                uint32_t lum = ((uint32_t)r * 77u + (uint32_t)g * 150u + (uint32_t)b * 29u) >> 8;
                val = hasAlpha ? ((lum * (uint32_t)a) / 255u) : lum;
            }
            srcMask[i] = (uint8_t)((val > 255u) ? 255u : val);
        }

        memset(outRgba, 0, IR_PATCH_TILE_PIXELS * 4u);
        for (int ty = 2; ty < IR_PATCH_TILE_H - 2; ++ty) {
            float fy = (((float)ty + 0.5f) - drawY0) / drawH;
            if (fy < 0.0f || fy >= 1.0f) continue;
            float sy = fy * (float)(h - 1u);
            uint32_t y0 = (uint32_t)sy;
            uint32_t y1 = (y0 + 1u < h) ? (y0 + 1u) : y0;
            float wy = sy - (float)y0;

            for (int tx = 2; tx < IR_PATCH_TILE_W - 2; ++tx) {
                float fx = (((float)tx + 0.5f) - drawX0) / drawW;
                if (fx < 0.0f || fx >= 1.0f) continue;
                float sx = fx * (float)(w - 1u);
                uint32_t x0 = (uint32_t)sx;
                uint32_t x1 = (x0 + 1u < w) ? (x0 + 1u) : x0;
                float wx = sx - (float)x0;

                float v00 = (float)srcMask[(size_t)y0 * w + x0];
                float v10 = (float)srcMask[(size_t)y0 * w + x1];
                float v01 = (float)srcMask[(size_t)y1 * w + x0];
                float v11 = (float)srcMask[(size_t)y1 * w + x1];
                float v = (v00 * (1.0f - wx) + v10 * wx) * (1.0f - wy) +
                          (v01 * (1.0f - wx) + v11 * wx) * wy;
                int iv = (int)(v + 0.5f);
                if (iv < 0) iv = 0;
                if (iv > 255) iv = 255;
                size_t idx = (size_t)ty * IR_PATCH_TILE_W + (size_t)tx;
                outRgba[idx * 4u + 0u] = (uint8_t)iv;
                outRgba[idx * 4u + 1u] = (uint8_t)iv;
                outRgba[idx * 4u + 2u] = (uint8_t)iv;
                outRgba[idx * 4u + 3u] = 0u; /* A=0 -> Stencil Mode */
            }
        }
        free(srcMask);
        if (outIsFullColor) *outIsFullColor = false;
        if (outHasIrMask)   *outHasIrMask   = true;
    }

    free(srcRgba);
    return true;
}

/* =========================================================================
 * Multi-Folder Scanner: Mod patches\ + Config patches\ + Workshop Addon Packs
 * ========================================================================= */

static int ir_patch_cmp_wname(const void* a, const void* b) {
    return _wcsicmp((const wchar_t*)a, (const wchar_t*)b);
}

static void ir_patch_make_names_from_file(const wchar_t* wFileName, char* outId, size_t idSz, char* outDisp, size_t dispSz) {
    wchar_t stem[128];
    wcsncpy(stem, wFileName, 127);
    stem[127] = L'\0';
    wchar_t* dot = wcsrchr(stem, L'.');
    if (dot) *dot = L'\0';

    char utf8[96];
    utf8[0] = '\0';
    WideCharToMultiByte(CP_UTF8, 0, stem, -1, utf8, (int)sizeof(utf8), NULL, NULL);
    snprintf(outId, idSz, "%s", utf8);

    /* Human-friendly display label: replace '_' and '-' with spaces, collapse double spaces */
    size_t di = 0;
    bool prevSpace = true;
    for (size_t i = 0; utf8[i] && di + 1u < dispSz; ++i) {
        char c = utf8[i];
        if (c == '_' || c == '-') c = ' ';
        if (c == ' ') {
            if (!prevSpace) {
                outDisp[di++] = ' ';
                prevSpace = true;
            }
        } else {
            outDisp[di++] = c;
            prevSpace = false;
        }
    }
    while (di > 0 && outDisp[di - 1u] == ' ') --di;
    outDisp[di] = '\0';
    if (!outDisp[0]) snprintf(outDisp, dispSz, "%s", outId);
}

static bool ir_patch_find_companion_ir(const wchar_t* folderPath, bool hasSlash,
                                       const wchar_t* wFileName, wchar_t outIrPath[MAX_PATH]) {
    static const wchar_t* const k_exts[4] = { L".png", L".bmp", L".jpg", L".jpeg" };
    wchar_t stem[128];
    wcsncpy(stem, wFileName, 127);
    stem[127] = L'\0';
    wchar_t* dot = wcsrchr(stem, L'.');
    if (dot) *dot = L'\0';

    for (int i = 0; i < 4; ++i) {
        swprintf(outIrPath, MAX_PATH, hasSlash ? L"%ls%ls_ir%ls" : L"%ls\\%ls_ir%ls",
                 folderPath, stem, k_exts[i]);
        DWORD a = GetFileAttributesW(outIrPath);
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) {
            return true;
        }
    }
    outIrPath[0] = L'\0';
    return false;
}

static int ir_patch_scan_folder(IRPatchRegistry* reg, IrGdiplusCtx* gp, const wchar_t* folderPath) {
    if (!reg || !gp || !gp->ready || !folderPath || !folderPath[0]) return 0;
    if (reg->count >= IR_PATCH_MAX_COUNT) return 0;

    DWORD attr = GetFileAttributesW(folderPath);
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) return 0;

    wchar_t pattern[MAX_PATH];
    size_t flen = wcslen(folderPath);
    bool hasSlash = (flen > 0 && (folderPath[flen - 1] == L'\\' || folderPath[flen - 1] == L'/'));
    swprintf(pattern, MAX_PATH, hasSlash ? L"%ls*" : L"%ls\\*", folderPath);

    wchar_t foundNames[IR_PATCH_MAX_COUNT][128];
    int foundCount = 0;

    WIN32_FIND_DATAW fd;
    HANDLE hFind = FindFirstFileW(pattern, &fd);
    if (hFind == INVALID_HANDLE_VALUE) return 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (fd.cFileName[0] == L'_' || fd.cFileName[0] == L'.') continue; /* Ignore templates & hidden files */
        if (!ir_patch_has_supported_ext(fd.cFileName)) continue;
        if (ir_patch_is_ir_mask_filename(fd.cFileName)) continue;          /* Skip companion *_ir.<ext> masks */
        if (foundCount < IR_PATCH_MAX_COUNT) {
            wcsncpy(foundNames[foundCount], fd.cFileName, 127);
            foundNames[foundCount][127] = L'\0';
            foundCount++;
        }
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);

    if (foundCount <= 0) return 0;
    qsort(foundNames, (size_t)foundCount, sizeof(foundNames[0]), ir_patch_cmp_wname);

    int loaded = 0;
    for (int i = 0; i < foundCount && reg->count < IR_PATCH_MAX_COUNT; ++i) {
        char id[64], disp[64];
        ir_patch_make_names_from_file(foundNames[i], id, sizeof(id), disp, sizeof(disp));
        if (ir_patch_find_by_id(reg, id) >= 0) continue; /* Avoid duplicates across folders */

        wchar_t fullPath[MAX_PATH];
        swprintf(fullPath, MAX_PATH, hasSlash ? L"%ls%ls" : L"%ls\\%ls", folderPath, foundNames[i]);

        wchar_t irMaskPath[MAX_PATH];
        ir_patch_find_companion_ir(folderPath, hasSlash, foundNames[i], irMaskPath);

        IRPatchEntry* e = &reg->entries[reg->count];
        memset(e, 0, sizeof(*e));
        if (ir_patch_load_dual_tile(gp, fullPath, irMaskPath, e->tileRgba, &e->isFullColor, &e->hasIrMask)) {
            snprintf(e->id, sizeof(e->id), "%s", id);
            snprintf(e->displayName, sizeof(e->displayName), "%s", disp);
            e->isCustom = true;
            reg->names[reg->count] = e->displayName;
            reg->count++;
            reg->customCount++;
            loaded++;
        }
    }
    return loaded;
}

static void ir_patch_unescape_xml(const char* src, size_t len, char* dst, size_t dstSz) {
    size_t di = 0;
    for (size_t i = 0; i < len && di + 1u < dstSz; ) {
        if (src[i] == '&') {
            if (i + 5u <= len && memcmp(src + i, "&amp;", 5u) == 0)  { dst[di++] = '&';  i += 5u; continue; }
            if (i + 6u <= len && memcmp(src + i, "&quot;", 6u) == 0) { dst[di++] = '"';  i += 6u; continue; }
            if (i + 4u <= len && memcmp(src + i, "&lt;", 4u) == 0)   { dst[di++] = '<';  i += 4u; continue; }
            if (i + 4u <= len && memcmp(src + i, "&gt;", 4u) == 0)   { dst[di++] = '>';  i += 4u; continue; }
            if (i + 6u <= len && memcmp(src + i, "&apos;", 6u) == 0) { dst[di++] = '\''; i += 6u; continue; }
        }
        dst[di++] = (src[i] == '/') ? '\\' : src[i];
        ++i;
    }
    dst[di] = '\0';
}

/* Discover `<otherEnabledMod>\fitd_patches\` from DK2's options.xml (works in both Native & Sandbox AppData).
 * Allows any modder to publish a standalone Steam Workshop IR Patch Pack with zero DLLs! */
static void ir_patch_scan_workshop_addons(IRPatchRegistry* reg, IrGdiplusCtx* gp) {
    if (!reg || !gp || !gp->ready || !reg->configDir[0]) return;

    /* Walk up 2 levels from <AppData>\DoorKickers2\dk2ml\realistic_helmet_ir\ -> <AppData>\DoorKickers2\options.xml */
    wchar_t optPath[MAX_PATH];
    wcsncpy(optPath, reg->configDir, MAX_PATH - 1);
    optPath[MAX_PATH - 1] = L'\0';
    for (int up = 0; up < 2; ++up) {
        size_t l = wcslen(optPath);
        while (l > 0 && (optPath[l - 1] == L'\\' || optPath[l - 1] == L'/')) optPath[--l] = L'\0';
        wchar_t* slash = wcsrchr(optPath, L'\\');
        wchar_t* fslash = wcsrchr(optPath, L'/');
        if (fslash && (!slash || fslash > slash)) slash = fslash;
        if (!slash) return;
        *slash = L'\0';
    }
    if (wcslen(optPath) + 14 >= MAX_PATH) return;
    wcscat(optPath, L"\\options.xml");

    FILE* fp = _wfopen(optPath, L"rb");
    if (!fp) return;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    if (sz <= 0 || sz > 2 * 1024 * 1024) {
        fclose(fp);
        return;
    }
    fseek(fp, 0, SEEK_SET);
    char* xml = (char*)malloc((size_t)sz + 1u);
    if (!xml) {
        fclose(fp);
        return;
    }
    size_t nread = fread(xml, 1u, (size_t)sz, fp);
    fclose(fp);
    xml[nread] = '\0';

    const char* modsTag = strstr(xml, "<Mods");
    if (modsTag) {
        const char* modsEnd = strchr(modsTag, '>');
        if (modsEnd) {
            const char* p = modsTag;
            while (p < modsEnd && reg->count < IR_PATCH_MAX_COUNT) {
                const char* attr = strstr(p, "path");
                if (!attr || attr >= modsEnd) break;
                const char* q = attr + 4;
                if (!isdigit((unsigned char)*q)) { p = q; continue; }
                while (q < modsEnd && isdigit((unsigned char)*q)) ++q;
                if (q + 2 >= modsEnd || q[0] != '=' || q[1] != '"') { p = q; continue; }
                const char* valStart = q + 2;
                const char* valEnd = strchr(valStart, '"');
                if (!valEnd || valEnd > modsEnd) break;

                char modPathUtf8[MAX_PATH];
                ir_patch_unescape_xml(valStart, (size_t)(valEnd - valStart), modPathUtf8, sizeof(modPathUtf8));

                wchar_t wModPath[MAX_PATH];
                if (MultiByteToWideChar(CP_UTF8, 0, modPathUtf8, -1, wModPath, MAX_PATH) > 0) {
                    size_t ml = wcslen(wModPath);
                    bool ms = (ml > 0 && wModPath[ml - 1] == L'\\');
                    wchar_t addonDir[MAX_PATH];
                    swprintf(addonDir, MAX_PATH, ms ? L"%lsfitd_patches" : L"%ls\\fitd_patches", wModPath);
                    int nAdded = ir_patch_scan_folder(reg, gp, addonDir);
                    if (nAdded > 0) reg->addonPackCount++;
                }
                p = valEnd + 1;
            }
        }
    }
    free(xml);
}

static void ir_patch_scan_all(IRPatchRegistry* reg) {
    if (!reg) return;
    reg->count          = 0;
    reg->customCount    = 0;
    reg->addonPackCount = 0;

    /* 1. Built-in 26 laser-cut IR patches */
    ir_patch_unpack_builtins(reg);

    /* 2. Drop-in custom PNG/BMP/JPG patches + Workshop addon patch packs */
    IrGdiplusCtx gp;
    if (ir_gp_init(&gp)) {
        if (reg->modDir[0]) {
            wchar_t modPatches[MAX_PATH];
            size_t ml = wcslen(reg->modDir);
            bool ms = (ml > 0 && (reg->modDir[ml - 1] == L'\\' || reg->modDir[ml - 1] == L'/'));
            swprintf(modPatches, MAX_PATH, ms ? L"%lspatches" : L"%ls\\patches", reg->modDir);
            ir_patch_scan_folder(reg, &gp, modPatches);
        }
        if (reg->configDir[0]) {
            wchar_t cfgPatches[MAX_PATH];
            size_t cl = wcslen(reg->configDir);
            bool cs = (cl > 0 && (reg->configDir[cl - 1] == L'\\' || reg->configDir[cl - 1] == L'/'));
            swprintf(cfgPatches, MAX_PATH, cs ? L"%lspatches" : L"%ls\\patches", reg->configDir);
            CreateDirectoryW(cfgPatches, NULL); /* Create user drop-in folder automatically (R16-safe) */
            ir_patch_scan_folder(reg, &gp, cfgPatches);
        }
        ir_patch_scan_workshop_addons(reg, &gp);
        ir_gp_shutdown(&gp);
    }

    reg->atlasRows = (reg->count + IR_PATCH_ATLAS_COLS - 1) / IR_PATCH_ATLAS_COLS;
    if (reg->atlasRows < 1) reg->atlasRows = 1;
}

static void ir_patch_registry_init(IRPatchRegistry* reg, const wchar_t* modDir, const wchar_t* configDir) {
    memset(reg, 0, sizeof(*reg));
    if (modDir && modDir[0]) {
        wcsncpy(reg->modDir, modDir, MAX_PATH - 1);
        reg->modDir[MAX_PATH - 1] = L'\0';
    }
    if (configDir && configDir[0]) {
        wcsncpy(reg->configDir, configDir, MAX_PATH - 1);
        reg->configDir[MAX_PATH - 1] = L'\0';
    }
    ir_patch_scan_all(reg);
}

/* =========================================================================
 * Dynamic OpenGL RGBA8 Atlas Texture Builder (Supports Live Hot-Reload!)
 * ========================================================================= */

static bool ir_patch_upload_atlas_gl(const IRPatchRegistry* reg, GLuint* ioTex) {
    if (!reg || !ioTex || reg->count <= 0) return false;

    int atlasW = IR_PATCH_ATLAS_COLS * IR_PATCH_TILE_W;
    int atlasH = reg->atlasRows * IR_PATCH_TILE_H;
    size_t totalPx = (size_t)atlasW * (size_t)atlasH;
    uint8_t* rgba = (uint8_t*)calloc(totalPx, 4u);
    if (!rgba) return false;

    for (int p = 0; p < reg->count; ++p) {
        int col = p % IR_PATCH_ATLAS_COLS;
        int row = p / IR_PATCH_ATLAS_COLS;
        int dx0 = col * IR_PATCH_TILE_W;
        int dy0 = row * IR_PATCH_TILE_H;
        const uint8_t* tileRgba = reg->entries[p].tileRgba;
        for (int y = 0; y < IR_PATCH_TILE_H; ++y) {
            uint8_t* dstRow = rgba + ((size_t)(dy0 + y) * (size_t)atlasW + (size_t)dx0) * 4u;
            const uint8_t* srcRow = tileRgba + (size_t)y * IR_PATCH_TILE_W * 4u;
            memcpy(dstRow, srcRow, (size_t)IR_PATCH_TILE_W * 4u);
        }
    }

    GLint prevTex2D = 0, prevAlign = 4;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex2D);
    glGetIntegerv(GL_UNPACK_ALIGNMENT,   &prevAlign);

    if (*ioTex == 0) {
        glGenTextures(1, ioTex);
    }
    glBindTexture(GL_TEXTURE_2D, *ioTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, atlasW, atlasH, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);

    glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex2D);
    free(rgba);
    return true;
}

#endif /* IR_PATCH_SYSTEM_H */
