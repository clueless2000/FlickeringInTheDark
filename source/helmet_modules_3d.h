/*
 * helmet_modules_3d.h
 *
 * 1:1 real-life scale procedural 3D helmet module shells & OpenGL 3.3 Core shaders
 * for "Flickering in the Dark" (Realistic Helmet IR).
 *
 * Modules (local origin = underside Velcro center at y = 0; +Y = outward helmet normal,
 *          +Z = longitudinal axis along helmet centerline / flank tangent, +X = right):
 *   - SHELL_VLITE    : S&S Precision V-Lite       (108 x 25 x 11 mm, curved silicone + bands + switch)
 *   - SHELL_HELSTAR6 : Core Survival HEL-STAR 6   ( 86 x 56 x 34 mm, smoked dome + ribbed spine + 4 LEDs)
 *   - SHELL_MS2000   : ACR MS-2000(M) Strobe      (114 x 56 x 28 mm, housing + silver slider + IR hood)
 */

#ifndef HELMET_MODULES_3D_H
#define HELMET_MODULES_3D_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
    SHELL_NONE     = 0,
    SHELL_VLITE    = 1,
    SHELL_HELSTAR6 = 2,
    SHELL_MS2000   = 3,
    SHELL_COUNT    = 4
};

static const char* const k_shellNames[SHELL_COUNT] = {
    "None (Light Only)",
    "S&S Precision V-Lite",
    "Core Survival HEL-STAR 6",
    "ACR MS-2000(M) Strobe"
};

static const char* const k_shellShortNames[SHELL_COUNT] = {
    "None",
    "V-Lite",
    "HEL-STAR 6",
    "MS-2000"
};

static const char* const k_shellSpecNotes[SHELL_COUNT] = {
    "Light emitter only (ideal if .khm already has a 3D strobe)",
    "1:1 Replica: 108 x 25 x 11 mm (curved silicone + Velcro bands)",
    "1:1 Replica: 86 x 56 x 34 mm (smoked dome + 4 internal LEDs)",
    "1:1 Replica: 114 x 56 x 28 mm (body + slider + IR shield dome)"
};

/* Material IDs encoded per vertex for the 3D shell shader */
enum {
    SMAT_BODY_FRAME    = 0, /* User-customizable body / Velcro frame RGB */
    SMAT_TRANSLUCENT   = 1, /* Frosted silicone (V-Lite) or smoked polycarbonate dome (Hel-Star/MS2000) */
    SMAT_ACCENT_SWITCH = 2, /* V-Lite colored PCB / switch button (matches LED channel RGB) */
    SMAT_DARK_HARDWARE = 3, /* Black switch track, knurled cap, IR hood, dark internal spine */
    SMAT_METALLIC      = 4, /* Brushed silver slider plate (MS-2000) / rear ID tag (Hel-Star) */
    SMAT_LED_EMITTER   = 5  /* Internal LED diodes / xenon tube (pure emissive when ON) */
};

typedef struct ShellVert {
    float px, py, pz;
    float nx, ny, nz;
    float matId;
    float glowWeight;
} ShellVert;

typedef struct ShellMeshBuf {
    ShellVert* verts;
    int        count;
    int        cap;
} ShellMeshBuf;

static void smb_push_vert(ShellMeshBuf* b, float px, float py, float pz,
                          float nx, float ny, float nz, int matId, float glowW) {
    if (b->count >= b->cap) {
        int ncap = (b->cap == 0) ? 512 : (b->cap * 2);
        ShellVert* nv = (ShellVert*)realloc(b->verts, (size_t)ncap * sizeof(ShellVert));
        if (!nv) return;
        b->verts = nv;
        b->cap   = ncap;
    }
    float len = sqrtf(nx * nx + ny * ny + nz * nz);
    if (len > 1e-5f) {
        nx /= len; ny /= len; nz /= len;
    } else {
        nx = 0.0f; ny = 1.0f; nz = 0.0f;
    }
    ShellVert* v = &b->verts[b->count++];
    v->px = px; v->py = py; v->pz = pz;
    v->nx = nx; v->ny = ny; v->nz = nz;
    v->matId = (float)matId;
    v->glowWeight = glowW;
}

static void smb_push_tri_flat(ShellMeshBuf* b,
                              float ax, float ay, float az,
                              float bx, float by, float bz,
                              float cx, float cy, float cz,
                              int matId, float ga, float gb, float gc) {
    float ux = bx - ax, uy = by - ay, uz = bz - az;
    float vx = cx - ax, vy = cy - ay, vz = cz - az;
    float nx = uy * vz - uz * vy;
    float ny = uz * vx - ux * vz;
    float nz = ux * vy - uy * vx;
    smb_push_vert(b, ax, ay, az, nx, ny, nz, matId, ga);
    smb_push_vert(b, bx, by, bz, nx, ny, nz, matId, gb);
    smb_push_vert(b, cx, cy, cz, nx, ny, nz, matId, gc);
}

static void smb_push_quad_flat(ShellMeshBuf* b,
                               float ax, float ay, float az,
                               float bx, float by, float bz,
                               float cx, float cy, float cz,
                               float dx, float dy, float dz,
                               int matId, float ga, float gb, float gc, float gd) {
    smb_push_tri_flat(b, ax, ay, az, bx, by, bz, cx, cy, cz, matId, ga, gb, gc);
    smb_push_tri_flat(b, ax, ay, az, cx, cy, cz, dx, dy, dz, matId, ga, gc, gd);
}

/* Axis-aligned (or Y-curved) box helper: x in [x0,x1], y in [y0,y1], z in [z0,z1] */
static void smb_push_box(ShellMeshBuf* b,
                         float x0, float y0, float z0,
                         float x1, float y1, float z1,
                         int matId, float glowW) {
    /* +Y top */
    smb_push_quad_flat(b, x0, y1, z1, x1, y1, z1, x1, y1, z0, x0, y1, z0, matId, glowW, glowW, glowW, glowW);
    /* -Y bottom */
    smb_push_quad_flat(b, x0, y0, z0, x1, y0, z0, x1, y0, z1, x0, y0, z1, matId, glowW, glowW, glowW, glowW);
    /* +X right */
    smb_push_quad_flat(b, x1, y0, z1, x1, y0, z0, x1, y1, z0, x1, y1, z1, matId, glowW, glowW, glowW, glowW);
    /* -X left */
    smb_push_quad_flat(b, x0, y0, z0, x0, y0, z1, x0, y1, z1, x0, y1, z0, matId, glowW, glowW, glowW, glowW);
    /* +Z back */
    smb_push_quad_flat(b, x0, y0, z1, x1, y0, z1, x1, y1, z1, x0, y1, z1, matId, glowW, glowW, glowW, glowW);
    /* -Z front */
    smb_push_quad_flat(b, x1, y0, z0, x0, y0, z0, x0, y1, z0, x1, y1, z0, matId, glowW, glowW, glowW, glowW);
}

/* Push a small smooth ellipsoid (LED capsule / circular button / rounded dome) */
static void smb_push_ellipsoid(ShellMeshBuf* b,
                               float cx, float cy, float cz,
                               float rx, float ry, float rz,
                               int latSegs, int lonSegs, bool upperHalfOnly,
                               int matId, float glowW) {
    const float pi = 3.14159265358979323846f;
    float phiMin = upperHalfOnly ? 0.0f : (-pi * 0.5f);
    float phiMax = pi * 0.5f;

    for (int i = 0; i < latSegs; ++i) {
        float p0 = phiMin + (phiMax - phiMin) * ((float)i / (float)latSegs);
        float p1 = phiMin + (phiMax - phiMin) * ((float)(i + 1) / (float)latSegs);
        float cp0 = cosf(p0), sp0 = sinf(p0);
        float cp1 = cosf(p1), sp1 = sinf(p1);

        for (int j = 0; j < lonSegs; ++j) {
            float t0 = (2.0f * pi) * ((float)j / (float)lonSegs);
            float t1 = (2.0f * pi) * ((float)(j + 1) / (float)lonSegs);
            float ct0 = cosf(t0), st0 = sinf(t0);
            float ct1 = cosf(t1), st1 = sinf(t1);

            float nx00 = cp0 * ct0, ny00 = sp0, nz00 = cp0 * st0;
            float nx10 = cp0 * ct1, ny10 = sp0, nz10 = cp0 * st1;
            float nx11 = cp1 * ct1, ny11 = sp1, nz11 = cp1 * st1;
            float nx01 = cp1 * ct0, ny01 = sp1, nz01 = cp1 * st0;

            float x00 = cx + rx * nx00, y00 = cy + ry * ny00, z00 = cz + rz * nz00;
            float x10 = cx + rx * nx10, y10 = cy + ry * ny10, z10 = cz + rz * nz10;
            float x11 = cx + rx * nx11, y11 = cy + ry * ny11, z11 = cz + rz * nz11;
            float x01 = cx + rx * nx01, y01 = cy + ry * ny01, z01 = cz + rz * nz01;

            /* Scale normals by inverse radius for true ellipsoid normals */
            float inx00 = nx00 / rx, iny00 = ny00 / ry, inz00 = nz00 / rz;
            float inx10 = nx10 / rx, iny10 = ny10 / ry, inz10 = nz10 / rz;
            float inx11 = nx11 / rx, iny11 = ny11 / ry, inz11 = nz11 / rz;
            float inx01 = nx01 / rx, iny01 = ny01 / ry, inz01 = nz01 / rz;

            smb_push_vert(b, x00, y00, z00, inx00, iny00, inz00, matId, glowW);
            smb_push_vert(b, x10, y10, z10, inx10, iny10, inz10, matId, glowW);
            smb_push_vert(b, x11, y11, z11, inx11, iny11, inz11, matId, glowW);

            smb_push_vert(b, x00, y00, z00, inx00, iny00, inz00, matId, glowW);
            smb_push_vert(b, x11, y11, z11, inx11, iny11, inz11, matId, glowW);
            smb_push_vert(b, x01, y01, z01, inx01, iny01, inz01, matId, glowW);
        }
    }
}

/* =========================================================================
 * MODULE 1: S&S Precision V-Lite (1:1 Replica — 108 x 25 x 11 mm)
 *
 * Z axis runs from -0.054 m (wide battery/switch head) to +0.054 m (tapered tail).
 * Slight downward bend along Z (-z^2 / (2 * 0.18m)) conforms naturally to curved
 * tactical helmet flanks while sitting flush at center y = 0.
 * ========================================================================= */

static float vlite_curve_y(float z) {
    /* Tactical helmet-flank ergonomic arc (~11.3mm drop at ends over 108mm, hugs R~115mm shells) */
    return -(z * z) * 4.20f;
}

static float vlite_half_width(float z) {
    /* Tapers smoothly from 12.8mm half-width (25.6mm) at head down to 9.2mm (18.4mm) at tail */
    float t = (z + 0.054f) / 0.108f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return 0.0128f * (1.0f - t) + 0.0092f * t;
}

static float vlite_top_height(float z) {
    /* Slightly thicker at the battery/switch housing (11.5mm) tapering to 9.2mm at tail */
    float t = (z + 0.054f) / 0.108f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return 0.0115f * (1.0f - t) + 0.0092f * t;
}

static void smb_push_vlite_curved_band(ShellMeshBuf* b, float z0, float z1,
                                       float extraW, float extraH, int matId, float glowW) {
    const int segs = 3;
    for (int i = 0; i < segs; ++i) {
        float za = z0 + (z1 - z0) * ((float)i / (float)segs);
        float zb = z0 + (z1 - z0) * ((float)(i + 1) / (float)segs);
        float wa = vlite_half_width(za) + extraW;
        float wb = vlite_half_width(zb) + extraW;
        float ya0 = vlite_curve_y(za) - 0.0004f;
        float yb0 = vlite_curve_y(zb) - 0.0004f;
        float ya1 = vlite_curve_y(za) + vlite_top_height(za) + extraH;
        float yb1 = vlite_curve_y(zb) + vlite_top_height(zb) + extraH;

        /* Top face */
        smb_push_quad_flat(b, -wa, ya1, za,  wa, ya1, za,  wb, yb1, zb, -wb, yb1, zb, matId, glowW, glowW, glowW, glowW);
        /* Bottom face */
        smb_push_quad_flat(b, -wa, ya0, za, -wb, yb0, zb,  wb, yb0, zb,  wa, ya0, za, matId, glowW, glowW, glowW, glowW);
        /* +X side */
        smb_push_quad_flat(b,  wa, ya0, za,  wb, yb0, zb,  wb, yb1, zb,  wa, ya1, za, matId, glowW, glowW, glowW, glowW);
        /* -X side */
        smb_push_quad_flat(b, -wa, ya0, za, -wa, ya1, za, -wb, yb1, zb, -wb, yb0, zb, matId, glowW, glowW, glowW, glowW);

        if (i == 0) {
            smb_push_quad_flat(b, -wa, ya0, za,  wa, ya0, za,  wa, ya1, za, -wa, ya1, za, matId, glowW, glowW, glowW, glowW);
        }
        if (i == segs - 1) {
            smb_push_quad_flat(b,  wb, yb0, zb, -wb, yb0, zb, -wb, yb1, zb,  wb, yb1, zb, matId, glowW, glowW, glowW, glowW);
        }
    }
}

static void build_shell_vlite(ShellMeshBuf* b) {
    /* 1. Curved translucent frosted silicone diffuser body (108mm length, chamfered cross-section) */
    const int nZ = 14;
    const float zStart = -0.052f;
    const float zEnd   =  0.052f;
    /* 6-point beveled cross-section profile (u in [-1,1], v in [0,1]) */
    const float profU[6] = { -0.92f, -1.00f, -0.78f,  0.78f,  1.00f,  0.92f };
    const float profV[6] = {  0.08f,  0.62f,  1.00f,  1.00f,  0.62f,  0.08f };

    for (int iz = 0; iz < nZ; ++iz) {
        float za = zStart + (zEnd - zStart) * ((float)iz / (float)nZ);
        float zb = zStart + (zEnd - zStart) * ((float)(iz + 1) / (float)nZ);
        float wa = vlite_half_width(za);
        float wb = vlite_half_width(zb);
        float ha = vlite_top_height(za);
        float hb = vlite_top_height(zb);
        float ca = vlite_curve_y(za);
        float cb = vlite_curve_y(zb);

        /* Internal LED sits around z = -0.014m right below the V-Lite collar; glow diffuses down tail */
        float da = fabsf(za - (-0.012f));
        float db = fabsf(zb - (-0.012f));
        float ga = 0.42f + 0.58f * expf(-da * da * 520.0f);
        float gb = 0.42f + 0.58f * expf(-db * db * 520.0f);
        /* Slightly softer glow behind the battery/switch housing */
        if (za < -0.025f) ga *= 0.65f;
        if (zb < -0.025f) gb *= 0.65f;

        for (int p = 0; p < 5; ++p) {
            float x00 = profU[p]     * wa, y00 = ca + profV[p]     * ha;
            float x10 = profU[p + 1] * wa, y10 = ca + profV[p + 1] * ha;
            float x11 = profU[p + 1] * wb, y11 = cb + profV[p + 1] * hb;
            float x01 = profU[p]     * wb, y01 = cb + profV[p]     * hb;
            smb_push_quad_flat(b, x00, y00, za, x01, y01, zb, x11, y11, zb, x10, y10, za,
                               SMAT_TRANSLUCENT, ga, gb, gb, ga);
        }
        /* Underside silicone base */
        smb_push_quad_flat(b, -0.92f * wa, ca + 0.08f * ha, za,
                               0.92f * wa, ca + 0.08f * ha, za,
                               0.92f * wb, cb + 0.08f * hb, zb,
                              -0.92f * wb, cb + 0.08f * hb, zb,
                           SMAT_TRANSLUCENT, ga, ga, gb, gb);
    }

    /* End caps of silicone body */
    {
        float w0 = vlite_half_width(zStart), h0 = vlite_top_height(zStart), c0 = vlite_curve_y(zStart);
        smb_push_quad_flat(b, -0.90f * w0, c0 + 0.08f * h0, zStart,
                               0.90f * w0, c0 + 0.08f * h0, zStart,
                               0.78f * w0, c0 + 1.00f * h0, zStart,
                              -0.78f * w0, c0 + 1.00f * h0, zStart,
                           SMAT_TRANSLUCENT, 0.45f, 0.45f, 0.45f, 0.45f);
        float w1 = vlite_half_width(zEnd), h1 = vlite_top_height(zEnd), c1 = vlite_curve_y(zEnd);
        smb_push_quad_flat(b,  0.90f * w1, c1 + 0.08f * h1, zEnd,
                              -0.90f * w1, c1 + 0.08f * h1, zEnd,
                              -0.78f * w1, c1 + 1.00f * h1, zEnd,
                               0.78f * w1, c1 + 1.00f * h1, zEnd,
                           SMAT_TRANSLUCENT, 0.45f, 0.45f, 0.45f, 0.45f);
    }

    /* 2. Velcro backing plate running underneath the silicone strip (Body Frame color) */
    for (int iz = 0; iz < 8; ++iz) {
        float za = -0.054f + 0.108f * ((float)iz / 8.0f);
        float zb = -0.054f + 0.108f * ((float)(iz + 1) / 8.0f);
        float wa = vlite_half_width(za) + 0.0012f;
        float wb = vlite_half_width(zb) + 0.0012f;
        float ca = vlite_curve_y(za);
        float cb = vlite_curve_y(zb);
        smb_push_quad_flat(b, -wa, ca + 0.0014f, za, -wb, cb + 0.0014f, zb, wb, cb + 0.0014f, zb, wa, ca + 0.0014f, za,
                           SMAT_BODY_FRAME, 0.0f, 0.0f, 0.0f, 0.0f);
        smb_push_quad_flat(b, -wa, ca - 0.0005f, za, wa, ca - 0.0005f, za, wb, cb - 0.0005f, zb, -wb, cb - 0.0005f, zb,
                           SMAT_BODY_FRAME, 0.0f, 0.0f, 0.0f, 0.0f);
    }

    /* 3. Retaining Sleeve Collar Bands (exact S&S V-Lite 3-band layout from reference photos) */
    /* Top battery-end retaining lip (-54mm .. -46mm) */
    smb_push_vlite_curved_band(b, -0.054f, -0.046f, 0.0018f, 0.0018f, SMAT_BODY_FRAME, 0.0f);
    /* Wide middle "V-Lite" embossed collar (-27mm .. -16mm) */
    smb_push_vlite_curved_band(b, -0.027f, -0.016f, 0.0020f, 0.0022f, SMAT_BODY_FRAME, 0.0f);
    /* Narrow rear tail retaining strap (+34mm .. +42mm) */
    smb_push_vlite_curved_band(b,  0.034f,  0.042f, 0.0018f, 0.0018f, SMAT_BODY_FRAME, 0.0f);

    /* Top lanyard attachment tab (-60mm .. -54mm) */
    {
        float c0 = vlite_curve_y(-0.056f);
        smb_push_box(b, -0.0075f, c0 + 0.0005f, -0.0595f,
                         0.0075f, c0 + 0.0052f, -0.0535f,
                     SMAT_BODY_FRAME, 0.0f);
    }

    /* 4. Colored PCB / Circular Power Button visible inside upper window (-45mm .. -28mm) */
    {
        float cz = -0.0365f;
        float cy = vlite_curve_y(cz);
        /* Rectangular colored PCB plate sitting inside the clear silicone window */
        smb_push_box(b, -0.0095f, cy + 0.0035f, -0.0445f,
                         0.0095f, cy + 0.0112f, -0.0285f,
                     SMAT_ACCENT_SWITCH, 0.18f);
        /* Tactile circular power button dome */
        smb_push_ellipsoid(b, 0.0f, cy + 0.0110f, cz,
                           0.0058f, 0.0018f, 0.0058f, 4, 10, true,
                           SMAT_ACCENT_SWITCH, 0.25f);
    }

    /* 5. Internal LED Emitter Bulb recessed cleanly inside the silicone below the "V-Lite" collar */
    {
        float cz = -0.010f;
        float cy = vlite_curve_y(cz) + 0.0074f;
        smb_push_ellipsoid(b, 0.0f, cy, cz,
                           0.0028f, 0.0024f, 0.0045f, 4, 8, false,
                           SMAT_LED_EMITTER, 1.0f);
    }
}

/* =========================================================================
 * MODULE 2: Core Survival HEL-STAR 6 (1:1 Replica — 86 x 56 x 34 mm)
 *
 * Z axis runs from -0.043 m (front latch nose) to +0.043 m (rear 0/1/2 mode switch).
 * Width X = +/-0.028 m (56 mm), Height Y = 0 .. 0.034 m (34 mm).
 * ========================================================================= */

static float helstar_half_width(float z) {
    /* Tapered aerodynamic oval-rectangle footprint: widest at middle (28mm), rounded ends */
    float zn = z / 0.043f;
    if (zn < -1.0f) zn = -1.0f;
    if (zn >  1.0f) zn =  1.0f;
    /* Slightly fuller at rear switch end (+Z), sleeker toward nose (-Z) */
    float bias = (zn < 0.0f) ? (1.0f - 0.12f * (-zn)) : (1.0f - 0.05f * zn);
    float s = 1.0f - zn * zn * 0.72f;
    if (s < 0.12f) s = 0.12f;
    return 0.0280f * sqrtf(s) * bias;
}

static float helstar_dome_height(float x, float z) {
    /* Smooth snag-resistant curved polycarbonate dome peaking at 34mm center */
    float hw = helstar_half_width(z);
    if (hw < 0.004f) hw = 0.004f;
    float xn = x / hw;
    float zn = z / 0.041f;
    float r2 = xn * xn * 0.92f + zn * zn * 0.88f;
    if (r2 >= 1.0f) return 0.010f;
    return 0.010f + 0.024f * powf(1.0f - r2, 0.56f);
}

static void build_shell_helstar6(ShellMeshBuf* b) {
    /* 1. Contoured Tan/Custom Velcro Baseplate Skirt (y = 0 .. 11mm) */
    const int nZ = 14;
    for (int iz = 0; iz < nZ; ++iz) {
        float za = -0.0425f + 0.085f * ((float)iz / (float)nZ);
        float zb = -0.0425f + 0.085f * ((float)(iz + 1) / (float)nZ);
        float wa = helstar_half_width(za);
        float wb = helstar_half_width(zb);
        float ya0 = -(za * za) * 3.4f;
        float yb0 = -(zb * zb) * 3.4f;
        float ya1 = -(za * za) * 1.4f + 0.0105f;
        float yb1 = -(zb * zb) * 1.4f + 0.0105f;

        /* Side skirt walls (+X and -X) */
        smb_push_quad_flat(b,  wa, ya0, za,  wb, yb0, zb,  wb, yb1, zb,  wa, ya1, za, SMAT_BODY_FRAME, 0,0,0,0);
        smb_push_quad_flat(b, -wa, ya0, za, -wa, ya1, za, -wb, yb1, zb, -wb, yb0, zb, SMAT_BODY_FRAME, 0,0,0,0);
        /* Flat top deck inside baseplate */
        smb_push_quad_flat(b, -wa, ya1, za, -wb, yb1, zb,  wb, yb1, zb,  wa, ya1, za, SMAT_DARK_HARDWARE, 0,0,0,0);
        /* Bottom Velcro plate */
        smb_push_quad_flat(b, -wa, ya0, za,  wa, ya0, za,  wb, yb0, zb, -wb, yb0, zb, SMAT_BODY_FRAME, 0,0,0,0);
    }

    /* 2. Front Sliding Battery/Lock Latch (-43mm .. -33mm, raised lip matching Image 3 top) */
    smb_push_box(b, -0.0085f, 0.008f, -0.0435f,  0.0085f, 0.0235f, -0.0325f, SMAT_BODY_FRAME, 0.0f);
    smb_push_box(b, -0.0060f, 0.022f, -0.0445f,  0.0060f, 0.0270f, -0.0375f, SMAT_BODY_FRAME, 0.0f);

    /* 3. Rear 0/1/2 Mode Toggle Housing + Sliding Switch Detent + White ID Tag ("A09") */
    /* Main rear bezel housing */
    smb_push_box(b, -0.0215f, 0.002f,  0.0315f,  0.0215f, 0.0205f,  0.0425f, SMAT_BODY_FRAME, 0.0f);
    /* Dark recessed switch channel */
    smb_push_box(b, -0.0145f, 0.007f,  0.0380f,  0.0145f, 0.0175f,  0.0432f, SMAT_DARK_HARDWARE, 0.0f);
    /* Protruding angled toggle thumb switch in center */
    smb_push_box(b, -0.0042f, 0.008f,  0.0390f,  0.0042f, 0.0185f,  0.0462f, SMAT_BODY_FRAME, 0.0f);
    /* Small white/silver unit ID label patch ("A09") on lower rear face */
    smb_push_box(b, -0.0085f, 0.0025f, 0.0420f,  0.0085f, 0.0072f,  0.0436f, SMAT_METALLIC, 0.0f);

    /* 4. Molded Center Spine Ribs (cleanly contoured along the dome crown, zero clipping) */
    const int nRibs = 7;
    for (int r = 0; r < nRibs; ++r) {
        float rz = -0.022f + 0.044f * ((float)r / (float)(nRibs - 1));
        float rh = helstar_dome_height(0.0095f, rz) + 0.0005f;
        smb_push_box(b, -0.0095f, rh - 0.0020f, rz - 0.0018f,
                         0.0095f, rh,           rz + 0.0018f,
                     SMAT_DARK_HARDWARE, 0.14f);
    }

    /* 5. Smoked Translucent Aerodynamic Dome (smooth analytical vertex normals!) */
    const int dZ = 14;
    const int dX = 14;
    const float ledPos[4][3] = {
        { -0.0165f, 0.0205f, -0.0145f },
        {  0.0165f, 0.0205f, -0.0145f },
        { -0.0175f, 0.0195f,  0.0145f },
        {  0.0175f, 0.0195f,  0.0145f }
    };

    for (int iz = 0; iz < dZ; ++iz) {
        float za = -0.038f + 0.072f * ((float)iz / (float)dZ);
        float zb = -0.038f + 0.072f * ((float)(iz + 1) / (float)dZ);
        float wa = helstar_half_width(za) * 0.96f;
        float wb = helstar_half_width(zb) * 0.96f;

        for (int ix = 0; ix < dX; ++ix) {
            float ua = -1.0f + 2.0f * ((float)ix / (float)dX);
            float ub = -1.0f + 2.0f * ((float)(ix + 1) / (float)dX);

            float pts[4][3] = {
                { ua * wa, helstar_dome_height(ua * wa, za), za },
                { ub * wa, helstar_dome_height(ub * wa, za), za },
                { ub * wb, helstar_dome_height(ub * wb, zb), zb },
                { ua * wb, helstar_dome_height(ua * wb, zb), zb }
            };
            float nrm[4][3];
            float gW[4];
            const float eps = 0.0015f;
            for (int k = 0; k < 4; ++k) {
                float px = pts[k][0], pz = pts[k][2];
                float dhdx = (helstar_dome_height(px + eps, pz) - helstar_dome_height(px - eps, pz)) / (2.0f * eps);
                float dhdz = (helstar_dome_height(px, pz + eps) - helstar_dome_height(px, pz - eps)) / (2.0f * eps);
                nrm[k][0] = -dhdx;
                nrm[k][1] =  1.0f;
                nrm[k][2] = -dhdz;

                float best = 0.20f;
                for (int l = 0; l < 4; ++l) {
                    float dx = pts[k][0] - ledPos[l][0];
                    float dy = pts[k][1] - ledPos[l][1];
                    float dz = pts[k][2] - ledPos[l][2];
                    float d2 = dx * dx + dy * dy + dz * dz;
                    float w  = 0.20f + 0.80f * expf(-d2 * 5200.0f);
                    if (w > best) best = w;
                }
                gW[k] = best;
            }

            /* Two smooth-shaded triangles (0-3-2 and 0-2-1) */
            smb_push_vert(b, pts[0][0], pts[0][1], pts[0][2], nrm[0][0], nrm[0][1], nrm[0][2], SMAT_TRANSLUCENT, gW[0]);
            smb_push_vert(b, pts[3][0], pts[3][1], pts[3][2], nrm[3][0], nrm[3][1], nrm[3][2], SMAT_TRANSLUCENT, gW[3]);
            smb_push_vert(b, pts[2][0], pts[2][1], pts[2][2], nrm[2][0], nrm[2][1], nrm[2][2], SMAT_TRANSLUCENT, gW[2]);

            smb_push_vert(b, pts[0][0], pts[0][1], pts[0][2], nrm[0][0], nrm[0][1], nrm[0][2], SMAT_TRANSLUCENT, gW[0]);
            smb_push_vert(b, pts[2][0], pts[2][1], pts[2][2], nrm[2][0], nrm[2][1], nrm[2][2], SMAT_TRANSLUCENT, gW[2]);
            smb_push_vert(b, pts[1][0], pts[1][1], pts[1][2], nrm[1][0], nrm[1][1], nrm[1][2], SMAT_TRANSLUCENT, gW[1]);
        }
    }

    /* 6. 4 Recessed Internal LED Emitters (flush with dome contour, 2 left + 2 right) */
    for (int l = 0; l < 4; ++l) {
        float lx = ledPos[l][0];
        float lz = ledPos[l][2];
        float ly = helstar_dome_height(lx, lz) - 0.0004f;
        smb_push_ellipsoid(b, lx, ly, lz,
                           0.0042f, 0.0018f, 0.0052f, 4, 8, false,
                           SMAT_LED_EMITTER, 1.0f);
    }
}

/* =========================================================================
 * MODULE 3: ACR MS-2000(M) Distress Marker / IR Strobe (1:1 — 114 x 56 x 28 mm)
 *
 * Mounted flat on helmet rear-crown:
 *   Z = -0.057 m (top strobe dome + IR shield head) .. +0.057 m (knurled battery cap)
 *   X = +/-0.028 m (56 mm width)
 *   Y = 0 .. 0.028 m (28 mm thickness)
 * ========================================================================= */

static void build_shell_ms2000(ShellMeshBuf* b) {
    /* 1. Main OD Green / Custom Military Battery Casing (z = -0.020 .. +0.044 m, w = 52mm, h = 25mm) */
    smb_push_box(b, -0.0255f, -0.0022f, -0.020f,  0.0255f, 0.0245f,  0.044f, SMAT_BODY_FRAME, 0.0f);
    /* Chamfered top edge highlight ridge */
    smb_push_box(b, -0.0235f, 0.0245f, -0.018f, 0.0235f, 0.0262f,  0.042f, SMAT_BODY_FRAME, 0.0f);

    /* 2. Black Recessed Center ON/OFF Switch Track + Brushed Silver Slider Plate + Ribbed Thumb Actuator */
    /* Raised black switch guide frame */
    smb_push_box(b, -0.0092f, 0.0240f, -0.011f,  0.0092f, 0.0282f,  0.046f, SMAT_DARK_HARDWARE, 0.0f);
    /* Brushed aluminum silver center slider plate (signature metallic detail from Image 4!) */
    smb_push_box(b, -0.0056f, 0.0276f, -0.002f,  0.0056f, 0.0294f,  0.016f, SMAT_METALLIC, 0.0f);
    /* Ribbed black thumb actuator block right below the silver plate */
    smb_push_box(b, -0.0058f, 0.0274f,  0.016f,  0.0058f, 0.0308f,  0.034f, SMAT_DARK_HARDWARE, 0.0f);

    /* 3. Black Lower Battery Compartment Step-Down & Knurled Thumbwheel Cap (z = +0.044 .. +0.057 m) */
    smb_push_box(b, -0.0225f, 0.001f,  0.044f,   0.0225f, 0.0230f,  0.055f, SMAT_DARK_HARDWARE, 0.0f);
    /* Protruding circular knurled battery lock screw at very bottom */
    smb_push_box(b, -0.0115f, 0.003f,  0.054f,   0.0115f, 0.0210f,  0.0575f, SMAT_DARK_HARDWARE, 0.0f);

    /* 4. Upper Wider Protective Strobe Head Bezel Collar (z = -0.048 .. -0.020 m, w = 56mm, h = 28mm) */
    smb_push_box(b, -0.0280f, 0.000f, -0.047f,   0.0280f, 0.0278f, -0.020f, SMAT_BODY_FRAME, 0.0f);
    /* Black warning placard plate on top face of bezel ("WARNING DO NOT EXTEND SHIELD FOR I.R. OPERATION") */
    smb_push_box(b, -0.0225f, 0.0272f, -0.044f,  0.0225f, 0.0288f, -0.024f, SMAT_DARK_HARDWARE, 0.0f);

    /* 5. Flip-Up Black IR Filter Shield Side Rails & Curved Black IR Hood Tip (z = -0.057 .. -0.047 m) */
    /* Side hinge bosses of the sliding IR shield */
    smb_push_box(b, -0.0294f, 0.008f, -0.042f,  -0.0272f, 0.022f,  -0.026f, SMAT_DARK_HARDWARE, 0.0f);
    smb_push_box(b,  0.0272f, 0.008f, -0.042f,   0.0294f, 0.022f,  -0.026f, SMAT_DARK_HARDWARE, 0.0f);
    /* Dark translucent IR dome / strobe diffuser projecting from the head end */
    smb_push_ellipsoid(b, 0.0f, 0.0145f, -0.047f,
                       0.0250f, 0.0135f, 0.0105f, 5, 12, false,
                       SMAT_TRANSLUCENT, 1.0f);
    /* Internal bright xenon flash tube window along the top crest of the strobe head */
    smb_push_ellipsoid(b, 0.0f, 0.0245f, -0.0495f,
                       0.0180f, 0.0055f, 0.0062f, 4, 10, false,
                       SMAT_LED_EMITTER, 1.0f);
}

/* Return the exact local-space coordinates (in meters) of the module's internal light source
 * so Pass 2 (SDF additive bloom & flare) locks 1:1 onto the internal emitter! */
static void get_shell_internal_light_local(int shellModel, float* ox, float* oy, float* oz) {
    switch (shellModel) {
        case SHELL_VLITE:
            /* Inside the translucent frosted silicone diffuser just ahead of the LED diode */
            *ox = 0.0f; *oy = 0.0105f; *oz = 0.004f;
            break;
        case SHELL_HELSTAR6:
            /* Inside the upper center of the smoked polycarbonate dome */
            *ox = 0.0f; *oy = 0.0285f; *oz = 0.000f;
            break;
        case SHELL_MS2000:
            /* Centered inside the top xenon strobe head dome */
            *ox = 0.0f; *oy = 0.0240f; *oz = -0.0485f;
            break;
        default:
            *ox = 0.0f; *oy = 0.0f; *oz = 0.0f;
            break;
    }
}

/* =========================================================================
 * OpenGL 3.3 Core (#version 140) 3D Physical Module Shell Shaders
 *
 * Uses DK2's exact row-major view/proj convention: (vec4(wp, 1.0) * uView) * uProj.
 * Renders depth-tested physical hardware + internal translucent subsurface glow
 * driven directly by the channel's live pulse & RGB color!
 * ========================================================================= */

static const char* const k_shellVertSrc =
    "#version 140\n"
    "in vec3 inPos;\n"
    "in vec3 inNorm;\n"
    "in vec2 inMatGlow;\n"
    "uniform mat4 uView;\n"
    "uniform mat4 uProj;\n"
    "uniform vec3 uOrigin;\n"
    "uniform vec3 uAxisX;\n"
    "uniform vec3 uAxisY;\n"
    "uniform vec3 uAxisZ;\n"
    "uniform float uScale;\n"
    "out vec3 vWorldPos;\n"
    "out vec3 vWorldNorm;\n"
    "out float vMatId;\n"
    "out float vGlowW;\n"
    "void main() {\n"
    "    vec3 p = inPos * uScale;\n"
    "    vec3 wp = uOrigin + uAxisX * p.x + uAxisY * p.y + uAxisZ * p.z;\n"
    "    vec3 wn = normalize(uAxisX * inNorm.x + uAxisY * inNorm.y + uAxisZ * inNorm.z);\n"
    "    vWorldPos  = wp;\n"
    "    vWorldNorm = wn;\n"
    "    vMatId     = inMatGlow.x;\n"
    "    vGlowW     = inMatGlow.y;\n"
    "    gl_Position = (vec4(wp, 1.0) * uView) * uProj;\n"
    "}\n";

static const char* const k_shellFragSrc =
    "#version 140\n"
    "in vec3 vWorldPos;\n"
    "in vec3 vWorldNorm;\n"
    "in float vMatId;\n"
    "in float vGlowW;\n"
    "uniform vec3 uCamPos;\n"
    "uniform vec3 uBodyColor;\n"
    "uniform vec3 uLightColor;\n"
    "uniform vec4 uShellParams;\n" /* x=pulse, y=nightFactor(0..1), z=isVisible(0/1), w=shellModel */
    "out vec4 outFragColor0;\n"
    "void main() {\n"
    "    vec3 N = normalize(vWorldNorm);\n"
    "    if (!gl_FrontFacing) N = -N;\n"
    "    vec3 V = normalize(uCamPos - vWorldPos);\n"
    "    int  matId  = int(vMatId + 0.5);\n"
    "    float pulse = uShellParams.x;\n"
    "    float night = uShellParams.y;\n"
    "    float isVis = uShellParams.z;\n"
    "    int   model = int(uShellParams.w + 0.5);\n"
    "\n"
    "    /* Tactical world-space lighting (bright overhead sun in day, muted moonlight at night) */\n"
    "    vec3 L = normalize(vec3(0.38, 0.86, 0.34));\n"
    "    vec3 H = normalize(L + V);\n"
    "    float ndl = max(dot(N, L), 0.0);\n"
    "    float ndv = max(dot(N, V), 0.0);\n"
    "    float hemi = 0.5 + 0.5 * N.y;\n"
    "    vec3 skyAmb = mix(vec3(0.46, 0.49, 0.54), vec3(0.11, 0.14, 0.19), night);\n"
    "    vec3 gndAmb = mix(vec3(0.24, 0.23, 0.21), vec3(0.06, 0.07, 0.09), night);\n"
    "    vec3 dirCol = mix(vec3(0.88, 0.85, 0.78), vec3(0.18, 0.22, 0.28), night);\n"
    "    vec3 lightSum = mix(gndAmb, skyAmb, hemi) + dirCol * ndl;\n"
    "    float fresnel = pow(1.0 - ndv, 3.0);\n"
    "\n"
    "    vec3 baseCol = uBodyColor;\n"
    "    float specPow = 24.0;\n"
    "    float specStr = 0.14;\n"
    "    vec3 emissive = vec3(0.0);\n"
    "\n"
    "    if (matId == 0) {\n"
    "        /* Matte tactical polymer / Velcro sleeve frame */\n"
    "        baseCol = uBodyColor;\n"
    "        specPow = 18.0;\n"
    "        specStr = 0.12;\n"
    "    } else if (matId == 1) {\n"
    "        /* Translucent silicone (V-Lite) or smoked polycarbonate dome (Hel-Star / MS-2000) */\n"
    "        if (model == 1) {\n"
    "            /* Frosted milky-clear silicone strip */\n"
    "            baseCol = mix(vec3(0.76, 0.80, 0.84), uBodyColor, 0.14);\n"
    "            specPow = 42.0;\n"
    "            specStr = 0.34;\n"
    "            emissive = mix(uLightColor, vec3(1.0), 0.22 * pulse) * (pulse * vGlowW * 1.45);\n"
    "        } else {\n"
    "            /* Smoked tinted polycarbonate dome (Hel-Star 6 / MS-2000) */\n"
    "            baseCol = mix(vec3(0.12, 0.14, 0.15), uBodyColor * 0.30, 0.35);\n"
    "            specPow = 72.0;\n"
    "            specStr = 0.55;\n"
    "            emissive = mix(uLightColor, vec3(1.0), 0.30 * pulse) * (pulse * vGlowW * 1.35);\n"
    "        }\n"
    "        /* Subtle specular rim catches light on translucent curved dome/silicone */\n"
    "        lightSum += vec3(fresnel * mix(0.28, 0.09, night));\n"
    "    } else if (matId == 2) {\n"
    "        /* V-Lite colored circuit / switch dome (colored for visible, dark slate for IR) */\n"
    "        baseCol = mix(vec3(0.16, 0.18, 0.20), uLightColor * 0.82, isVis);\n"
    "        specPow = 36.0;\n"
    "        specStr = 0.24;\n"
    "        emissive = uLightColor * (pulse * vGlowW * 0.55);\n"
    "    } else if (matId == 3) {\n"
    "        /* Dark matte hardware (switch tracks, knurled cap, IR hood, internal spine) */\n"
    "        baseCol = (model == 2) ? (uBodyColor * 0.34) : vec3(0.085, 0.090, 0.096);\n"
    "        specPow = 22.0;\n"
    "        specStr = 0.16;\n"
    "        emissive = uLightColor * (pulse * vGlowW * 0.35);\n"
    "    } else if (matId == 4) {\n"
    "        /* Brushed metallic slider (MS-2000) / crisp unit ID tag (Hel-Star 6) */\n"
    "        baseCol = vec3(0.76, 0.79, 0.82);\n"
    "        specPow = 64.0;\n"
    "        specStr = 0.55;\n"
    "    } else {\n"
    "        /* matId == 5: Internal LED diodes / xenon flash emitter */\n"
    "        baseCol = mix(vec3(0.22, 0.24, 0.26), uLightColor * 0.45, 0.40);\n"
    "        specPow = 64.0;\n"
    "        specStr = 0.35;\n"
    "        vec3 hot = mix(uLightColor, vec3(1.0, 1.0, 1.0), clamp(pulse * 0.72, 0.0, 0.85));\n"
    "        emissive = hot * (pulse * 2.40);\n"
    "    }\n"
    "\n"
    "    float spec = pow(max(dot(N, H), 0.0), specPow) * specStr * mix(1.0, 0.30, night);\n"
    "    vec3 col = baseCol * lightSum + vec3(spec) + emissive;\n"
    "    outFragColor0 = vec4(col, 1.0);\n"
    "}\n";

#endif /* HELMET_MODULES_3D_H */
