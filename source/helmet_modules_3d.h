/*
 * helmet_modules_3d.h
 *
 * 1:1 real-life scale procedural 3D helmet module shells & OpenGL 3.3 Core shaders
 * for "Flickering in the Dark" (Realistic Helmet IR).
 *
 * Two-Pass Optical Architecture (stored contiguously per mesh VBO):
 *   - Pass 1A (Opaque, depth-write ON): Matte micro-textured tactical polymer housing/frame,
 *     dark hardware, brushed steel/aluminum, internal green fiberglass PCB, copper/gold contacts,
 *     metallic parabolic reflector cups, CR123A/CR2032 batteries, and internal LED emitter dies.
 *   - Pass 1B (Semi-Translucent, depth-test ON / depth-write OFF / alpha-blended, CCW front-face):
 *     Frosted silicone / smoked polycarbonate / crystal-clear optical domes & light windows that
 *     reveal the internal electronics beneath while catching Fresnel rim speculars & subsurface glow.
 *
 * Scene Lighting Integration:
 *   - Renders in DK2's native linear color space (`pow(sRGB, 2.2)`) so user Body Color presets &
 *     custom RGB values reproduce vividly without chalky washout.
 *   - Samples DK2's live `uniforms` UBO (`inAmbientColors`, `inLightDir`, `inLightDirColor`,
 *     `inLightMatrix`, `inShadowSize`) and directional shadow map (`inTex7`, 3x3 PCF) so modules
 *     drop naturally into building shadows, moonlight, and sunlight right alongside the helmet!
 *
 * Modules (local origin = underside Velcro center at y = 0; +Y = outward helmet normal,
 *          +Z = longitudinal axis along helmet centerline / flank tangent, +X = right):
 *   - SHELL_VLITE     : S&S Precision V-Lite        (108 x 25 x 11 mm)
 *   - SHELL_HELSTAR6  : Core Survival HEL-STAR 6    ( 86 x 56 x 34 mm)
 *   - SHELL_MS2000    : ACR MS-2000(M) Strobe       (114 x 56 x 28 mm)
 *   - SHELL_MANTA     : S&S Precision Manta MS-0015 ( 75 x 51 x 33 mm)
 *   - SHELL_TRILOBYTE : Adventure Tactical Trilobyte( 82 x 56 x 32 mm)
 */

#ifndef HELMET_MODULES_3D_H
#define HELMET_MODULES_3D_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
    SHELL_NONE      = 0,
    SHELL_VLITE     = 1,
    SHELL_HELSTAR6  = 2,
    SHELL_MS2000    = 3,
    SHELL_MANTA     = 4,
    SHELL_TRILOBYTE = 5,
    SHELL_GLOWSTICK = 6,
    SHELL_IR_PATCH  = 7,
    SHELL_COUNT     = 8
};

static const char* const k_shellNames[SHELL_COUNT] = {
    "None (Light Only)",
    "S&S Precision V-Lite",
    "Core Survival HEL-STAR 6",
    "ACR MS-2000(M) Strobe",
    "S&S Precision Manta Strobe",
    "Adventure Tactical Trilobyte",
    "Cyalume ChemLight (Glowstick)",
    "Laser-Cut IR Velcro Patch"
};

static const char* const k_shellShortNames[SHELL_COUNT] = {
    "None",
    "V-Lite",
    "HEL-STAR 6",
    "MS-2000",
    "Manta",
    "Trilobyte",
    "Glowstick",
    "IR Patch"
};

static const char* const k_shellSpecNotes[SHELL_COUNT] = {
    "Light emitter only (ideal if .khm already has a 3D strobe)",
    "1:1 Replica: 108 x 25 x 11 mm (framed frosted silicone + coin cell/PCB)",
    "1:1 Replica: 86 x 56 x 34 mm (sculpted frame + smoked dome + 4 reflectors)",
    "1:1 Replica: 114 x 56 x 28 mm (body + silver slider + IR dome/xenon tube)",
    "1:1 Replica: 75 x 51 x 33 mm (clear dome + green PCB/CR123A + ribbed cap)",
    "1:1 Replica: 82 x 56 x 32 mm (frosted 180-deg dome + tri-lobe LED ring)",
    "1:1 Replica: 150 x 15 mm Cyalume Glowstick (adjustable length, thickness & angle)",
    "1:1 Replica: 89 x 51 x 2.8 mm Laser-Cut Cordura + SOLAS IR Patch (26 designs)"
};

/* Material IDs encoded per vertex for the 3D shell shader */
enum {
    SMAT_BODY_FRAME    = 0, /* User-customizable matte tactical polymer body / frame RGB */
    SMAT_TRANSLUCENT   = 1, /* Semi-translucent frosted silicone / smoked or clear polycarbonate window */
    SMAT_ACCENT_SWITCH = 2, /* Colored tactile switch / status button (matches LED channel RGB) */
    SMAT_DARK_HARDWARE = 3, /* Matte dark rubber/polymer switch track, knurled cap, IR hood, IC chip */
    SMAT_METALLIC      = 4, /* Brushed silver slider, reflector cups, CR123A/CR2032 cell, wire lanyard */
    SMAT_LED_EMITTER   = 5, /* Internal LED emitter dies / xenon flash tube (pure emissive when ON) */
    SMAT_PCB_GOLD      = 6, /* Internal fiberglass emerald-green/dark-slate circuit board w/ traces */
    SMAT_COPPER_GOLD   = 7  /* Warm brass/gold SMD pads, battery terminal, Manta tactile cap accent */
};

typedef struct ShellVert {
    float px, py, pz;
    float nx, ny, nz;
    float matId;
    float glowWeight;
    float ao;
} ShellVert;

typedef struct ShellMeshBuf {
    ShellVert* verts;
    int        count;
    int        cap;
    int        opaqueCount; /* [0 .. opaqueCount) = Pass 1A opaque; [opaqueCount .. count) = Pass 1B translucent */
} ShellMeshBuf;

static void smb_push_vert_ao(ShellMeshBuf* b, float px, float py, float pz,
                             float nx, float ny, float nz, int matId, float glowW, float ao) {
    if (b->count >= b->cap) {
        int ncap = (b->cap == 0) ? 1024 : (b->cap * 2);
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
    if (ao < 0.15f) ao = 0.15f;
    if (ao > 1.0f)  ao = 1.0f;
    ShellVert* v = &b->verts[b->count++];
    v->px = px; v->py = py; v->pz = pz;
    v->nx = nx; v->ny = ny; v->nz = nz;
    v->matId = (float)matId;
    v->glowWeight = glowW;
    v->ao = ao;
}

/* Push a smooth triangle with guaranteed outward CCW winding matching the average vertex normal */
static void smb_push_tri_smooth_ccw(ShellMeshBuf* b,
                                    float ax, float ay, float az, float anx, float any, float anz, float ga, float aoa,
                                    float bx, float by, float bz, float bnx, float bny, float bnz, float gb, float aob,
                                    float cx, float cy, float cz, float cnx, float cny, float cnz, float gc, float aoc,
                                    int matId) {
    float ux = bx - ax, uy = by - ay, uz = bz - az;
    float vx = cx - ax, vy = cy - ay, vz = cz - az;
    float fnx = uy * vz - uz * vy;
    float fny = uz * vx - ux * vz;
    float fnz = ux * vy - uy * vx;
    float avgNx = anx + bnx + cnx;
    float avgNy = any + bny + cny;
    float avgNz = anz + bnz + cnz;
    if (fnx * avgNx + fny * avgNy + fnz * avgNz < 0.0f) {
        smb_push_vert_ao(b, ax, ay, az, anx, any, anz, matId, ga, aoa);
        smb_push_vert_ao(b, cx, cy, cz, cnx, cny, cnz, matId, gc, aoc);
        smb_push_vert_ao(b, bx, by, bz, bnx, bny, bnz, matId, gb, aob);
    } else {
        smb_push_vert_ao(b, ax, ay, az, anx, any, anz, matId, ga, aoa);
        smb_push_vert_ao(b, bx, by, bz, bnx, bny, bnz, matId, gb, aob);
        smb_push_vert_ao(b, cx, cy, cz, cnx, cny, cnz, matId, gc, aoc);
    }
}

static void smb_push_tri_flat_ao(ShellMeshBuf* b,
                                 float ax, float ay, float az,
                                 float bx, float by, float bz,
                                 float cx, float cy, float cz,
                                 int matId, float ga, float gb, float gc,
                                 float aoa, float aob, float aoc) {
    float ux = bx - ax, uy = by - ay, uz = bz - az;
    float vx = cx - ax, vy = cy - ay, vz = cz - az;
    float nx = uy * vz - uz * vy;
    float ny = uz * vx - ux * vz;
    float nz = ux * vy - uy * vx;
    smb_push_vert_ao(b, ax, ay, az, nx, ny, nz, matId, ga, aoa);
    smb_push_vert_ao(b, bx, by, bz, nx, ny, nz, matId, gb, aob);
    smb_push_vert_ao(b, cx, cy, cz, nx, ny, nz, matId, gc, aoc);
}

static void smb_push_quad_flat_ao(ShellMeshBuf* b,
                                  float ax, float ay, float az,
                                  float bx, float by, float bz,
                                  float cx, float cy, float cz,
                                  float dx, float dy, float dz,
                                  int matId, float ga, float gb, float gc, float gd,
                                  float aoa, float aob, float aoc, float aod) {
    smb_push_tri_flat_ao(b, ax, ay, az, bx, by, bz, cx, cy, cz, matId, ga, gb, gc, aoa, aob, aoc);
    smb_push_tri_flat_ao(b, ax, ay, az, cx, cy, cz, dx, dy, dz, matId, ga, gc, gd, aoa, aoc, aod);
}

/* Axis-aligned box with vertical contact AO gradient (darker at y0, crisp at y1) */
static void smb_push_box_ao(ShellMeshBuf* b,
                            float x0, float y0, float z0,
                            float x1, float y1, float z1,
                            int matId, float glowW, float aoBot, float aoTop) {
    /* +Y top */
    smb_push_quad_flat_ao(b, x0, y1, z1, x1, y1, z1, x1, y1, z0, x0, y1, z0,
                          matId, glowW, glowW, glowW, glowW, aoTop, aoTop, aoTop, aoTop);
    /* -Y bottom */
    smb_push_quad_flat_ao(b, x0, y0, z0, x1, y0, z0, x1, y0, z1, x0, y0, z1,
                          matId, glowW, glowW, glowW, glowW, aoBot, aoBot, aoBot, aoBot);
    /* +X right */
    smb_push_quad_flat_ao(b, x1, y0, z1, x1, y0, z0, x1, y1, z0, x1, y1, z1,
                          matId, glowW, glowW, glowW, glowW, aoBot, aoBot, aoTop, aoTop);
    /* -X left */
    smb_push_quad_flat_ao(b, x0, y0, z0, x0, y0, z1, x0, y1, z1, x0, y1, z0,
                          matId, glowW, glowW, glowW, glowW, aoBot, aoBot, aoTop, aoTop);
    /* +Z back */
    smb_push_quad_flat_ao(b, x0, y0, z1, x1, y0, z1, x1, y1, z1, x0, y1, z1,
                          matId, glowW, glowW, glowW, glowW, aoBot, aoBot, aoTop, aoTop);
    /* -Z front */
    smb_push_quad_flat_ao(b, x1, y0, z0, x0, y0, z0, x0, y1, z0, x1, y1, z0,
                          matId, glowW, glowW, glowW, glowW, aoBot, aoBot, aoTop, aoTop);
}

/* Smooth ellipsoid with guaranteed outward CCW winding (LED capsule, reflector dish, button, dome) */
static void smb_push_ellipsoid_ao(ShellMeshBuf* b,
                                  float cx, float cy, float cz,
                                  float rx, float ry, float rz,
                                  int latSegs, int lonSegs, bool upperHalfOnly,
                                  int matId, float glowW, float aoBot, float aoTop) {
    const float pi = 3.14159265358979323846f;
    float phiMin = upperHalfOnly ? 0.0f : (-pi * 0.5f);
    float phiMax = pi * 0.5f;

    for (int i = 0; i < latSegs; ++i) {
        float tLat0 = (float)i / (float)latSegs;
        float tLat1 = (float)(i + 1) / (float)latSegs;
        float p0 = phiMin + (phiMax - phiMin) * tLat0;
        float p1 = phiMin + (phiMax - phiMin) * tLat1;
        float cp0 = cosf(p0), sp0 = sinf(p0);
        float cp1 = cosf(p1), sp1 = sinf(p1);
        float ao0 = aoBot + (aoTop - aoBot) * tLat0;
        float ao1 = aoBot + (aoTop - aoBot) * tLat1;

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

            float inx00 = nx00 / rx, iny00 = ny00 / ry, inz00 = nz00 / rz;
            float inx10 = nx10 / rx, iny10 = ny10 / ry, inz10 = nz10 / rz;
            float inx11 = nx11 / rx, iny11 = ny11 / ry, inz11 = nz11 / rz;
            float inx01 = nx01 / rx, iny01 = ny01 / ry, inz01 = nz01 / rz;

            smb_push_tri_smooth_ccw(b,
                x00, y00, z00, inx00, iny00, inz00, glowW, ao0,
                x10, y10, z10, inx10, iny10, inz10, glowW, ao0,
                x11, y11, z11, inx11, iny11, inz11, glowW, ao1, matId);
            smb_push_tri_smooth_ccw(b,
                x00, y00, z00, inx00, iny00, inz00, glowW, ao0,
                x11, y11, z11, inx11, iny11, inz11, glowW, ao1,
                x01, y01, z01, inx01, iny01, inz01, glowW, ao1, matId);
        }
    }
}

/* Vertical disc / cylinder along Y (coin-cell battery, parabolic reflector bezel, micro-screw) */
static void smb_push_cylinder_y(ShellMeshBuf* b,
                                float cx, float y0, float y1, float cz,
                                float rBot, float rTop, int segs,
                                int wallMat, int topMat, float glowW, float aoBot, float aoTop) {
    const float pi = 3.14159265358979323846f;
    for (int i = 0; i < segs; ++i) {
        float a0 = (2.0f * pi) * ((float)i / (float)segs);
        float a1 = (2.0f * pi) * ((float)(i + 1) / (float)segs);
        float c0 = cosf(a0), s0 = sinf(a0);
        float c1 = cosf(a1), s1 = sinf(a1);
        float bx0 = cx + rBot * c0, bz0 = cz + rBot * s0;
        float bx1 = cx + rBot * c1, bz1 = cz + rBot * s1;
        float tx0 = cx + rTop * c0, tz0 = cz + rTop * s0;
        float tx1 = cx + rTop * c1, tz1 = cz + rTop * s1;

        smb_push_tri_smooth_ccw(b,
            bx0, y0, bz0, c0, 0.1f, s0, glowW, aoBot,
            bx1, y0, bz1, c1, 0.1f, s1, glowW, aoBot,
            tx1, y1, tz1, c1, 0.1f, s1, glowW, aoTop, wallMat);
        smb_push_tri_smooth_ccw(b,
            bx0, y0, bz0, c0, 0.1f, s0, glowW, aoBot,
            tx1, y1, tz1, c1, 0.1f, s1, glowW, aoTop,
            tx0, y1, tz0, c0, 0.1f, s0, glowW, aoTop, wallMat);

        smb_push_tri_smooth_ccw(b,
            cx,  y1, cz,  0.0f, 1.0f, 0.0f, glowW, aoTop,
            tx1, y1, tz1, 0.0f, 1.0f, 0.0f, glowW, aoTop,
            tx0, y1, tz0, 0.0f, 1.0f, 0.0f, glowW, aoTop, topMat);
    }
}

/* Horizontal smooth or ribbed cylinder along Z from z0 to z1 */
static void smb_push_cylinder_z(ShellMeshBuf* b,
                                float cx, float cy, float z0, float z1,
                                float rx, float ry, int segs,
                                float ribAmp, int ribCount,
                                int matId, int endMatId, float glowW) {
    const float pi = 3.14159265358979323846f;
    for (int i = 0; i < segs; ++i) {
        float a0 = (2.0f * pi) * ((float)i / (float)segs);
        float a1 = (2.0f * pi) * ((float)(i + 1) / (float)segs);
        float rib0 = (ribCount > 0) ? cosf(a0 * (float)ribCount) : 0.0f;
        float rib1 = (ribCount > 0) ? cosf(a1 * (float)ribCount) : 0.0f;
        float r0 = 1.0f + ((ribCount > 0) ? (ribAmp * rib0) : 0.0f);
        float r1 = 1.0f + ((ribCount > 0) ? (ribAmp * rib1) : 0.0f);
        float c0 = cosf(a0), s0 = sinf(a0);
        float c1 = cosf(a1), s1 = sinf(a1);
        float x0 = cx + rx * r0 * c0, y0 = cy + ry * r0 * s0;
        float x1 = cx + rx * r1 * c1, y1 = cy + ry * r1 * s1;
        /* Darken troughs between grip ribs for crisp tactile rib contrast */
        float ao0 = (0.70f + 0.30f * (0.5f + 0.5f * s0)) * ((ribCount > 0) ? (0.82f + 0.18f * rib0) : 1.0f);
        float ao1 = (0.70f + 0.30f * (0.5f + 0.5f * s1)) * ((ribCount > 0) ? (0.82f + 0.18f * rib1) : 1.0f);

        smb_push_tri_smooth_ccw(b,
            x0, y0, z0, c0 / rx, s0 / ry, 0.0f, glowW, ao0,
            x1, y1, z0, c1 / rx, s1 / ry, 0.0f, glowW, ao1,
            x1, y1, z1, c1 / rx, s1 / ry, 0.0f, glowW, ao1, matId);
        smb_push_tri_smooth_ccw(b,
            x0, y0, z0, c0 / rx, s0 / ry, 0.0f, glowW, ao0,
            x1, y1, z1, c1 / rx, s1 / ry, 0.0f, glowW, ao1,
            x0, y0, z1, c0 / rx, s0 / ry, 0.0f, glowW, ao0, matId);

        /* Rear (+Z) end cap */
        smb_push_tri_smooth_ccw(b,
            cx, cy, z1, 0.0f, 0.0f, 1.0f, glowW, 0.94f,
            x0, y0, z1, 0.0f, 0.0f, 1.0f, glowW, ao0,
            x1, y1, z1, 0.0f, 0.0f, 1.0f, glowW, ao1, endMatId);

        /* Front (-Z) end cap */
        smb_push_tri_smooth_ccw(b,
            cx, cy, z0, 0.0f, 0.0f, -1.0f, glowW, 0.90f,
            x1, y1, z0, 0.0f, 0.0f, -1.0f, glowW, ao1,
            x0, y0, z0, 0.0f, 0.0f, -1.0f, glowW, ao0, matId);
    }
}

/* Partition ShellMeshBuf in-place so all non-translucent (opaque) triangles precede
 * all SMAT_TRANSLUCENT triangles. Preserves triangle boundaries (groups of 3 vertices). */
static void smb_finalize_passes(ShellMeshBuf* b) {
    if (!b || !b->verts || b->count < 3) {
        if (b) b->opaqueCount = b->count;
        return;
    }
    int triCount = b->count / 3;
    ShellVert* sorted = (ShellVert*)malloc((size_t)b->count * sizeof(ShellVert));
    if (!sorted) {
        b->opaqueCount = b->count;
        return;
    }
    int outIdx = 0;
    for (int t = 0; t < triCount; ++t) {
        int mat = (int)(b->verts[t * 3].matId + 0.5f);
        if (mat != SMAT_TRANSLUCENT) {
            sorted[outIdx++] = b->verts[t * 3 + 0];
            sorted[outIdx++] = b->verts[t * 3 + 1];
            sorted[outIdx++] = b->verts[t * 3 + 2];
        }
    }
    b->opaqueCount = outIdx;
    for (int t = 0; t < triCount; ++t) {
        int mat = (int)(b->verts[t * 3].matId + 0.5f);
        if (mat == SMAT_TRANSLUCENT) {
            sorted[outIdx++] = b->verts[t * 3 + 0];
            sorted[outIdx++] = b->verts[t * 3 + 1];
            sorted[outIdx++] = b->verts[t * 3 + 2];
        }
    }
    memcpy(b->verts, sorted, (size_t)b->count * sizeof(ShellVert));
    free(sorted);
}

/* =========================================================================
 * MODULE 1: S&S Precision V-Lite (1:1 Replica — 108 x 25 x 11 mm)
 *
 * Sculpted polymer Velcro cradle + raised perimeter edge rails + 3 retaining straps
 * (Body Color clearly visible from top-down!) cradling a semi-translucent frosted
 * silicone diffuser strip with visible internal green PCB, silver CR2032 coin-cell,
 * tactile dome power switch, copper trace strip, metallic reflector cup, and LED die!
 * ========================================================================= */

static float vlite_curve_y(float z) {
    return -(z * z) * 4.20f;
}

static float vlite_half_width(float z) {
    float t = (z + 0.054f) / 0.108f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return 0.0130f * (1.0f - t) + 0.0094f * t;
}

static float vlite_top_height(float z) {
    float t = (z + 0.054f) / 0.108f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return 0.0114f * (1.0f - t) + 0.0092f * t;
}

static void smb_push_vlite_curved_band(ShellMeshBuf* b, float z0, float z1,
                                       float extraW, float extraH, int matId, float glowW) {
    const int segs = 3;
    for (int i = 0; i < segs; ++i) {
        float za = z0 + (z1 - z0) * ((float)i / (float)segs);
        float zb = z0 + (z1 - z0) * ((float)(i + 1) / (float)segs);
        float wa = vlite_half_width(za) + extraW;
        float wb = vlite_half_width(zb) + extraW;
        float ya0 = vlite_curve_y(za) - 0.0005f;
        float yb0 = vlite_curve_y(zb) - 0.0005f;
        float ya1 = vlite_curve_y(za) + vlite_top_height(za) + extraH;
        float yb1 = vlite_curve_y(zb) + vlite_top_height(zb) + extraH;
        /* Chamfered top lip for molded polymer feel */
        float wta = wa - 0.0012f;
        float wtb = wb - 0.0012f;
        float yma = ya1 - 0.0016f;
        float ymb = yb1 - 0.0016f;

        /* Top flat crown */
        smb_push_quad_flat_ao(b, -wta, ya1, za,  wta, ya1, za,  wtb, yb1, zb, -wtb, yb1, zb,
                              matId, glowW, glowW, glowW, glowW, 1.0f, 1.0f, 1.0f, 1.0f);
        /* Top side bevels */
        smb_push_quad_flat_ao(b,  wta, ya1, za,  wa, yma, za,  wb, ymb, zb,  wtb, yb1, zb,
                              matId, glowW, glowW, glowW, glowW, 0.96f, 0.84f, 0.84f, 0.96f);
        smb_push_quad_flat_ao(b, -wa, yma, za, -wta, ya1, za, -wtb, yb1, zb, -wb, ymb, zb,
                              matId, glowW, glowW, glowW, glowW, 0.84f, 0.96f, 0.96f, 0.84f);
        /* Vertical outer walls with contact AO at bottom */
        smb_push_quad_flat_ao(b,  wa, ya0, za,  wb, yb0, zb,  wb, ymb, zb,  wa, yma, za,
                              matId, glowW, glowW, glowW, glowW, 0.48f, 0.48f, 0.84f, 0.84f);
        smb_push_quad_flat_ao(b, -wa, ya0, za, -wa, yma, za, -wb, ymb, zb, -wb, yb0, zb,
                              matId, glowW, glowW, glowW, glowW, 0.48f, 0.84f, 0.84f, 0.48f);
        /* Underside */
        smb_push_quad_flat_ao(b, -wa, ya0, za, -wb, yb0, zb,  wb, yb0, zb,  wa, ya0, za,
                              matId, glowW, glowW, glowW, glowW, 0.40f, 0.40f, 0.40f, 0.40f);

        if (i == 0) {
            smb_push_quad_flat_ao(b, -wa, ya0, za,  wa, ya0, za,  wta, ya1, za, -wta, ya1, za,
                                  matId, glowW, glowW, glowW, glowW, 0.50f, 0.50f, 0.92f, 0.92f);
        }
        if (i == segs - 1) {
            smb_push_quad_flat_ao(b,  wb, yb0, zb, -wb, yb0, zb, -wtb, yb1, zb,  wtb, yb1, zb,
                                  matId, glowW, glowW, glowW, glowW, 0.50f, 0.50f, 0.92f, 0.92f);
        }
    }
}

static void build_shell_vlite(ShellMeshBuf* b) {
    /* 1. Sculpted Polymer Velcro Cradle Base & Exposed Side Framing Rails (Body Color!) */
    const int nBase = 12;
    for (int iz = 0; iz < nBase; ++iz) {
        float za = -0.055f + 0.110f * ((float)iz / (float)nBase);
        float zb = -0.055f + 0.110f * ((float)(iz + 1) / (float)nBase);
        float wa = vlite_half_width(za) + 0.0028f;
        float wb = vlite_half_width(zb) + 0.0028f;
        float ia = vlite_half_width(za) - 0.0006f;
        float ib = vlite_half_width(zb) - 0.0006f;
        float ca = vlite_curve_y(za);
        float cb = vlite_curve_y(zb);
        float railH = 0.0056f;

        /* Outer perimeter cradle walls (+X and -X) */
        smb_push_quad_flat_ao(b,  wa, ca - 0.0008f, za,  wb, cb - 0.0008f, zb,
                                  wb, cb + railH,   zb,  wa, ca + railH,   za,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.42f, 0.42f, 0.88f, 0.88f);
        smb_push_quad_flat_ao(b, -wa, ca - 0.0008f, za, -wa, ca + railH,   za,
                                 -wb, cb + railH,   zb, -wb, cb - 0.0008f, zb,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.42f, 0.88f, 0.88f, 0.42f);
        /* Visible upper horizontal flange lip framing the silicone window on both flanks */
        smb_push_quad_flat_ao(b,  ia, ca + railH, za,  wa, ca + railH, za,
                                  wb, cb + railH, zb,  ib, cb + railH, zb,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.80f, 0.96f, 0.96f, 0.80f);
        smb_push_quad_flat_ao(b, -wa, ca + railH, za, -ia, ca + railH, za,
                                 -ib, cb + railH, zb, -wb, cb + railH, zb,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.96f, 0.80f, 0.80f, 0.96f);
        /* Dark recessed inner tray bed beneath the translucent silicone */
        smb_push_quad_flat_ao(b, -ia, ca + 0.0022f, za, -ib, cb + 0.0022f, zb,
                                  ib, cb + 0.0022f, zb,  ia, ca + 0.0022f, za,
                              SMAT_DARK_HARDWARE, 0,0,0,0, 0.50f, 0.50f, 0.50f, 0.50f);
        /* Velcro underside */
        smb_push_quad_flat_ao(b, -wa, ca - 0.0008f, za,  wa, ca - 0.0008f, za,
                                  wb, cb - 0.0008f, zb, -wb, cb - 0.0008f, zb,
                              SMAT_DARK_HARDWARE, 0,0,0,0, 0.35f, 0.35f, 0.35f, 0.35f);
    }

    /* 2. Signature S&S Precision V-Lite Polymer Retaining Bands (Body Color — bold & bevelled!) */
    /* Head battery-end cap collar (-55mm .. -44mm) */
    smb_push_vlite_curved_band(b, -0.055f, -0.044f, 0.0026f, 0.0020f, SMAT_BODY_FRAME, 0.0f);
    /* Wide embossed center "V-Lite" retention bridge (-27mm .. -13mm) */
    smb_push_vlite_curved_band(b, -0.027f, -0.013f, 0.0028f, 0.0024f, SMAT_BODY_FRAME, 0.0f);
    /* Tail retention collar (+33mm .. +44mm) */
    smb_push_vlite_curved_band(b,  0.033f,  0.044f, 0.0025f, 0.0019f, SMAT_BODY_FRAME, 0.0f);
    /* Molded tail tip bumper (+49mm .. +55mm) */
    smb_push_vlite_curved_band(b,  0.049f,  0.055f, 0.0022f, 0.0012f, SMAT_BODY_FRAME, 0.0f);

    /* Top lanyard eyelet tab (-61mm .. -54mm) with dark eyelet slot */
    {
        float c0 = vlite_curve_y(-0.057f);
        smb_push_box_ao(b, -0.0085f, c0 + 0.0002f, -0.0610f,
                            0.0085f, c0 + 0.0056f, -0.0540f,
                        SMAT_BODY_FRAME, 0.0f, 0.50f, 0.96f);
        smb_push_box_ao(b, -0.0046f, c0 + 0.0048f, -0.0592f,
                            0.0046f, c0 + 0.0060f, -0.0562f,
                        SMAT_DARK_HARDWARE, 0.0f, 0.45f, 0.55f);
    }

    /* 3. Internal Electronics VISIBLE THROUGH the Semi-Translucent Frosted Silicone! */
    /* 3a. Upper window (-43mm .. -27mm): Dark fiberglass PCB + silver CR2032 battery + tactile button */
    {
        float cz = -0.0355f;
        float cy = vlite_curve_y(cz);
        /* Fiberglass PCB carrier board */
        smb_push_box_ao(b, -0.0096f, cy + 0.0024f, -0.0435f,
                            0.0096f, cy + 0.0058f, -0.0272f,
                        SMAT_PCB_GOLD, 0.10f, 0.55f, 0.88f);
        /* Brushed silver CR2032 coin-cell battery rim peeking beneath the button */
        smb_push_cylinder_y(b, 0.0f, cy + 0.0056f, cy + 0.0078f, cz,
                            0.0076f, 0.0074f, 14,
                            SMAT_METALLIC, SMAT_METALLIC, 0.05f, 0.70f, 0.96f);
        /* Raised colored tactile power switch dome (matches LED channel color in Vis mode) */
        smb_push_ellipsoid_ao(b, 0.0f, cy + 0.0076f, cz,
                              0.0054f, 0.0020f, 0.0054f, 4, 12, true,
                              SMAT_ACCENT_SWITCH, 0.20f, 0.75f, 1.0f);
        /* Tiny gold contact pads flanking the PCB */
        smb_push_box_ao(b, -0.0082f, cy + 0.0056f, -0.0298f, -0.0058f, cy + 0.0066f, -0.0278f,
                        SMAT_COPPER_GOLD, 0.0f, 0.75f, 0.95f);
        smb_push_box_ao(b,  0.0058f, cy + 0.0056f, -0.0298f,  0.0082f, cy + 0.0066f, -0.0278f,
                        SMAT_COPPER_GOLD, 0.0f, 0.75f, 0.95f);
    }

    /* 3b. Lower diffuser bay (-13mm .. +33mm): Internal circuit backbone + SMD reflector cup + LED + lightguide */
    for (int iz = 0; iz < 6; ++iz) {
        float za = -0.013f + 0.046f * ((float)iz / 6.0f);
        float zb = -0.013f + 0.046f * ((float)(iz + 1) / 6.0f);
        float ca = vlite_curve_y(za);
        float cb = vlite_curve_y(zb);
        /* Narrow dark-green PCB flex strip running along the bottom center */
        smb_push_quad_flat_ao(b, -0.0046f, ca + 0.0042f, za, -0.0046f, cb + 0.0042f, zb,
                                  0.0046f, cb + 0.0042f, zb,  0.0046f, ca + 0.0042f, za,
                              SMAT_PCB_GOLD, 0.12f, 0.12f, 0.12f, 0.12f, 0.65f, 0.65f, 0.65f, 0.65f);
        /* Twin copper power bus traces along the flex strip */
        smb_push_quad_flat_ao(b, -0.0032f, ca + 0.0046f, za, -0.0032f, cb + 0.0046f, zb,
                                 -0.0018f, cb + 0.0046f, zb, -0.0018f, ca + 0.0046f, za,
                              SMAT_COPPER_GOLD, 0.05f, 0.05f, 0.05f, 0.05f, 0.85f, 0.85f, 0.85f, 0.85f);
        smb_push_quad_flat_ao(b,  0.0018f, ca + 0.0046f, za,  0.0018f, cb + 0.0046f, zb,
                                  0.0032f, cb + 0.0046f, zb,  0.0032f, ca + 0.0046f, za,
                              SMAT_COPPER_GOLD, 0.05f, 0.05f, 0.05f, 0.05f, 0.85f, 0.85f, 0.85f, 0.85f);
    }
    /* Primary SMD LED Reflector Cup + Emitter Die just below the middle collar (-0.006m) */
    {
        float cz = -0.0060f;
        float cy = vlite_curve_y(cz);
        smb_push_cylinder_y(b, 0.0f, cy + 0.0042f, cy + 0.0064f, cz,
                            0.0048f, 0.0056f, 12,
                            SMAT_METALLIC, SMAT_METALLIC, 0.15f, 0.72f, 0.96f);
        smb_push_ellipsoid_ao(b, 0.0f, cy + 0.0064f, cz,
                              0.0034f, 0.0020f, 0.0042f, 4, 10, true,
                              SMAT_LED_EMITTER, 1.0f, 0.85f, 1.0f);
    }
    /* Secondary mid-tail SMD diode emitter (+0.014m) for authentic even strip illumination */
    {
        float cz = 0.0140f;
        float cy = vlite_curve_y(cz);
        smb_push_cylinder_y(b, 0.0f, cy + 0.0040f, cy + 0.0058f, cz,
                            0.0036f, 0.0042f, 10,
                            SMAT_METALLIC, SMAT_METALLIC, 0.12f, 0.72f, 0.95f);
        smb_push_ellipsoid_ao(b, 0.0f, cy + 0.0058f, cz,
                              0.0025f, 0.0016f, 0.0032f, 4, 8, true,
                              SMAT_LED_EMITTER, 0.90f, 0.85f, 1.0f);
    }

    /* 4. Semi-Translucent Frosted Silicone Diffuser Shell (Pass 1B — smooth analytical normals!) */
    const int nZ = 16;
    const float zStart = -0.052f;
    const float zEnd   =  0.052f;
    const float profU[7] = { -0.96f, -0.99f, -0.82f, 0.00f, 0.82f, 0.99f, 0.96f };
    const float profV[7] = {  0.34f,  0.66f,  0.96f, 1.02f, 0.96f, 0.66f, 0.34f };
    const float profNx[7]= { -0.95f, -0.86f, -0.45f, 0.00f, 0.45f, 0.86f, 0.95f };
    const float profNy[7]= {  0.22f,  0.50f,  0.89f, 1.00f, 0.89f, 0.50f, 0.22f };
    const float profAo[7]= {  0.62f,  0.82f,  0.96f, 1.00f, 0.96f, 0.82f, 0.62f };

    for (int iz = 0; iz < nZ; ++iz) {
        float za = zStart + (zEnd - zStart) * ((float)iz / (float)nZ);
        float zb = zStart + (zEnd - zStart) * ((float)(iz + 1) / (float)nZ);
        float wa = vlite_half_width(za);
        float wb = vlite_half_width(zb);
        float ha = vlite_top_height(za);
        float hb = vlite_top_height(zb);
        float ca = vlite_curve_y(za);
        float cb = vlite_curve_y(zb);

        float d1a = fabsf(za - (-0.006f)), d2a = fabsf(za - 0.014f);
        float d1b = fabsf(zb - (-0.006f)), d2b = fabsf(zb - 0.014f);
        float ga = 0.34f + 0.66f * fmaxf(expf(-d1a * d1a * 720.0f), 0.78f * expf(-d2a * d2a * 620.0f));
        float gb = 0.34f + 0.66f * fmaxf(expf(-d1b * d1b * 720.0f), 0.78f * expf(-d2b * d2b * 620.0f));
        if (za < -0.025f) ga *= 0.45f;
        if (zb < -0.025f) gb *= 0.45f;

        for (int p = 0; p < 6; ++p) {
            float x00 = profU[p]     * wa, y00 = ca + profV[p]     * ha;
            float x10 = profU[p + 1] * wa, y10 = ca + profV[p + 1] * ha;
            float x11 = profU[p + 1] * wb, y11 = cb + profV[p + 1] * hb;
            float x01 = profU[p]     * wb, y01 = cb + profV[p]     * hb;

            smb_push_tri_smooth_ccw(b,
                x00, y00, za, profNx[p],     profNy[p],     0.0f, ga, profAo[p],
                x01, y01, zb, profNx[p],     profNy[p],     0.0f, gb, profAo[p],
                x11, y11, zb, profNx[p + 1], profNy[p + 1], 0.0f, gb, profAo[p + 1],
                SMAT_TRANSLUCENT);
            smb_push_tri_smooth_ccw(b,
                x00, y00, za, profNx[p],     profNy[p],     0.0f, ga, profAo[p],
                x11, y11, zb, profNx[p + 1], profNy[p + 1], 0.0f, gb, profAo[p + 1],
                x10, y10, za, profNx[p + 1], profNy[p + 1], 0.0f, ga, profAo[p + 1],
                SMAT_TRANSLUCENT);
        }
    }

    smb_finalize_passes(b);
}

/* =========================================================================
 * MODULE 2: Core Survival HEL-STAR 6 Gen III+ (1:1 Replica — 86 x 56 x 34 mm)
 *
 * Wide sculpted polymer perimeter chassis/flange + front latch + rear 0/1/2
 * switch deck & ears (Body Color prominently visible from overhead!) + inset
 * semi-translucent smoked polycarbonate dome revealing internal dark PCB deck,
 * copper trace rings, 4 metallic parabolic reflector cups + LED dies, and screws!
 * ========================================================================= */

static float helstar_half_width(float z) {
    float zn = z / 0.043f;
    if (zn < -1.0f) zn = -1.0f;
    if (zn >  1.0f) zn =  1.0f;
    float bias = (zn < 0.0f) ? (1.0f - 0.10f * (-zn)) : (1.0f - 0.04f * zn);
    float s = 1.0f - zn * zn * 0.68f;
    if (s < 0.16f) s = 0.16f;
    return 0.0285f * sqrtf(s) * bias;
}

static float helstar_dome_height(float x, float z) {
    float hw = helstar_half_width(z) * 0.78f; /* Inset inside sculpted polymer bezel flange! */
    if (hw < 0.004f) hw = 0.004f;
    float xn = x / hw;
    float zn = (z + 0.002f) / 0.032f;
    float r2 = xn * xn * 0.94f + zn * zn * 0.92f;
    float baseY = 0.0112f - (z * z) * 1.4f;
    if (r2 >= 1.0f) return baseY;
    return baseY + 0.0225f * powf(1.0f - r2, 0.56f);
}

static void build_shell_helstar6(ShellMeshBuf* b) {
    /* 1. Contoured Sculpted Polymer Chassis with Wide Top Perimeter Bezel Flange (Body Color!) */
    const int nZ = 16;
    for (int iz = 0; iz < nZ; ++iz) {
        float za = -0.0430f + 0.0860f * ((float)iz / (float)nZ);
        float zb = -0.0430f + 0.0860f * ((float)(iz + 1) / (float)nZ);
        float wa = helstar_half_width(za);
        float wb = helstar_half_width(zb);
        float ia = wa * 0.76f; /* Inner edge where smoked dome seats */
        float ib = wb * 0.76f;
        float ya0 = -(za * za) * 3.4f - 0.0008f;
        float yb0 = -(zb * zb) * 3.4f - 0.0008f;
        float ya1 = -(za * za) * 1.4f + 0.0112f;
        float yb1 = -(zb * zb) * 1.4f + 0.0112f;
        float yaShoulder = ya1 + 0.0018f;
        float ybShoulder = yb1 + 0.0018f;

        /* Outer contoured side skirt walls */
        smb_push_quad_flat_ao(b,  wa, ya0, za,  wb, yb0, zb,  wb, yb1, zb,  wa, ya1, za,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.42f, 0.42f, 0.88f, 0.88f);
        smb_push_quad_flat_ao(b, -wa, ya0, za, -wa, ya1, za, -wb, yb1, zb, -wb, yb0, zb,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.42f, 0.88f, 0.88f, 0.42f);
        /* Wide visible top polymer shoulder/flange framing the dome (24% width on each flank!) */
        smb_push_quad_flat_ao(b,  ia, yaShoulder, za,  wa, ya1, za,  wb, yb1, zb,  ib, ybShoulder, zb,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.90f, 0.98f, 0.98f, 0.90f);
        smb_push_quad_flat_ao(b, -wa, ya1, za, -ia, yaShoulder, za, -ib, ybShoulder, zb, -wb, yb1, zb,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.98f, 0.90f, 0.90f, 0.98f);
        /* Recessed dark interior electronics cavity deck (visible through smoked dome!) */
        smb_push_quad_flat_ao(b, -ia, ya1 - 0.0005f, za, -ib, yb1 - 0.0005f, zb,
                                  ib, yb1 - 0.0005f, zb,  ia, ya1 - 0.0005f, za,
                              SMAT_PCB_GOLD, 0.04f, 0.04f, 0.04f, 0.04f, 0.62f, 0.62f, 0.62f, 0.62f);
        /* Bottom Velcro pad */
        smb_push_quad_flat_ao(b, -wa, ya0, za,  wa, ya0, za,  wb, yb0, zb, -wb, yb0, zb,
                              SMAT_DARK_HARDWARE, 0,0,0,0, 0.35f, 0.35f, 0.35f, 0.35f);
    }

    /* 2. Front Polymer Nose Deck + Sliding Battery Lock Latch (-43.5mm .. -29mm, Body Color!) */
    smb_push_box_ao(b, -0.0175f, 0.003f, -0.0420f,  0.0175f, 0.0145f, -0.0290f, SMAT_BODY_FRAME, 0.0f, 0.50f, 0.98f);
    smb_push_box_ao(b, -0.0092f, 0.010f, -0.0438f,  0.0092f, 0.0235f, -0.0320f, SMAT_BODY_FRAME, 0.0f, 0.64f, 1.00f);
    smb_push_box_ao(b, -0.0064f, 0.022f, -0.0448f,  0.0064f, 0.0268f, -0.0365f, SMAT_BODY_FRAME, 0.0f, 0.78f, 1.00f);
    /* Dark recessed release notch under front latch */
    smb_push_box_ao(b, -0.0060f, 0.014f, -0.0444f,  0.0060f, 0.0195f, -0.0425f, SMAT_DARK_HARDWARE, 0.0f, 0.40f, 0.55f);

    /* 3. Rear 0/1/2 Mode Switch Deck, Protective Side Ears & Crisp ID Label (+26mm .. +43.5mm) */
    smb_push_box_ao(b, -0.0235f, 0.002f,  0.0275f,  0.0235f, 0.0195f,  0.0428f, SMAT_BODY_FRAME, 0.0f, 0.48f, 0.98f);
    /* Raised twin protective switch-guard shoulders */
    smb_push_box_ao(b, -0.0235f, 0.018f,  0.0315f, -0.0145f, 0.0232f,  0.0428f, SMAT_BODY_FRAME, 0.0f, 0.76f, 1.00f);
    smb_push_box_ao(b,  0.0145f, 0.018f,  0.0315f,  0.0235f, 0.0232f,  0.0428f, SMAT_BODY_FRAME, 0.0f, 0.76f, 1.00f);
    /* Dark recessed 0/1/2 slide switch track */
    smb_push_box_ao(b, -0.0145f, 0.008f,  0.0375f,  0.0145f, 0.0185f,  0.0434f, SMAT_DARK_HARDWARE, 0.0f, 0.36f, 0.56f);
    /* Tactile protruding sliding toggle nub */
    smb_push_box_ao(b, -0.0044f, 0.009f,  0.0390f,  0.0044f, 0.0196f,  0.0468f, SMAT_BODY_FRAME, 0.0f, 0.70f, 1.00f);
    /* Brushed metallic ID label plate on lower rear face */
    smb_push_box_ao(b, -0.0090f, 0.0026f, 0.0422f,  0.0090f, 0.0076f,  0.0438f, SMAT_METALLIC, 0.0f, 0.78f, 0.96f);

    /* 4. Twin Sculpted Side Grip Bumpers & Tactile Side Toggle Guards (+X / -X) */
    for (int side = -1; side <= 1; side += 2) {
        float xIn  = (float)side * 0.0225f;
        float xOut = (float)side * 0.0298f;
        float x0 = (side > 0) ? xIn  : xOut;
        float x1 = (side > 0) ? xOut : xIn;
        smb_push_box_ao(b, x0, 0.003f, -0.014f, x1, 0.0165f, 0.012f, SMAT_BODY_FRAME, 0.0f, 0.52f, 0.96f);
        /* Dark recessed side rocker switch groove */
        float gx0 = (side > 0) ? (xOut - 0.0018f) : (xOut - 0.0008f);
        float gx1 = (side > 0) ? (xOut + 0.0008f) : (xOut + 0.0018f);
        smb_push_box_ao(b, gx0, 0.006f, -0.0085f, gx1, 0.0125f, 0.0065f, SMAT_DARK_HARDWARE, 0.0f, 0.40f, 0.62f);
    }

    /* 5. Internal Electronics VISIBLE INSIDE the Smoked Polycarbonate Dome! */
    /* Central longitudinal structural baffle spine + gold PCB bus */
    smb_push_box_ao(b, -0.0042f, 0.0108f, -0.024f,  0.0042f, 0.0235f,  0.020f, SMAT_DARK_HARDWARE, 0.08f, 0.55f, 0.92f);
    smb_push_box_ao(b, -0.0022f, 0.0232f, -0.020f,  0.0022f, 0.0244f,  0.016f, SMAT_COPPER_GOLD,   0.10f, 0.78f, 0.96f);

    /* 4 Metallic Parabolic Reflector Cups + Recessed High-Output LED Emitter Dies */
    const float ledPos[4][3] = {
        { -0.0122f, 0.0155f, -0.0120f },
        {  0.0122f, 0.0155f, -0.0120f },
        { -0.0128f, 0.0155f,  0.0110f },
        {  0.0128f, 0.0155f,  0.0110f }
    };
    for (int l = 0; l < 4; ++l) {
        float lx = ledPos[l][0], lz = ledPos[l][2];
        float baseY = 0.0110f - (lz * lz) * 1.4f;
        /* Outer copper/gold PCB solder ring */
        smb_push_cylinder_y(b, lx, baseY, baseY + 0.0012f, lz,
                            0.0062f, 0.0060f, 12,
                            SMAT_COPPER_GOLD, SMAT_COPPER_GOLD, 0.06f, 0.65f, 0.92f);
        /* Brushed metallic parabolic reflector cup */
        smb_push_cylinder_y(b, lx, baseY + 0.0012f, baseY + 0.0054f, lz,
                            0.0044f, 0.0056f, 14,
                            SMAT_METALLIC, SMAT_METALLIC, 0.20f, 0.72f, 1.00f);
        /* Glowing internal LED emitter die seated inside reflector cup */
        smb_push_ellipsoid_ao(b, lx, baseY + 0.0054f, lz,
                              0.0034f, 0.0022f, 0.0038f, 4, 10, true,
                              SMAT_LED_EMITTER, 1.0f, 0.85f, 1.0f);
    }

    /* 2 Micro metallic hex retaining screws on front/rear inner deck */
    smb_push_cylinder_y(b, 0.0f, 0.0112f, 0.0138f, -0.0245f, 0.0022f, 0.0022f, 8, SMAT_METALLIC, SMAT_METALLIC, 0.0f, 0.72f, 0.98f);
    smb_push_cylinder_y(b, 0.0f, 0.0112f, 0.0138f,  0.0225f, 0.0022f, 0.0022f, 8, SMAT_METALLIC, SMAT_METALLIC, 0.0f, 0.72f, 0.98f);

    /* 6. Exterior Contoured Molded Crown Spine Ribs arching cleanly over outer dome crest */
    const int nRibs = 5;
    for (int r = 0; r < nRibs; ++r) {
        float rz = -0.017f + 0.030f * ((float)r / (float)(nRibs - 1));
        for (int s = -1; s <= 1; ++s) {
            float xa = (float)s * 0.0044f - 0.0022f;
            float xb = (float)s * 0.0044f + 0.0022f;
            float xm = 0.5f * (xa + xb);
            float rh = helstar_dome_height(xm, rz) + 0.0009f;
            smb_push_box_ao(b, xa, rh - 0.0014f, rz - 0.0014f,
                               xb, rh,           rz + 0.0014f,
                            SMAT_BODY_FRAME, 0.08f, 0.68f, 1.00f);
        }
    }

    /* 7. Semi-Translucent Smoked Polycarbonate Aerodynamic Dome (Pass 1B — smooth analytical normals!) */
    const int dZ = 16;
    const int dX = 16;
    for (int iz = 0; iz < dZ; ++iz) {
        float za = -0.032f + 0.060f * ((float)iz / (float)dZ);
        float zb = -0.032f + 0.060f * ((float)(iz + 1) / (float)dZ);
        float wa = helstar_half_width(za) * 0.78f;
        float wb = helstar_half_width(zb) * 0.78f;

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
            float ao[4];
            const float eps = 0.0014f;
            for (int k = 0; k < 4; ++k) {
                float px = pts[k][0], pz = pts[k][2];
                float dhdx = (helstar_dome_height(px + eps, pz) - helstar_dome_height(px - eps, pz)) / (2.0f * eps);
                float dhdz = (helstar_dome_height(px, pz + eps) - helstar_dome_height(px, pz - eps)) / (2.0f * eps);
                nrm[k][0] = -dhdx;
                nrm[k][1] =  1.0f;
                nrm[k][2] = -dhdz;

                float best = 0.22f;
                for (int l = 0; l < 4; ++l) {
                    float dx = pts[k][0] - ledPos[l][0];
                    float dz = pts[k][2] - ledPos[l][2];
                    float d2 = dx * dx + dz * dz;
                    float w  = 0.22f + 0.78f * expf(-d2 * 6500.0f);
                    if (w > best) best = w;
                }
                gW[k] = best;
                float edgeT = fminf(1.0f, fabsf(px) / fmaxf(0.004f, helstar_half_width(pz) * 0.78f));
                ao[k] = 1.0f - 0.30f * edgeT * edgeT;
            }

            smb_push_tri_smooth_ccw(b,
                pts[0][0], pts[0][1], pts[0][2], nrm[0][0], nrm[0][1], nrm[0][2], gW[0], ao[0],
                pts[3][0], pts[3][1], pts[3][2], nrm[3][0], nrm[3][1], nrm[3][2], gW[3], ao[3],
                pts[2][0], pts[2][1], pts[2][2], nrm[2][0], nrm[2][1], nrm[2][2], gW[2], ao[2],
                SMAT_TRANSLUCENT);
            smb_push_tri_smooth_ccw(b,
                pts[0][0], pts[0][1], pts[0][2], nrm[0][0], nrm[0][1], nrm[0][2], gW[0], ao[0],
                pts[2][0], pts[2][1], pts[2][2], nrm[2][0], nrm[2][1], nrm[2][2], gW[2], ao[2],
                pts[1][0], pts[1][1], pts[1][2], nrm[1][0], nrm[1][1], nrm[1][2], gW[1], ao[1],
                SMAT_TRANSLUCENT);
        }
    }

    smb_finalize_passes(b);
}

/* =========================================================================
 * MODULE 3: ACR MS-2000(M) Distress Marker / IR Strobe (1:1 — 114 x 56 x 28 mm)
 *
 * Heavy-duty rectangular mil-spec polymer casing w/ side grip ribs & beveled deck,
 * brushed silver center slider plate, knurled battery screw cap, curved steel wire
 * tether loop, protective strobe collar + warning plate, and semi-translucent dark
 * IR acrylic dome enclosing a parabolic metallic reflector & glass xenon flash tube!
 * ========================================================================= */

static void build_shell_ms2000(ShellMeshBuf* b) {
    /* 1. Main OD Green / Custom Military Polymer Battery Casing (Body Color!) */
    smb_push_box_ao(b, -0.0255f, -0.0022f, -0.020f,  0.0255f, 0.0242f,  0.044f, SMAT_BODY_FRAME, 0.0f, 0.44f, 0.96f);
    /* Chamfered top deck bezel */
    smb_push_box_ao(b, -0.0230f,  0.0240f, -0.018f,  0.0230f, 0.0266f,  0.042f, SMAT_BODY_FRAME, 0.0f, 0.88f, 1.00f);
    /* Side tactile gripping ribs along both flanks (5 ribs per side) */
    for (int r = 0; r < 5; ++r) {
        float rz = -0.008f + 0.040f * ((float)r / 4.0f);
        smb_push_box_ao(b, -0.0272f, 0.004f, rz - 0.0022f, -0.0252f, 0.021f, rz + 0.0022f, SMAT_BODY_FRAME, 0.0f, 0.50f, 0.92f);
        smb_push_box_ao(b,  0.0252f, 0.004f, rz - 0.0022f,  0.0272f, 0.021f, rz + 0.0022f, SMAT_BODY_FRAME, 0.0f, 0.50f, 0.92f);
    }

    /* 2. Center ON/OFF Switch Track + Brushed Silver Slider Plate + Ribbed Thumb Block + Screws */
    smb_push_box_ao(b, -0.0096f, 0.0245f, -0.012f,  0.0096f, 0.0282f,  0.046f, SMAT_DARK_HARDWARE, 0.0f, 0.55f, 0.88f);
    /* Brushed aluminum silver center slider plate */
    smb_push_box_ao(b, -0.0058f, 0.0278f, -0.004f,  0.0058f, 0.0298f,  0.016f, SMAT_METALLIC, 0.0f, 0.82f, 1.00f);
    /* Ribbed black thumb actuator block right below the silver plate */
    smb_push_box_ao(b, -0.0062f, 0.0278f,  0.016f,  0.0062f, 0.0312f,  0.035f, SMAT_DARK_HARDWARE, 0.0f, 0.65f, 0.95f);
    /* Tactile thumb grip ribs on actuator */
    for (int r = 0; r < 3; ++r) {
        float rz = 0.0195f + 0.0052f * (float)r;
        smb_push_box_ao(b, -0.0056f, 0.0308f, rz - 0.0012f, 0.0056f, 0.0322f, rz + 0.0012f, SMAT_DARK_HARDWARE, 0.0f, 0.72f, 1.00f);
    }
    /* Two tiny recessed metallic case screws flanking the switch track */
    smb_push_cylinder_y(b, -0.0165f, 0.0262f, 0.0274f, 0.028f, 0.0022f, 0.0022f, 8, SMAT_METALLIC, SMAT_METALLIC, 0.0f, 0.75f, 0.96f);
    smb_push_cylinder_y(b,  0.0165f, 0.0262f, 0.0274f, 0.028f, 0.0022f, 0.0022f, 8, SMAT_METALLIC, SMAT_METALLIC, 0.0f, 0.75f, 0.96f);

    /* 3. Lower Battery Compartment Step-Down, Knurled Thumbwheel Cap & Braided Steel Tether Wire */
    smb_push_box_ao(b, -0.0225f, 0.001f,  0.044f,  0.0225f, 0.0230f,  0.054f, SMAT_DARK_HARDWARE, 0.0f, 0.45f, 0.85f);
    smb_push_cylinder_z(b, 0.0f, 0.0125f, 0.0535f, 0.0585f,
                        0.0095f, 0.0095f, 20, 0.08f, 10,
                        SMAT_DARK_HARDWARE, SMAT_DARK_HARDWARE, 0.0f);
    /* Iconic braided steel battery-cap retainer wire running along right flank */
    smb_push_cylinder_z(b, 0.0278f, 0.0115f, 0.022f, 0.055f,
                        0.0012f, 0.0012f, 8, 0.0f, 0,
                        SMAT_METALLIC, SMAT_METALLIC, 0.0f);

    /* 4. Upper Protective Strobe Head Bezel Collar (Body Color!) + Warning Placard + Hinge Bosses */
    smb_push_box_ao(b, -0.0282f, 0.000f, -0.046f,  0.0282f, 0.0278f, -0.020f, SMAT_BODY_FRAME, 0.0f, 0.46f, 0.98f);
    smb_push_box_ao(b, -0.0225f, 0.0272f, -0.043f, 0.0225f, 0.0290f, -0.023f, SMAT_DARK_HARDWARE, 0.0f, 0.72f, 0.92f);
    /* Side hinge bosses of the sliding IR filter shield */
    smb_push_box_ao(b, -0.0298f, 0.007f, -0.042f, -0.0274f, 0.022f, -0.025f, SMAT_DARK_HARDWARE, 0.0f, 0.50f, 0.88f);
    smb_push_box_ao(b,  0.0274f, 0.007f, -0.042f,  0.0298f, 0.022f, -0.025f, SMAT_DARK_HARDWARE, 0.0f, 0.50f, 0.88f);

    /* 5. Internal Strobe Head Optics (VISIBLE THROUGH the Semi-Translucent Dark IR Dome!) */
    /* Brushed metallic curved parabolic reflector backing dish */
    smb_push_box_ao(b, -0.0205f, 0.0055f, -0.0480f, 0.0205f, 0.0235f, -0.0452f, SMAT_METALLIC, 0.25f, 0.70f, 1.00f);
    /* Brass/copper electrode end-caps on the xenon flash tube */
    smb_push_cylinder_z(b, -0.0145f, 0.0165f, -0.0525f, -0.0468f, 0.0028f, 0.0028f, 8, 0.0f, 0, SMAT_COPPER_GOLD, SMAT_COPPER_GOLD, 0.15f);
    smb_push_cylinder_z(b,  0.0145f, 0.0165f, -0.0525f, -0.0468f, 0.0028f, 0.0028f, 8, 0.0f, 0, SMAT_COPPER_GOLD, SMAT_COPPER_GOLD, 0.15f);
    /* Internal bright horizontal glass xenon flash tube */
    smb_push_ellipsoid_ao(b, 0.0f, 0.0170f, -0.0505f,
                          0.0155f, 0.0048f, 0.0045f, 5, 12, false,
                          SMAT_LED_EMITTER, 1.0f, 0.85f, 1.0f);

    /* 6. Semi-Translucent Dark-Smoked IR Acrylic Strobe Dome (Pass 1B) */
    smb_push_ellipsoid_ao(b, 0.0f, 0.0145f, -0.0460f,
                          0.0255f, 0.0138f, 0.0115f, 7, 16, false,
                          SMAT_TRANSLUCENT, 1.0f, 0.62f, 1.00f);

    smb_finalize_passes(b);
}

/* =========================================================================
 * MODULE 4: S&S Precision Manta Strobe MS-0015 (1:1 — 75 x 51 x 33 mm)
 *
 * Signature "manta-ray / snail" winged silhouette with wide sculpted matte polymer
 * outer cradle, bold front nose bumper, rear Y-collar + 14-rib cylindrical screw
 * tailcap with warm brass/gold tactile end button (Body Color clearly prominent!),
 * AND a crystal-clear glossy curved polycarbonate dome revealing the emerald-green
 * PCB, gold SMD pads, dark microcontroller IC, horizontal brushed silver CR123A
 * battery cell with copper positive cap, and 3 metallic LED emitter bezels!
 * ========================================================================= */

static float manta_base_curve_y(float x, float z) {
    return -(z * z) * 3.8f - (x * x) * 3.0f - 0.0008f;
}

static float manta_half_width(float z) {
    float zn = (z + 0.008f) / 0.0285f;
    if (zn < -1.0f) zn = -1.0f;
    if (zn >  1.0f) zn =  1.0f;
    if (zn < 0.0f) {
        float u = -zn;
        float s = 1.0f - u * u * 0.78f;
        if (s < 0.14f) s = 0.14f;
        return 0.0260f * sqrtf(s);
    } else {
        float u = zn;
        return 0.0260f * (1.0f - 0.44f * powf(u, 1.22f));
    }
}

static float manta_dome_height(float x, float z) {
    float hw = manta_half_width(z) * 0.80f; /* Inset inside visible winged polymer rim! */
    if (hw < 0.004f) hw = 0.004f;
    float xn = x / hw;
    float zn = (z + 0.007f) / 0.0255f;
    float r2 = xn * xn * 0.92f + zn * zn * 0.86f;
    float baseY = manta_base_curve_y(x, z) + 0.0082f;
    if (r2 >= 1.0f) return baseY;
    float rearRise = (z + 0.034f) / 0.052f;
    if (rearRise < 0.0f) rearRise = 0.0f;
    if (rearRise > 1.0f) rearRise = 1.0f;
    float peak = 0.0215f + 0.0038f * rearRise;
    return baseY + peak * powf(1.0f - r2, 0.56f);
}

static void build_shell_manta(ShellMeshBuf* b) {
    /* 1. Curved Polymer Velcro Cradle & Wide Visible Winged Perimeter Rim (Body Color!) */
    const int nZ = 16;
    for (int iz = 0; iz < nZ; ++iz) {
        float za = -0.0370f + 0.0580f * ((float)iz / (float)nZ);
        float zb = -0.0370f + 0.0580f * ((float)(iz + 1) / (float)nZ);
        float wa = manta_half_width(za);
        float wb = manta_half_width(zb);
        float ia = wa * 0.78f;
        float ib = wb * 0.78f;
        float ya0 = manta_base_curve_y(wa, za);
        float yb0 = manta_base_curve_y(wb, zb);
        float ya1 = ya0 + 0.0098f;
        float yb1 = yb0 + 0.0098f;
        float yca = manta_base_curve_y(0.0f, za);
        float ycb = manta_base_curve_y(0.0f, zb);

        /* Outer perimeter side walls (+X and -X) */
        smb_push_quad_flat_ao(b,  wa, ya0, za,  wb, yb0, zb,  wb, yb1, zb,  wa, ya1, za,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.42f, 0.42f, 0.88f, 0.88f);
        smb_push_quad_flat_ao(b, -wa, ya0, za, -wa, ya1, za, -wb, yb1, zb, -wb, yb0, zb,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.42f, 0.88f, 0.88f, 0.42f);
        /* Wide visible upper polymer wing flange framing the clear dome! */
        smb_push_quad_flat_ao(b,  ia, ya1 + 0.0014f, za,  wa, ya1, za,  wb, yb1, zb,  ib, yb1 + 0.0014f, zb,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.88f, 0.98f, 0.98f, 0.88f);
        smb_push_quad_flat_ao(b, -wa, ya1, za, -ia, ya1 + 0.0014f, za, -ib, yb1 + 0.0014f, zb, -wb, yb1, zb,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.98f, 0.88f, 0.88f, 0.98f);
        /* Bottom curved Velcro pad */
        smb_push_quad_flat_ao(b, -wa, ya0, za,  wa, ya0, za,  wb, yb0, zb, -wb, yb0, zb,
                              SMAT_DARK_HARDWARE, 0,0,0,0, 0.35f, 0.35f, 0.35f, 0.35f);
        /* Internal chassis deck floor */
        smb_push_quad_flat_ao(b, -ia, yca + 0.0072f, za, -ib, ycb + 0.0072f, zb,
                                  ib, ycb + 0.0072f, zb,  ia, yca + 0.0072f, za,
                              SMAT_DARK_HARDWARE, 0,0,0,0, 0.50f, 0.50f, 0.50f, 0.50f);
    }

    /* 2. Bold Front Nose Bumper Lip (-38mm .. -29mm) & Rear Y-Shaped Neck Collar (+12mm .. +22mm) */
    {
        float yN = manta_base_curve_y(0.0f, -0.034f);
        smb_push_box_ao(b, -0.0135f, yN + 0.0010f, -0.0380f,
                            0.0135f, yN + 0.0148f, -0.0290f,
                        SMAT_BODY_FRAME, 0.0f, 0.50f, 0.98f);
    }
    {
        float yR = manta_base_curve_y(0.0f, 0.0175f);
        smb_push_cylinder_z(b, 0.0f, yR + 0.0155f, 0.0125f, 0.0220f,
                            0.0148f, 0.0142f, 18, 0.0f, 0,
                            SMAT_BODY_FRAME, SMAT_BODY_FRAME, 0.0f);
    }

    /* 3. Signature Protruding Rear Cylindrical Screw Tailcap (+22mm .. +37.5mm) + Gold/Brass End Button */
    {
        float yCap = manta_base_curve_y(0.0f, 0.028f) + 0.0155f;
        smb_push_cylinder_z(b, 0.0f, yCap, 0.0215f, 0.0246f,
                            0.0126f, 0.0126f, 18, 0.0f, 0,
                            SMAT_DARK_HARDWARE, SMAT_DARK_HARDWARE, 0.0f);
        smb_push_cylinder_z(b, 0.0f, yCap, 0.0242f, 0.0370f,
                            0.0124f, 0.0124f, 28, 0.080f, 14,
                            SMAT_BODY_FRAME, SMAT_BODY_FRAME, 0.0f);
        /* Signature Manta warm brass/gold tactile rear end-cap button! */
        smb_push_cylinder_z(b, 0.0f, yCap, 0.0366f, 0.0384f,
                            0.0074f, 0.0074f, 16, 0.0f, 0,
                            SMAT_COPPER_GOLD, SMAT_COPPER_GOLD, 0.0f);
    }

    /* 4. Dual Oval Tactile Side Push-Buttons on Left (-X) & Right (+X) Flanks (z = -0.007 m) */
    for (int side = -1; side <= 1; side += 2) {
        float sx = (float)side * (manta_half_width(-0.007f) - 0.0004f);
        float sy = manta_base_curve_y(sx, -0.007f) + 0.0114f;
        smb_push_ellipsoid_ao(b, sx, sy, -0.007f,
                              0.0030f, 0.0054f, 0.0085f, 5, 10, false,
                              SMAT_BODY_FRAME, 0.0f, 0.65f, 0.98f);
        smb_push_ellipsoid_ao(b, sx + (float)side * 0.0014f, sy, -0.007f,
                              0.0022f, 0.0038f, 0.0064f, 4, 8, false,
                              SMAT_DARK_HARDWARE, 0.0f, 0.55f, 0.85f);
    }

    /* 5. Internal Electronics CLEARLY VISIBLE THROUGH the Crystal-Clear Manta Dome! */
    {
        float yDeck = manta_base_curve_y(0.0f, -0.016f) + 0.0112f;
        /* Emerald-green front PCB board with procedural circuit traces */
        smb_push_box_ao(b, -0.0155f, yDeck - 0.0024f, -0.0265f,
                            0.0155f, yDeck + 0.0022f, -0.0055f,
                        SMAT_PCB_GOLD, 0.14f, 0.65f, 0.96f);
        /* Black square microcontroller IC chip mounted on front PCB */
        smb_push_box_ao(b, -0.0048f, yDeck + 0.0020f, -0.0235f,
                            0.0048f, yDeck + 0.0038f, -0.0160f,
                        SMAT_DARK_HARDWARE, 0.0f, 0.72f, 0.95f);
        /* Gold SMD capacitor / contact strips flanking the IC */
        smb_push_box_ao(b, -0.0125f, yDeck + 0.0020f, -0.0225f, -0.0082f, yDeck + 0.0034f, -0.0185f,
                        SMAT_COPPER_GOLD, 0.0f, 0.80f, 0.98f);
        smb_push_box_ao(b,  0.0082f, yDeck + 0.0020f, -0.0225f,  0.0125f, yDeck + 0.0034f, -0.0185f,
                        SMAT_COPPER_GOLD, 0.0f, 0.80f, 0.98f);

        /* Internal horizontal brushed silver CR123A battery cylinder down the center spine */
        float yBat = manta_base_curve_y(0.0f, 0.004f) + 0.0150f;
        smb_push_cylinder_z(b, 0.0f, yBat, -0.0090f, 0.0145f,
                            0.0070f, 0.0070f, 16, 0.0f, 0,
                            SMAT_METALLIC, SMAT_METALLIC, 0.08f);
        /* Copper positive battery contact cap on the front face of the CR123A */
        smb_push_cylinder_z(b, 0.0f, yBat, -0.0108f, -0.0088f,
                            0.0052f, 0.0052f, 12, 0.0f, 0,
                            SMAT_COPPER_GOLD, SMAT_COPPER_GOLD, 0.06f);
    }

    /* 6. 3 Metallic LED Emitter Reflector Pods + Recessed High-Output LED Dies */
    const float ledPos[3][3] = {
        {  0.0000f, 0.0235f, -0.0065f }, /* Primary central high-output crown LED above battery */
        { -0.0105f, 0.0155f, -0.0140f }, /* Forward-left wing emitter */
        {  0.0105f, 0.0155f, -0.0140f }  /* Forward-right wing emitter */
    };
    for (int l = 0; l < 3; ++l) {
        float lx = ledPos[l][0], ly = ledPos[l][1], lz = ledPos[l][2];
        float rBezel = (l == 0) ? 0.0062f : 0.0042f;
        float rDie   = (l == 0) ? 0.0044f : 0.0028f;
        /* Metallic emitter reflector bezel */
        smb_push_cylinder_y(b, lx, ly - 0.0028f, ly + 0.0008f, lz,
                            rBezel * 0.85f, rBezel, 14,
                            SMAT_METALLIC, SMAT_METALLIC, 0.22f, 0.72f, 1.00f);
        /* Glowing internal LED emitter die */
        smb_push_ellipsoid_ao(b, lx, ly + 0.0008f, lz,
                              rDie, 0.0022f, rDie, 4, 10, true,
                              SMAT_LED_EMITTER, 1.0f, 0.85f, 1.0f);
    }

    /* 7. Crystal-Clear Glossy Swept Polymer Dome (Pass 1B — smooth analytical normals!) */
    const int dZ = 16;
    const int dX = 16;
    for (int iz = 0; iz < dZ; ++iz) {
        float za = -0.0305f + 0.0470f * ((float)iz / (float)dZ);
        float zb = -0.0305f + 0.0470f * ((float)(iz + 1) / (float)dZ);
        float wa = manta_half_width(za) * 0.80f;
        float wb = manta_half_width(zb) * 0.80f;

        for (int ix = 0; ix < dX; ++ix) {
            float ua = -1.0f + 2.0f * ((float)ix / (float)dX);
            float ub = -1.0f + 2.0f * ((float)(ix + 1) / (float)dX);

            float pts[4][3] = {
                { ua * wa, manta_dome_height(ua * wa, za), za },
                { ub * wa, manta_dome_height(ub * wa, za), za },
                { ub * wb, manta_dome_height(ub * wb, zb), zb },
                { ua * wb, manta_dome_height(ua * wb, zb), zb }
            };
            float nrm[4][3];
            float gW[4];
            float ao[4];
            const float eps = 0.0014f;
            for (int k = 0; k < 4; ++k) {
                float px = pts[k][0], pz = pts[k][2];
                float dhdx = (manta_dome_height(px + eps, pz) - manta_dome_height(px - eps, pz)) / (2.0f * eps);
                float dhdz = (manta_dome_height(px, pz + eps) - manta_dome_height(px, pz - eps)) / (2.0f * eps);
                nrm[k][0] = -dhdx;
                nrm[k][1] =  1.0f;
                nrm[k][2] = -dhdz;

                float best = 0.24f;
                for (int l = 0; l < 3; ++l) {
                    float dx = pts[k][0] - ledPos[l][0];
                    float dz = pts[k][2] - ledPos[l][2];
                    float d2 = dx * dx + dz * dz;
                    float w  = 0.24f + 0.76f * expf(-d2 * 6200.0f);
                    if (w > best) best = w;
                }
                gW[k] = best;
                float edgeT = fminf(1.0f, fabsf(px) / fmaxf(0.004f, manta_half_width(pz) * 0.80f));
                ao[k] = 1.0f - 0.26f * edgeT * edgeT;
            }

            smb_push_tri_smooth_ccw(b,
                pts[0][0], pts[0][1], pts[0][2], nrm[0][0], nrm[0][1], nrm[0][2], gW[0], ao[0],
                pts[3][0], pts[3][1], pts[3][2], nrm[3][0], nrm[3][1], nrm[3][2], gW[3], ao[3],
                pts[2][0], pts[2][1], pts[2][2], nrm[2][0], nrm[2][1], nrm[2][2], gW[2], ao[2],
                SMAT_TRANSLUCENT);
            smb_push_tri_smooth_ccw(b,
                pts[0][0], pts[0][1], pts[0][2], nrm[0][0], nrm[0][1], nrm[0][2], gW[0], ao[0],
                pts[2][0], pts[2][1], pts[2][2], nrm[2][0], nrm[2][1], nrm[2][2], gW[2], ao[2],
                pts[1][0], pts[1][1], pts[1][2], nrm[1][0], nrm[1][1], nrm[1][2], gW[1], ao[1],
                SMAT_TRANSLUCENT);
        }
    }

    smb_finalize_passes(b);
}

/* =========================================================================
 * MODULE 5: Adventure Tactical Trilobyte Gen 4 (1:1 — 82 x 56 x 32 mm)
 *
 * Thick sculpted matte polymer lower chassis + wide perimeter bumper frame +
 * twin deep-recessed side switch bays w/ ribbed sliders & MultiVibe nubs +
 * flush vertically-ribbed rear battery door latch (Body Color clearly visible!)
 * + semi-translucent milky-frosted 180-deg polycarbonate carapace subtly
 * revealing the dark internal spider ribs, circular green PCB puck, metallic
 * reflector ring, and tri-lobe multi-LED emitter array!
 * ========================================================================= */

static float trilobyte_base_curve_y(float x, float z) {
    return -(z * z) * 3.6f - (x * x) * 3.0f - 0.0008f;
}

static float trilobyte_half_width(float z) {
    float zn = z / 0.041f;
    if (zn < -1.0f) zn = -1.0f;
    if (zn >  1.0f) zn =  1.0f;
    float taper = (zn > 0.0f) ? (1.0f - 0.14f * zn) : 1.0f;
    float s = 1.0f - zn * zn * 0.76f;
    if (s < 0.16f) s = 0.16f;
    return 0.0285f * sqrtf(s) * taper;
}

static float trilobyte_dome_height(float x, float z) {
    float hw = trilobyte_half_width(z) * 0.79f; /* Inset inside wide polymer perimeter bumper! */
    if (hw < 0.004f) hw = 0.004f;
    float xn = x / hw;
    float zn = (z + 0.002f) / 0.032f;
    float r2 = xn * xn * 0.92f + zn * zn * 0.90f;
    float baseY = trilobyte_base_curve_y(x, z) + 0.0108f;
    if (r2 >= 1.0f) return baseY;
    return baseY + 0.0218f * powf(1.0f - r2, 0.52f);
}

static void build_shell_trilobyte(ShellMeshBuf* b) {
    /* 1. Curved Sculpted Polymer Lower Chassis Tray & Wide Perimeter Bumper Frame (Body Color!) */
    const int nZ = 16;
    for (int iz = 0; iz < nZ; ++iz) {
        float za = -0.0410f + 0.0820f * ((float)iz / (float)nZ);
        float zb = -0.0410f + 0.0820f * ((float)(iz + 1) / (float)nZ);
        float wa = trilobyte_half_width(za);
        float wb = trilobyte_half_width(zb);
        float ia = wa * 0.77f;
        float ib = wb * 0.77f;
        float ya0 = trilobyte_base_curve_y(wa, za);
        float yb0 = trilobyte_base_curve_y(wb, zb);
        float ya1 = ya0 + 0.0118f;
        float yb1 = yb0 + 0.0118f;
        float yca = trilobyte_base_curve_y(0.0f, za);
        float ycb = trilobyte_base_curve_y(0.0f, zb);

        /* Outer perimeter chassis walls (+X and -X) */
        smb_push_quad_flat_ao(b,  wa, ya0, za,  wb, yb0, zb,  wb, yb1, zb,  wa, ya1, za,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.42f, 0.42f, 0.88f, 0.88f);
        smb_push_quad_flat_ao(b, -wa, ya0, za, -wa, ya1, za, -wb, yb1, zb, -wb, yb0, zb,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.42f, 0.88f, 0.88f, 0.42f);
        /* Wide visible upper polymer bumper shoulder framing the frosted dome */
        smb_push_quad_flat_ao(b,  ia, ya1 + 0.0014f, za,  wa, ya1, za,  wb, yb1, zb,  ib, yb1 + 0.0014f, zb,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.88f, 0.98f, 0.98f, 0.88f);
        smb_push_quad_flat_ao(b, -wa, ya1, za, -ia, ya1 + 0.0014f, za, -ib, yb1 + 0.0014f, zb, -wb, yb1, zb,
                              SMAT_BODY_FRAME, 0,0,0,0, 0.98f, 0.88f, 0.88f, 0.98f);
        /* Bottom curved Velcro pad */
        smb_push_quad_flat_ao(b, -wa, ya0, za,  wa, ya0, za,  wb, yb0, zb, -wb, yb0, zb,
                              SMAT_DARK_HARDWARE, 0,0,0,0, 0.35f, 0.35f, 0.35f, 0.35f);
        /* Inner dark base deck */
        smb_push_quad_flat_ao(b, -ia, yca + 0.0094f, za, -ib, ycb + 0.0094f, zb,
                                  ib, ycb + 0.0094f, zb,  ia, yca + 0.0094f, za,
                              SMAT_DARK_HARDWARE, 0,0,0,0, 0.50f, 0.50f, 0.50f, 0.50f);
    }

    /* Front rounded polymer nose bumper shelf (-41.5mm .. -31.5mm) */
    {
        float yN = trilobyte_base_curve_y(0.0f, -0.037f);
        smb_push_box_ao(b, -0.0155f, yN + 0.0015f, -0.0412f,
                            0.0155f, yN + 0.0142f, -0.0315f,
                        SMAT_BODY_FRAME, 0.0f, 0.48f, 0.98f);
    }

    /* 2. Twin Deep Recessed Oval Side Switch Bays w/ Ribbed Sliding Thumb-Switches (+X & -X) */
    for (int side = -1; side <= 1; side += 2) {
        float sx = (float)side * (trilobyte_half_width(0.0f) - 0.0005f);
        float sy = trilobyte_base_curve_y(sx, 0.0f) + 0.0084f;
        smb_push_ellipsoid_ao(b, sx + (float)side * 0.0006f, sy, 0.000f,
                              0.0024f, 0.0054f, 0.0148f, 4, 10, false,
                              SMAT_DARK_HARDWARE, 0.0f, 0.45f, 0.72f);
        for (int r = -2; r <= 2; ++r) {
            float rz = (float)r * 0.0034f;
            float x0 = (side > 0) ? (sx - 0.0005f) : (sx - 0.0038f);
            float x1 = (side > 0) ? (sx + 0.0038f) : (sx + 0.0005f);
            smb_push_box_ao(b, x0, sy - 0.0028f, rz - 0.0012f,
                               x1, sy + 0.0028f, rz + 0.0012f,
                            SMAT_BODY_FRAME, 0.0f, 0.65f, 0.98f);
        }
        /* MultiVibe raised tactile position nubs above the switch bay */
        for (int n = -1; n <= 1; n += 2) {
            float nz = (float)n * 0.0095f;
            smb_push_ellipsoid_ao(b, sx * 0.93f, sy + 0.0064f, nz,
                                  0.0018f, 0.0016f, 0.0018f, 3, 6, false,
                                  SMAT_BODY_FRAME, 0.0f, 0.72f, 1.00f);
        }
    }

    /* 3. Flush-Integrated Rear Arched Battery Door Latch (+29mm .. +41.5mm) w/ 7 Vertical Ribs */
    {
        float yBase = trilobyte_base_curve_y(0.0f, 0.036f);
        smb_push_box_ao(b, -0.0150f, yBase + 0.0020f, 0.0295f,
                            0.0150f, yBase + 0.0195f, 0.0414f,
                        SMAT_BODY_FRAME, 0.0f, 0.50f, 0.98f);
        for (int r = -3; r <= 3; ++r) {
            float rx = (float)r * 0.0036f;
            smb_push_box_ao(b, rx - 0.0009f, yBase + 0.0040f, 0.0406f,
                               rx + 0.0009f, yBase + 0.0185f, 0.0424f,
                            SMAT_DARK_HARDWARE, 0.0f, 0.50f, 0.85f);
        }
    }

    /* 4. Internal Electronics SUBTLY VISIBLE THROUGH the Milky-Frosted Trilobyte Carapace! */
    {
        float yDeck = trilobyte_base_curve_y(0.0f, -0.002f) + 0.0110f;
        /* Circular dark-green fiberglass PCB puck */
        smb_push_cylinder_y(b, 0.0f, yDeck, yDeck + 0.0028f, -0.002f,
                            0.0158f, 0.0152f, 18,
                            SMAT_PCB_GOLD, SMAT_PCB_GOLD, 0.14f, 0.65f, 0.92f);
        /* Brushed metallic circular optical reflector ring */
        smb_push_cylinder_y(b, 0.0f, yDeck + 0.0028f, yDeck + 0.0076f, -0.002f,
                            0.0108f, 0.0124f, 18,
                            SMAT_METALLIC, SMAT_METALLIC, 0.28f, 0.75f, 1.00f);
        /* Dark internal spider divider struts */
        smb_push_box_ao(b, -0.0014f, yDeck + 0.0028f, -0.022f, 0.0014f, yDeck + 0.0085f, 0.018f,
                        SMAT_DARK_HARDWARE, 0.05f, 0.55f, 0.88f);
        smb_push_box_ao(b, -0.018f, yDeck + 0.0028f, -0.0034f, 0.018f, yDeck + 0.0085f, -0.0006f,
                        SMAT_DARK_HARDWARE, 0.05f, 0.55f, 0.88f);
        /* Central main multi-spectrum LED emitter + 3 radial tri-lobe auxiliary emitters */
        smb_push_ellipsoid_ao(b, 0.0f, yDeck + 0.0086f, -0.002f,
                              0.0054f, 0.0026f, 0.0054f, 4, 12, true,
                              SMAT_LED_EMITTER, 1.0f, 0.88f, 1.0f);
        const float triAng[3] = { -1.5708f, 0.5236f, 2.6180f };
        for (int k = 0; k < 3; ++k) {
            float ex = 0.0082f * cosf(triAng[k]);
            float ez = -0.002f + 0.0082f * sinf(triAng[k]);
            smb_push_ellipsoid_ao(b, ex, yDeck + 0.0074f, ez,
                                  0.0028f, 0.0018f, 0.0028f, 4, 8, true,
                                  SMAT_LED_EMITTER, 0.92f, 0.85f, 1.0f);
        }
    }

    /* 5. Semi-Translucent Milky-Frosted 180-Degree Carapace Dome (Pass 1B — smooth normals!) */
    const int dZ = 16;
    const int dX = 16;
    for (int iz = 0; iz < dZ; ++iz) {
        float za = -0.0330f + 0.0620f * ((float)iz / (float)dZ);
        float zb = -0.0330f + 0.0620f * ((float)(iz + 1) / (float)dZ);
        float wa = trilobyte_half_width(za) * 0.79f;
        float wb = trilobyte_half_width(zb) * 0.79f;

        for (int ix = 0; ix < dX; ++ix) {
            float ua = -1.0f + 2.0f * ((float)ix / (float)dX);
            float ub = -1.0f + 2.0f * ((float)(ix + 1) / (float)dX);

            float pts[4][3] = {
                { ua * wa, trilobyte_dome_height(ua * wa, za), za },
                { ub * wa, trilobyte_dome_height(ub * wa, za), za },
                { ub * wb, trilobyte_dome_height(ub * wb, zb), zb },
                { ua * wb, trilobyte_dome_height(ua * wb, zb), zb }
            };
            float nrm[4][3];
            float gW[4];
            float ao[4];
            const float eps = 0.0014f;
            for (int k = 0; k < 4; ++k) {
                float px = pts[k][0], pz = pts[k][2];
                float dhdx = (trilobyte_dome_height(px + eps, pz) - trilobyte_dome_height(px - eps, pz)) / (2.0f * eps);
                float dhdz = (trilobyte_dome_height(px, pz + eps) - trilobyte_dome_height(px, pz - eps)) / (2.0f * eps);
                nrm[k][0] = -dhdx;
                nrm[k][1] =  1.0f;
                nrm[k][2] = -dhdz;

                float d2 = px * px * 1.15f + (pz + 0.002f) * (pz + 0.002f) * 0.95f;
                gW[k] = 0.52f + 0.48f * expf(-d2 * 2200.0f);
                float edgeT = fminf(1.0f, fabsf(px) / fmaxf(0.004f, trilobyte_half_width(pz) * 0.79f));
                ao[k] = 1.0f - 0.30f * edgeT * edgeT;
            }

            smb_push_tri_smooth_ccw(b,
                pts[0][0], pts[0][1], pts[0][2], nrm[0][0], nrm[0][1], nrm[0][2], gW[0], ao[0],
                pts[3][0], pts[3][1], pts[3][2], nrm[3][0], nrm[3][1], nrm[3][2], gW[3], ao[3],
                pts[2][0], pts[2][1], pts[2][2], nrm[2][0], nrm[2][1], nrm[2][2], gW[2], ao[2],
                SMAT_TRANSLUCENT);
            smb_push_tri_smooth_ccw(b,
                pts[0][0], pts[0][1], pts[0][2], nrm[0][0], nrm[0][1], nrm[0][2], gW[0], ao[0],
                pts[2][0], pts[2][1], pts[2][2], nrm[2][0], nrm[2][1], nrm[2][2], gW[2], ao[2],
                pts[1][0], pts[1][1], pts[1][2], nrm[1][0], nrm[1][1], nrm[1][2], gW[1], ao[1],
                SMAT_TRANSLUCENT);
        }
    }

    smb_finalize_passes(b);
}

/* =========================================================================
 * MODULE 6: Cyalume 6-inch Tactical ChemLight / Glowstick (150 x 15 mm)
 *
 * Modeled after real military MOLLE/helmet glowsticks:
 *   - Flared hexagonal/cylindrical top cap collar (+Z = +61..+74 mm)
 *   - Translucent glowing polyethylene tube (-55..+61 mm) with internal glowing
 *     chemiluminescent core rod so center shines bright white-tinted while edges
 *     saturate richly in R / G / B / Y / Cyan / IR
 *   - Tapered bottom pinch base + iconic J-hook lanyard clip (-75..-55 mm)
 *   - Scales independently in Length (Z) and Thickness (X, Y) via uScale vec3!
 * ========================================================================= */
static void build_shell_glowstick(ShellMeshBuf* b) {
    const float cy = 0.0092f; /* sits cleanly against MOLLE / helmet surface (y=0) */
    const float pi = 3.14159265358979323846f;

    /* 1. Inner glowing chemiluminescent liquid core rod (Pass 1A opaque emissive heart) */
    smb_push_cylinder_z(b, 0.0f, cy, -0.052f, 0.064f, 0.0052f, 0.0052f, 10,
                        0.0f, 0, SMAT_LED_EMITTER, SMAT_LED_EMITTER, 1.00f);

    /* 2. Bottom tapered pinch collar + iconic J-hook lanyard clip (Pass 1A tinted polymer) */
    {
        const int segs = 10;
        float zA = -0.055f, rA = 0.0074f;
        float zB = -0.063f, rB = 0.0046f;
        for (int i = 0; i < segs; ++i) {
            float a0 = (2.0f * pi) * ((float)i / (float)segs);
            float a1 = (2.0f * pi) * ((float)(i + 1) / (float)segs);
            float c0 = cosf(a0), s0 = sinf(a0);
            float c1 = cosf(a1), s1 = sinf(a1);
            smb_push_tri_smooth_ccw(b,
                rA * c0, cy + rA * s0, zA, c0, s0, -0.35f, 0.65f, 0.85f,
                rA * c1, cy + rA * s1, zA, c1, s1, -0.35f, 0.65f, 0.85f,
                rB * c1, cy + rB * s1, zB, c1, s1, -0.35f, 0.45f, 0.78f,
                SMAT_ACCENT_SWITCH);
            smb_push_tri_smooth_ccw(b,
                rA * c0, cy + rA * s0, zA, c0, s0, -0.35f, 0.65f, 0.85f,
                rB * c1, cy + rB * s1, zB, c1, s1, -0.35f, 0.45f, 0.78f,
                rB * c0, cy + rB * s0, zB, c0, s0, -0.35f, 0.45f, 0.78f,
                SMAT_ACCENT_SWITCH);
        }
        /* Sculpted J-hook neck + bottom curl + open hook tip (just like Cyalume ChemLight!) */
        smb_push_box_ao(b, -0.0046f, cy - 0.0022f, -0.0725f, -0.0014f, cy + 0.0022f, -0.0620f,
                        SMAT_ACCENT_SWITCH, 0.40f, 0.76f, 0.90f);
        smb_push_box_ao(b, -0.0044f, cy - 0.0022f, -0.0752f,  0.0044f, cy + 0.0022f, -0.0718f,
                        SMAT_ACCENT_SWITCH, 0.35f, 0.72f, 0.86f);
        smb_push_box_ao(b,  0.0016f, cy - 0.0022f, -0.0725f,  0.0046f, cy + 0.0022f, -0.0668f,
                        SMAT_ACCENT_SWITCH, 0.38f, 0.76f, 0.88f);
    }

    /* 3. Main translucent polyethylene glowing cylinder tube (Pass 1B + Pass 1C 3D bloom) */
    smb_push_cylinder_z(b, 0.0f, cy, -0.056f, 0.062f, 0.0077f, 0.0077f, 14,
                        0.0f, 0, SMAT_TRANSLUCENT, SMAT_TRANSLUCENT, 1.00f);

    /* 4. Top flared hexagonal/cylindrical Cyalume cap collar (+60..+74 mm) */
    {
        const int segs = 12;
        float zNeck = 0.059f, rNeck = 0.0077f;
        float zBot  = 0.062f, rCap  = 0.0098f;
        float zTop  = 0.0745f;
        for (int i = 0; i < segs; ++i) {
            float a0 = (2.0f * pi) * ((float)i / (float)segs);
            float a1 = (2.0f * pi) * ((float)(i + 1) / (float)segs);
            float c0 = cosf(a0), s0 = sinf(a0);
            float c1 = cosf(a1), s1 = sinf(a1);
            smb_push_tri_smooth_ccw(b,
                rNeck * c0, cy + rNeck * s0, zNeck, c0, s0, -0.45f, 0.90f, 0.86f,
                rNeck * c1, cy + rNeck * s1, zNeck, c1, s1, -0.45f, 0.90f, 0.86f,
                rCap  * c1, cy + rCap  * s1, zBot,  c1, s1, -0.45f, 0.85f, 0.92f,
                SMAT_TRANSLUCENT);
            smb_push_tri_smooth_ccw(b,
                rNeck * c0, cy + rNeck * s0, zNeck, c0, s0, -0.45f, 0.90f, 0.86f,
                rCap  * c1, cy + rCap  * s1, zBot,  c1, s1, -0.45f, 0.85f, 0.92f,
                rCap  * c0, cy + rCap  * s0, zBot,  c0, s0, -0.45f, 0.85f, 0.92f,
                SMAT_TRANSLUCENT);
            smb_push_tri_smooth_ccw(b,
                rCap * c0, cy + rCap * s0, zBot, c0, s0, 0.0f, 0.82f, 0.90f,
                rCap * c1, cy + rCap * s1, zBot, c1, s1, 0.0f, 0.82f, 0.90f,
                rCap * c1, cy + rCap * s1, zTop, c1, s1, 0.0f, 0.78f, 0.96f,
                SMAT_TRANSLUCENT);
            smb_push_tri_smooth_ccw(b,
                rCap * c0, cy + rCap * s0, zBot, c0, s0, 0.0f, 0.82f, 0.90f,
                rCap * c1, cy + rCap * s1, zTop, c1, s1, 0.0f, 0.78f, 0.96f,
                rCap * c0, cy + rCap * s0, zTop, c0, s0, 0.0f, 0.78f, 0.96f,
                SMAT_TRANSLUCENT);
            smb_push_tri_smooth_ccw(b,
                0.0f,      cy,             zTop, 0.0f, 0.0f, 1.0f, 0.80f, 0.98f,
                rCap * c0, cy + rCap * s0, zTop, 0.0f, 0.0f, 1.0f, 0.78f, 0.95f,
                rCap * c1, cy + rCap * s1, zTop, 0.0f, 0.0f, 1.0f, 0.78f, 0.95f,
                SMAT_TRANSLUCENT);
        }
    }

    smb_finalize_passes(b);
}

/* =========================================================================
 * MODULE 7: Flexible Laser-Cut Cordura + SOLAS IR Velcro Patch (89 x 51 x 2.8 mm)
 *
 * Real-world 3.5" x 2.0" tactical Velcro IR patch subdivided into a 16 x 8
 * flexible grid so the vertex shader can wrap it smoothly onto curved helmets,
 * rounded pouches, shoulder straps, and curved plate carriers with zero floating corners!
 *   - Bottom black hook-Velcro base rim (y = 0.0 .. 1.1 mm)
 *   - Top matte woven Cordura + recessed SOLAS IR retro-reflective film (y = 1.1 .. 2.8 mm)
 *   - Width along X (89 mm), Height along Z (51 mm), flush at y = 0!
 * ========================================================================= */
static void build_shell_ir_patch(ShellMeshBuf* b) {
    const int nx = 16;
    const int nz = 8;
    const float hxT = 0.0445f, hzT = 0.0255f; /* Top Cordura slab (89 x 51 mm) */
    const float hxB = 0.0451f, hzB = 0.0261f; /* Hook-Velcro lip (90.2 x 52.2 mm) */
    const float y0  = 0.0000f, y1  = 0.0011f, y2 = 0.0028f;

    /* 1. Subdivided 16x8 top Cordura/SOLAS face (+Y) & bottom Velcro face (-Y) */
    for (int iz = 0; iz < nz; ++iz) {
        float tz0 = (float)iz / (float)nz;
        float tz1 = (float)(iz + 1) / (float)nz;
        float zt0 = -hzT + 2.0f * hzT * tz0;
        float zt1 = -hzT + 2.0f * hzT * tz1;
        float zb0 = -hzB + 2.0f * hzB * tz0;
        float zb1 = -hzB + 2.0f * hzB * tz1;
        for (int ix = 0; ix < nx; ++ix) {
            float tx0 = (float)ix / (float)nx;
            float tx1 = (float)(ix + 1) / (float)nx;
            float xt0 = -hxT + 2.0f * hxT * tx0;
            float xt1 = -hxT + 2.0f * hxT * tx1;
            float xb0 = -hxB + 2.0f * hxB * tx0;
            float xb1 = -hxB + 2.0f * hxB * tx1;

            /* Top face (+Y, matId = SMAT_BODY_FRAME) */
            smb_push_quad_flat_ao(b,
                xt0, y2, zt1,  xt1, y2, zt1,  xt1, y2, zt0,  xt0, y2, zt0,
                SMAT_BODY_FRAME, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f);
            /* Bottom backing face (-Y, matId = SMAT_DARK_HARDWARE) */
            smb_push_quad_flat_ao(b,
                xb0, y0, zb0,  xb1, y0, zb0,  xb1, y0, zb1,  xb0, y0, zb1,
                SMAT_DARK_HARDWARE, 0.0f, 0.0f, 0.0f, 0.0f, 0.45f, 0.45f, 0.45f, 0.45f);
        }
    }

    /* 2. Subdivided perimeter walls (Velcro lower rim y0..y1 + Cordura upper lip y1..y2) */
    for (int ix = 0; ix < nx; ++ix) {
        float tx0 = (float)ix / (float)nx;
        float tx1 = (float)(ix + 1) / (float)nx;
        float xt0 = -hxT + 2.0f * hxT * tx0, xt1 = -hxT + 2.0f * hxT * tx1;
        float xb0 = -hxB + 2.0f * hxB * tx0, xb1 = -hxB + 2.0f * hxB * tx1;
        /* +Z edge (top edge) */
        smb_push_quad_flat_ao(b, xb0, y0,  hzB, xb1, y0,  hzB, xb1, y1,  hzB, xb0, y1,  hzB,
                              SMAT_DARK_HARDWARE, 0.0f, 0.0f, 0.0f, 0.0f, 0.45f, 0.45f, 0.72f, 0.72f);
        smb_push_quad_flat_ao(b, xt0, y1,  hzT, xt1, y1,  hzT, xt1, y2,  hzT, xt0, y2,  hzT,
                              SMAT_BODY_FRAME,    0.0f, 0.0f, 0.0f, 0.0f, 0.78f, 0.78f, 0.96f, 0.96f);
        /* -Z edge (bottom edge) */
        smb_push_quad_flat_ao(b, xb1, y0, -hzB, xb0, y0, -hzB, xb0, y1, -hzB, xb1, y1, -hzB,
                              SMAT_DARK_HARDWARE, 0.0f, 0.0f, 0.0f, 0.0f, 0.45f, 0.45f, 0.72f, 0.72f);
        smb_push_quad_flat_ao(b, xt1, y1, -hzT, xt0, y1, -hzT, xt0, y2, -hzT, xt1, y2, -hzT,
                              SMAT_BODY_FRAME,    0.0f, 0.0f, 0.0f, 0.0f, 0.78f, 0.78f, 0.96f, 0.96f);
        /* Velcro lip ledge (+Y step between hxB/hzB and hxT/hzT) */
        smb_push_quad_flat_ao(b, xb0, y1,  hzB, xb1, y1,  hzB, xt1, y1,  hzT, xt0, y1,  hzT,
                              SMAT_DARK_HARDWARE, 0.0f, 0.0f, 0.0f, 0.0f, 0.70f, 0.70f, 0.72f, 0.72f);
        smb_push_quad_flat_ao(b, xt0, y1, -hzT, xt1, y1, -hzT, xb1, y1, -hzB, xb0, y1, -hzB,
                              SMAT_DARK_HARDWARE, 0.0f, 0.0f, 0.0f, 0.0f, 0.72f, 0.72f, 0.70f, 0.70f);
    }
    for (int iz = 0; iz < nz; ++iz) {
        float tz0 = (float)iz / (float)nz;
        float tz1 = (float)(iz + 1) / (float)nz;
        float zt0 = -hzT + 2.0f * hzT * tz0, zt1 = -hzT + 2.0f * hzT * tz1;
        float zb0 = -hzB + 2.0f * hzB * tz0, zb1 = -hzB + 2.0f * hzB * tz1;
        /* +X edge */
        smb_push_quad_flat_ao(b,  hxB, y0, zb1,  hxB, y0, zb0,  hxB, y1, zb0,  hxB, y1, zb1,
                              SMAT_DARK_HARDWARE, 0.0f, 0.0f, 0.0f, 0.0f, 0.45f, 0.45f, 0.72f, 0.72f);
        smb_push_quad_flat_ao(b,  hxT, y1, zt1,  hxT, y1, zt0,  hxT, y2, zt0,  hxT, y2, zt1,
                              SMAT_BODY_FRAME,    0.0f, 0.0f, 0.0f, 0.0f, 0.78f, 0.78f, 0.96f, 0.96f);
        /* -X edge */
        smb_push_quad_flat_ao(b, -hxB, y0, zb0, -hxB, y0, zb1, -hxB, y1, zb1, -hxB, y1, zb0,
                              SMAT_DARK_HARDWARE, 0.0f, 0.0f, 0.0f, 0.0f, 0.45f, 0.45f, 0.72f, 0.72f);
        smb_push_quad_flat_ao(b, -hxT, y1, zt0, -hxT, y1, zt1, -hxT, y2, zt1, -hxT, y2, zt0,
                              SMAT_BODY_FRAME,    0.0f, 0.0f, 0.0f, 0.0f, 0.78f, 0.78f, 0.96f, 0.96f);
        /* Velcro lip ledge */
        smb_push_quad_flat_ao(b,  hxT, y1, zt1,  hxB, y1, zb1,  hxB, y1, zb0,  hxT, y1, zt0,
                              SMAT_DARK_HARDWARE, 0.0f, 0.0f, 0.0f, 0.0f, 0.72f, 0.70f, 0.70f, 0.72f);
        smb_push_quad_flat_ao(b, -hxB, y1, zb1, -hxT, y1, zt1, -hxT, y1, zt0, -hxB, y1, zb0,
                              SMAT_DARK_HARDWARE, 0.0f, 0.0f, 0.0f, 0.0f, 0.70f, 0.72f, 0.72f, 0.70f);
    }
    smb_finalize_passes(b);
}

/* Return the exact local-space coordinates (in meters) of the module's internal light source
 * so Pass 2 (SDF additive bloom & flare) locks 1:1 onto the internal emitter! */
static void get_shell_internal_light_local(int shellModel, float* ox, float* oy, float* oz) {
    switch (shellModel) {
        case SHELL_VLITE:
            *ox = 0.0f; *oy = 0.0102f; *oz = 0.002f;
            break;
        case SHELL_HELSTAR6:
            *ox = 0.0f; *oy = 0.0275f; *oz = -0.001f;
            break;
        case SHELL_MS2000:
            *ox = 0.0f; *oy = 0.0210f; *oz = -0.0495f;
            break;
        case SHELL_MANTA:
            *ox = 0.0f; *oy = 0.0255f; *oz = -0.0070f;
            break;
        case SHELL_TRILOBYTE:
            *ox = 0.0f; *oy = 0.0275f; *oz = -0.0020f;
            break;
        case SHELL_GLOWSTICK:
            *ox = 0.0f; *oy = 0.0092f; *oz = 0.0040f;
            break;
        case SHELL_IR_PATCH:
            *ox = 0.0f; *oy = 0.0030f; *oz = 0.0000f;
            break;
        default:
            *ox = 0.0f; *oy = 0.0f; *oz = 0.0f;
            break;
    }
}

/* =========================================================================
 * OpenGL 3.3 Core (#version 140) 3D Physical Module Shell Shaders
 *
 * - Exact DK2 row-major matrix convention: (vec4(wp, 1.0) * uView) * uProj.
 * - Exact DK2 `layout(std140) uniform uniforms` block & `inTex7` 3x3 PCF shadow map
 *   so modules match DK2's real map sunlight, sky/ground ambient, and building shadows!
 * - True Linear Color Space (`pow(sRGB, 2.2)`) for rich, vivid, authentic Body Colors.
 * - Procedural tactical micro-surface detail (bead-blasted polymer grain, frosted optics,
 *   PCB circuit traces, brushed aluminum streaks) + baked contact/crevice AO (`vAo`).
 * - True Two-Pass alpha blending on `SMAT_TRANSLUCENT` revealing internal electronics!
 * ========================================================================= */

static const char* const k_shellVertSrc =
    "#version 140\n"
    "in vec3 inPos;\n"
    "in vec3 inNorm;\n"
    "in vec3 inMatGlowAo;\n"
    "layout(std140) uniform uniforms {\n"
    "    vec4  inMapSize;\n"
    "    vec3  inEyePos;\n"
    "    float inTime;\n"
    "    vec4  inScreenResolution;\n"
    "    vec4  inFloorShadowsParams;\n"
    "    vec3  inFloorShadowsStrength;\n"
    "    float inWaterClarity;\n"
    "    vec3  inAmbientColors[4];\n"
    "    vec2  inZLinearConversion;\n"
    "    float inFarPlane;\n"
    "    float inInvFarPlane;\n"
    "    float inWindSpeed_padding;\n"
    "    float inWindSpeed;\n"
    "    vec2  inWindDirection;\n"
    "    vec3  inLightDirColor;\n"
    "    float inCloudOpacity;\n"
    "    vec3  inLightDir;\n"
    "    float inDecalAtlasAspectRatio;\n"
    "    mat4  inLightMatrix;\n"
    "    vec4  inShadowSize;\n"
    "};\n"
    "uniform mat4  uView;\n"
    "uniform mat4  uProj;\n"
    "uniform vec3  uOrigin;\n"
    "uniform vec3  uAxisX;\n"
    "uniform vec3  uAxisY;\n"
    "uniform vec3  uAxisZ;\n"
    "uniform vec3  uScale;\n" /* (thickX, thickY, lengthZ) for non-uniform scaling (e.g. glowstick length/thickness) */
    "uniform vec4  uSceneFlags;\n" /* x=hasUBO, y=hasShadowMap, z=passMode(0=opaque,1=translucent,2=3D bloom), w=expandMeters */
    "uniform vec4  uPatchCurve;\n" /* x=curvX(1/m), y=curvZ(1/m), z=enableBend(>0.5 for IR patch), w=0 */
    "out vec3  vWorldPos;\n"
    "out vec3  vWorldNorm;\n"
    "out vec3  vLocalMm;\n"
    "out vec4  vLightSpacePos;\n"
    "out float vMatId;\n"
    "out float vGlowW;\n"
    "out float vAo;\n"
    "void main() {\n"
    "    vec3 sc = max(uScale, vec3(0.001));\n"
    "    vec3 p  = inPos * sc;\n"
    "    vec3 invSc = vec3(1.0) / sc;\n"
    "    vec3 ln = normalize(inNorm * invSc);\n"
    "    if (uPatchCurve.z > 0.5) {\n"
    "        /* Exact arc-length-preserving cylindrical/spherical bend for flexible Velcro IR patches */\n"
    "        float kx = uPatchCurve.x;\n"
    "        float kz = uPatchCurve.y;\n"
    "        float thick = p.y;\n"
    "        float bx = p.x, sagX = 0.0, sx = 0.0, cx = 1.0;\n"
    "        if (abs(kx) > 0.001) {\n"
    "            float rx = 1.0 / kx;\n"
    "            float thX = clamp(p.x * kx, -1.25, 1.25);\n"
    "            sx = sin(thX); cx = cos(thX);\n"
    "            bx = (rx + thick) * sx;\n"
    "            sagX = rx * (1.0 - cx);\n"
    "        }\n"
    "        float bz = p.z, sagZ = 0.0, sz = 0.0, cz = 1.0;\n"
    "        if (abs(kz) > 0.001) {\n"
    "            float rz = 1.0 / kz;\n"
    "            float thZ = clamp(p.z * kz, -1.25, 1.25);\n"
    "            sz = sin(thZ); cz = cos(thZ);\n"
    "            bz = (rz + thick) * sz;\n"
    "            sagZ = rz * (1.0 - cz);\n"
    "        }\n"
    "        p = vec3(bx, thick * cx * cz - (sagX + sagZ), bz);\n"
    "        /* Analytically tilt local normal to follow curved surface */\n"
    "        float nx1 = ln.x * cx + ln.y * sx;\n"
    "        float ny1 = -ln.x * sx + ln.y * cx;\n"
    "        float nz2 = ln.z * cz + ny1 * sz;\n"
    "        float ny2 = -ln.z * sz + ny1 * cz;\n"
    "        ln = normalize(vec3(nx1, ny2, nz2));\n"
    "    }\n"
    "    vec3 wp = uOrigin + uAxisX * p.x + uAxisY * p.y + uAxisZ * p.z;\n"
    "    vec3 wn = normalize(uAxisX * ln.x + uAxisY * ln.y + uAxisZ * ln.z);\n"
    "    if (uSceneFlags.z > 1.5) {\n"
    "        wp += wn * uSceneFlags.w;\n"
    "    }\n"
    "    vWorldPos  = wp;\n"
    "    vWorldNorm = wn;\n"
    "    vLocalMm   = inPos * 1000.0;\n" /* unbent local coordinates in mm so UV & weave never distort! */
    "    vMatId     = inMatGlowAo.x;\n"
    "    vGlowW     = inMatGlowAo.y;\n"
    "    vAo        = inMatGlowAo.z;\n"
    "    if (uSceneFlags.x > 0.5) {\n"
    "        vLightSpacePos = vec4(wp, 1.0) * inLightMatrix;\n"
    "    } else {\n"
    "        vLightSpacePos = vec4(0.0, 0.0, 0.0, 1.0);\n"
    "    }\n"
    "    gl_Position = (vec4(wp, 1.0) * uView) * uProj;\n"
    "}\n";

static const char* const k_shellFragSrc =
    "#version 140\n"
    "in vec3  vWorldPos;\n"
    "in vec3  vWorldNorm;\n"
    "in vec3  vLocalMm;\n"
    "in vec4  vLightSpacePos;\n"
    "in float vMatId;\n"
    "in float vGlowW;\n"
    "in float vAo;\n"
    "layout(std140) uniform uniforms {\n"
    "    vec4  inMapSize;\n"
    "    vec3  inEyePos;\n"
    "    float inTime;\n"
    "    vec4  inScreenResolution;\n"
    "    vec4  inFloorShadowsParams;\n"
    "    vec3  inFloorShadowsStrength;\n"
    "    float inWaterClarity;\n"
    "    vec3  inAmbientColors[4];\n"
    "    vec2  inZLinearConversion;\n"
    "    float inFarPlane;\n"
    "    float inInvFarPlane;\n"
    "    float inWindSpeed_padding;\n"
    "    float inWindSpeed;\n"
    "    vec2  inWindDirection;\n"
    "    vec3  inLightDirColor;\n"
    "    float inCloudOpacity;\n"
    "    vec3  inLightDir;\n"
    "    float inDecalAtlasAspectRatio;\n"
    "    mat4  inLightMatrix;\n"
    "    vec4  inShadowSize;\n"
    "};\n"
    "uniform sampler2DShadow uShadowMap;\n"
    "uniform sampler2D uPatchAtlas;\n"
    "uniform vec4  uPatchInfo;\n"    /* x=patchDesignIndex(0..25), y=0, z=0, w=0 */
    "uniform vec3  uCamPos;\n"
    "uniform vec3  uBodyColor;\n"
    "uniform vec3  uLightColor;\n"
    "uniform vec4  uShellParams;\n"  /* x=rawPulse(0..1), y=nightFactor(0..1), z=isVisible(0/1), w=shellModel */
    "uniform vec4  uSceneFlags;\n"   /* x=hasUBO, y=hasShadowMap, z=passMode(0=opaque,1=trans,2=bloom), w=expandM */
    "uniform vec4  uLightMetrics;\n" /* x=coreInt*master, y=glowInt*master, z=bloomLayerW, w=coreSize */
    "out vec4 outFragColor0;\n"
    "\n"
    "float hash31(vec3 p) {\n"
    "    p = fract(p * 0.1031);\n"
    "    p += dot(p, p.yzx + 33.33);\n"
    "    return fract((p.x + p.y) * p.z);\n"
    "}\n"
    "\n"
    "float valueNoise3(vec3 p) {\n"
    "    vec3 i = floor(p);\n"
    "    vec3 f = fract(p);\n"
    "    f = f * f * (3.0 - 2.0 * f);\n"
    "    float n000 = hash31(i + vec3(0.0, 0.0, 0.0));\n"
    "    float n100 = hash31(i + vec3(1.0, 0.0, 0.0));\n"
    "    float n010 = hash31(i + vec3(0.0, 1.0, 0.0));\n"
    "    float n110 = hash31(i + vec3(1.0, 1.0, 0.0));\n"
    "    float n001 = hash31(i + vec3(0.0, 0.0, 1.0));\n"
    "    float n101 = hash31(i + vec3(1.0, 0.0, 1.0));\n"
    "    float n011 = hash31(i + vec3(0.0, 1.0, 1.0));\n"
    "    float n111 = hash31(i + vec3(1.0, 1.0, 1.0));\n"
    "    float nx00 = mix(n000, n100, f.x);\n"
    "    float nx10 = mix(n010, n110, f.x);\n"
    "    float nx01 = mix(n001, n101, f.x);\n"
    "    float nx11 = mix(n011, n111, f.x);\n"
    "    return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);\n"
    "}\n"
    "\n"
    "float sampleSceneShadow() {\n"
    "    if (uSceneFlags.x < 0.5 || uSceneFlags.y < 0.5) return 1.0;\n"
    "    if (abs(vLightSpacePos.w) < 1e-5) return 1.0;\n"
    "    vec3 lpos = vLightSpacePos.xyz / vLightSpacePos.w;\n"
    "    if (lpos.x <= 0.001 || lpos.x >= 0.999 || lpos.y <= 0.001 || lpos.y >= 0.999 || lpos.z <= 0.0 || lpos.z >= 1.0) {\n"
    "        return 1.0;\n"
    "    }\n"
    "    float depth = lpos.z - 0.0007;\n"
    "    vec2 texel = inShadowSize.zw;\n"
    "    float sum = 0.0;\n"
    "    sum += texture(uShadowMap, vec3(lpos.xy + vec2(-1.0, -1.0) * texel, depth));\n"
    "    sum += texture(uShadowMap, vec3(lpos.xy + vec2( 0.0, -1.0) * texel, depth));\n"
    "    sum += texture(uShadowMap, vec3(lpos.xy + vec2( 1.0, -1.0) * texel, depth));\n"
    "    sum += texture(uShadowMap, vec3(lpos.xy + vec2(-1.0,  0.0) * texel, depth));\n"
    "    sum += texture(uShadowMap, vec3(lpos.xy,                            depth)) * 2.0;\n"
    "    sum += texture(uShadowMap, vec3(lpos.xy + vec2( 1.0,  0.0) * texel, depth));\n"
    "    sum += texture(uShadowMap, vec3(lpos.xy + vec2(-1.0,  1.0) * texel, depth));\n"
    "    sum += texture(uShadowMap, vec3(lpos.xy + vec2( 0.0,  1.0) * texel, depth));\n"
    "    sum += texture(uShadowMap, vec3(lpos.xy + vec2( 1.0,  1.0) * texel, depth));\n"
    "    return sum * 0.1;\n"
    "}\n"
    "\n"
    "void main() {\n"
    "    vec3 N = normalize(vWorldNorm);\n"
    "    if (!gl_FrontFacing) N = -N;\n"
    "    vec3 V = normalize(uCamPos - vWorldPos);\n"
    "    int   matId = int(vMatId + 0.5);\n"
    "    float pulse = uShellParams.x;\n"
    "    float night = uShellParams.y;\n"
    "    float isVis = uShellParams.z;\n"
    "    int   model = int(uShellParams.w + 0.5);\n"
    "\n"
    "    /* Convert sRGB UI colors to DK2's native linear color space! */\n"
    "    vec3 bodyLin  = pow(clamp(uBodyColor,  vec3(0.0), vec3(1.0)), vec3(2.2));\n"
    "    vec3 lightLin = pow(clamp(uLightColor, vec3(0.0), vec3(1.0)), vec3(2.2));\n"
    "    float coreMag  = pulse * max(uLightMetrics.x, 0.0);\n"
    "    float glowMag  = pulse * max(uLightMetrics.y, 0.0);\n"
    "    float coreSpan = clamp(uLightMetrics.w / 0.60, 0.45, 1.85);\n"
    "\n"
    "    /* Pass 1C: True 1:1 3D-conforming volumetric bloom shell around light-emitting optics!\n"
    "     * Hardware depth-tested against helmet & polymer frame so glow NEVER detaches at any angle. */\n"
    "    if (uSceneFlags.z > 1.5) {\n"
    "        float layerW  = uLightMetrics.z;\n"
    "        float effGlow = glowMag * layerW * vGlowW;\n"
    "        if (effGlow <= 0.0004) discard;\n"
    "        float ndvB     = clamp(dot(N, V), 0.0, 1.0);\n"
    "        float softEdge = pow(ndvB, 1.60);\n"
    "        float hotMix   = clamp(effGlow * softEdge * mix(0.20, 0.28, isVis), 0.0, 0.50);\n"
    "        vec3  haloCol  = mix(lightLin, vec3(1.0), hotMix) * (effGlow * softEdge);\n"
    "        outFragColor0  = vec4(haloCol, 1.0);\n"
    "        return;\n"
    "    }\n"
    "\n"
    "    /* Procedural micro-surface texture in local millimeters */\n"
    "    float fineGrain = valueNoise3(vLocalMm * 1.45) - 0.5;\n"
    "    float medWear   = valueNoise3(vLocalMm * 0.35 + vec3(7.1, 3.3, 11.7)) - 0.5;\n"
    "\n"
    "    /* Native DK2 scene lighting (ambient + half-Lambert directional + real PCF shadow map) */\n"
    "    vec3 L;\n"
    "    vec3 ambLight;\n"
    "    vec3 dirColor;\n"
    "    float shadowF = 1.0;\n"
    "    if (uSceneFlags.x > 0.5) {\n"
    "        L = normalize(inLightDir);\n"
    "        float upness = N.y * N.y;\n"
    "        ambLight = mix(inAmbientColors[1], inAmbientColors[0], upness);\n"
    "        dirColor = inLightDirColor;\n"
    "        shadowF  = sampleSceneShadow();\n"
    "    } else {\n"
    "        L = normalize(vec3(0.38, 0.86, 0.34));\n"
    "        float upness = N.y * N.y;\n"
    "        vec3 extUp = mix(vec3(0.24, 0.27, 0.31), vec3(0.018, 0.025, 0.042), night);\n"
    "        vec3 extSd = mix(vec3(0.12, 0.13, 0.14), vec3(0.008, 0.012, 0.022), night);\n"
    "        ambLight   = mix(extSd, extUp, upness);\n"
    "        dirColor   = mix(vec3(0.92, 0.84, 0.72), vec3(0.055, 0.075, 0.115), night);\n"
    "    }\n"
    "\n"
    "    /* Match DK2 unified.frag diffuse & human top-readability highlight */\n"
    "    float halfLamb = dot(L, N) * 0.5 + 0.5;\n"
    "    float diffTerm = halfLamb * halfLamb;\n"
    "    vec3  sceneLight = mix(ambLight, dirColor * diffTerm, shadowF);\n"
    "    float humanTopBoost = 1.0 + 0.42 * pow(clamp(N.y, 0.0, 1.0), 6.0);\n"
    "    sceneLight *= humanTopBoost;\n"
    "\n"
    "    vec3  H = normalize(L + V);\n"
    "    float ndh = max(dot(N, H), 0.0);\n"
    "    float ndv = max(dot(N, V), 0.0);\n"
    "    float fresnel = pow(1.0 - ndv, 3.2);\n"
    "    float ao = clamp(vAo, 0.20, 1.0);\n"
    "\n"
    "    vec3  baseCol   = bodyLin;\n"
    "    float specPow   = 24.0;\n"
    "    float specStr   = 0.10;\n"
    "    float alpha     = 1.0;\n"
    "    vec3  emissive  = vec3(0.0);\n"
    "    vec3  specTint  = dirColor * (0.20 + 0.80 * shadowF) + ambLight * 0.65;\n"
    "\n"
    "    if (matId == 0) {\n"
    "        if (model == 7 && vLocalMm.y > 2.35) {\n"
    "            /* Dual-Mode Velcro Patch (89 x 51 mm): Stencil IR (A=0) OR Full-Color + IR Mask (A=128..255)\n"
    "             * uPatchInfo = (patchIndex, atlasCols, atlasRows, totalPatchCount) */\n"
    "            float pu   = clamp(0.5 - vLocalMm.x / 89.0, 0.004, 0.996);\n"
    "            float pv   = clamp(0.5 - vLocalMm.z / 51.0, 0.004, 0.996);\n"
    "            int   pMax = max(int(uPatchInfo.w + 0.5) - 1, 0);\n"
    "            int   pIdx = clamp(int(uPatchInfo.x + 0.5), 0, pMax);\n"
    "            int   cols = max(int(uPatchInfo.y + 0.5), 1);\n"
    "            float rows = max(uPatchInfo.z, 1.0);\n"
    "            float pCol = float(pIdx - (pIdx / cols) * cols);\n"
    "            float pRow = float(pIdx / cols);\n"
    "            vec2  aUV  = vec2((pCol + pu) / float(cols), (pRow + pv) / rows);\n"
    "            vec4  pTex = texture(uPatchAtlas, aUV);\n"
    "            /* Woven Cordura nylon cross-hatch & SOLAS honeycomb micro-textures */\n"
    "            float weave = sin(vLocalMm.x * 7.5) * sin(vLocalMm.z * 7.5) * 0.06;\n"
    "            float cell  = 0.92 + 0.08 * sin(vLocalMm.x * 3.1) * cos(vLocalMm.z * 3.1);\n"
    "            float irMask;\n"
    "            if (pTex.a > 0.25) {\n"
    "                /* Full-Color Patch + optional companion *_ir.png mask (A encodes 128..255 -> 0..1) */\n"
    "                irMask = clamp((pTex.a - (128.0 / 255.0)) / (127.0 / 255.0), 0.0, 1.0);\n"
    "                vec3 artLin = pow(clamp(pTex.rgb, vec3(0.0), vec3(1.0)), vec3(2.2));\n"
    "                float texMod = mix(1.0 + weave * 0.85 + fineGrain * 0.08, cell, irMask);\n"
    "                float cutEdge = smoothstep(0.08, 0.48, irMask) * (1.0 - smoothstep(0.52, 0.92, irMask));\n"
    "                baseCol = artLin * texMod * (1.0 - cutEdge * 0.35);\n"
    "                specPow = mix(18.0, 66.0, irMask);\n"
    "                specStr = mix(0.07, 0.36, irMask);\n"
    "            } else {\n"
    "                /* Classic Laser-Cut Stencil Patch: Cordura tinted by Body Color + warm-silver SOLAS IR */\n"
    "                irMask = pTex.r;\n"
    "                vec3 cordura = bodyLin * (1.0 + weave + fineGrain * 0.10);\n"
    "                vec3 irVinyl = vec3(0.42, 0.41, 0.36) * cell;\n"
    "                float cutEdge = smoothstep(0.08, 0.48, irMask) * (1.0 - smoothstep(0.52, 0.92, irMask));\n"
    "                baseCol = mix(cordura, irVinyl, irMask) * (1.0 - cutEdge * 0.45);\n"
    "                specPow = mix(16.0, 62.0, irMask);\n"
    "                specStr = mix(0.06, 0.34, irMask);\n"
    "            }\n"
    "            /* Retro-reflective IR blaze under NVG (or visible glow if user enables visible emit!) */\n"
    "            float retro = 0.52 + 0.48 * pow(ndv, 1.35);\n"
    "            float irGain = mix(2.35, 1.15, isVis);\n"
    "            vec3  glowTint = mix(lightLin, vec3(1.0), mix(0.68, 0.35, isVis));\n"
    "            emissive = glowTint * (irMask * coreMag * retro * irGain);\n"
    "        } else {\n"
    "            /* Matte bead-blasted tactical polymer / Velcro housing (vivid linear uBodyColor!) */\n"
    "            float micro = 1.0 + fineGrain * 0.16 + medWear * 0.10;\n"
    "            /* Subtle worn edge bevel highlight on upward crests */\n"
    "            float edgeWear = smoothstep(0.88, 1.0, ao) * (0.04 + 0.04 * max(medWear, 0.0));\n"
    "            baseCol = bodyLin * micro + vec3(edgeWear) * (0.25 + 0.75 * bodyLin);\n"
    "            specPow = 18.0;\n"
    "            specStr = 0.08 + 0.04 * (0.5 + fineGrain);\n"
    "        }\n"
    "    } else if (matId == 1) {\n"
    "        /* Semi-Translucent Optical Light Window / Dome / Silicone (Pass 1B alpha-blended!)\n"
    "         * 1:1 physically bound 3D light core driven directly by user Core Intensity, Core Size & Master Bright. */\n"
    "        float frost   = fineGrain * 0.09;\n"
    "        float irBoost = mix(1.30, 1.0, isVis);\n"
    "        float hotCtrl = clamp(coreMag * vGlowW * mix(0.68, 0.42, isVis) * coreSpan, 0.0, mix(0.96, 0.90, isVis));\n"
    "        if (model == 1) {\n"
    "            /* V-Lite: Semi-translucent frosted silicone bar — exact 3D curved light strip! */\n"
    "            vec3 silNeutral = vec3(0.32, 0.35, 0.38);\n"
    "            baseCol = mix(silNeutral, bodyLin * 1.15, 0.28) * (1.0 + frost);\n"
    "            alpha   = clamp(0.68 + 0.22 * fresnel + 0.10 * (1.0 - ao), 0.64, 0.94);\n"
    "            specPow = 44.0;\n"
    "            specStr = 0.34;\n"
    "            vec3 sss = mix(lightLin, vec3(1.0), hotCtrl);\n"
    "            emissive = sss * (coreMag * vGlowW * 1.75 * irBoost);\n"
    "        } else if (model == 4) {\n"
    "            /* Manta Strobe MS-0015: Clear glossy polycarbonate revealing green PCB & CR123A */\n"
    "            baseCol = mix(vec3(0.15, 0.18, 0.20), bodyLin * 0.35, 0.20) * (1.0 + frost * 0.5);\n"
    "            alpha   = clamp(0.50 + 0.34 * fresnel + 0.12 * (1.0 - ao), 0.46, 0.90);\n"
    "            specPow = 112.0;\n"
    "            specStr = 0.82;\n"
    "            vec3 sss = mix(lightLin, vec3(1.0), hotCtrl);\n"
    "            emissive = sss * (coreMag * vGlowW * 1.95 * irBoost);\n"
    "        } else if (model == 5) {\n"
    "            /* Trilobyte Gen 4: Milky-frosted 180-deg diffuser carapace subtly showing tri-lobe core */\n"
    "            vec3 milkBase = vec3(0.40, 0.41, 0.42);\n"
    "            baseCol = mix(milkBase, bodyLin * 1.10, 0.22) * (1.0 + frost * 1.1);\n"
    "            baseCol = mix(baseCol, lightLin * 0.65, clamp(coreMag * 0.55, 0.0, 0.82));\n"
    "            alpha   = clamp(0.74 + 0.18 * fresnel + 0.08 * (1.0 - ao), 0.70, 0.95);\n"
    "            specPow = 38.0;\n"
    "            specStr = 0.30;\n"
    "            float hotCore = clamp(hotCtrl * smoothstep(0.65, 1.0, vGlowW) + hotCtrl * mix(0.55, 0.35, isVis), 0.0, mix(0.96, 0.88, isVis));\n"
    "            emissive = mix(lightLin, vec3(1.0), hotCore) * (coreMag * vGlowW * 1.85 * irBoost);\n"
    "        } else if (model == 3) {\n"
    "            /* MS-2000(M): Deep smoked IR acrylic strobe hood over metallic reflector & xenon tube */\n"
    "            baseCol = mix(vec3(0.045, 0.042, 0.052), bodyLin * 0.18, 0.20);\n"
    "            alpha   = clamp(0.66 + 0.26 * fresnel, 0.62, 0.94);\n"
    "            specPow = 88.0;\n"
    "            specStr = 0.68;\n"
    "            emissive = mix(lightLin, vec3(1.0), hotCtrl) * (coreMag * vGlowW * 2.15 * irBoost);\n"
    "        } else if (model == 6) {\n"
    "            /* Cyalume ChemLight Glowstick: ENTIRE polyethylene shell & flared cap tinted by chosen RGB! */\n"
    "            vec3 rgbShell = mix(lightLin * 0.86, vec3(1.0), 0.12);\n"
    "            baseCol = rgbShell * (1.0 + frost * 0.45);\n"
    "            alpha   = clamp(0.80 + 0.16 * fresnel, 0.76, 0.96);\n"
    "            specPow = 54.0;\n"
    "            specStr = 0.42;\n"
    "            float centerHot = clamp(pow(ndv, 0.95) * coreMag * vGlowW * mix(0.66, 0.50, isVis), 0.0, mix(0.88, 0.74, isVis));\n"
    "            vec3 tubeCol = mix(lightLin, vec3(1.0), centerHot);\n"
    "            emissive = tubeCol * (coreMag * vGlowW * 1.95 * irBoost);\n"
    "        } else {\n"
    "            /* HEL-STAR 6: Sleek smoked-tinted polycarbonate dome showing 4 reflector cups inside */\n"
    "            baseCol = mix(vec3(0.065, 0.072, 0.080), bodyLin * 0.25, 0.24) * (1.0 + frost * 0.6);\n"
    "            alpha   = clamp(0.64 + 0.26 * fresnel + 0.10 * (1.0 - ao), 0.60, 0.93);\n"
    "            specPow = 96.0;\n"
    "            specStr = 0.74;\n"
    "            emissive = mix(lightLin, vec3(1.0), hotCtrl) * (coreMag * vGlowW * 2.05 * irBoost);\n"
    "        }\n"
    "        /* Optical glass/polycarbonate Fresnel sky reflection rim */\n"
    "        vec3 skyRefl = ambLight * (0.45 + 1.35 * fresnel) + specTint * (0.18 * fresnel);\n"
    "        float spec = pow(ndh, specPow) * specStr;\n"
    "        vec3 litGlass = baseCol * sceneLight * ao + skyRefl + specTint * spec;\n"
    "        /* When lit, translucent diffuser glows brightly and increases optical opacity slightly */\n"
    "        float litAlpha = clamp(alpha + clamp(coreMag * vGlowW * 0.26, 0.0, 0.34), 0.0, 0.97);\n"
    "        outFragColor0 = vec4(litGlass + emissive, litAlpha);\n"
    "        return;\n"
    "    } else if (matId == 2) {\n"
    "        /* Tactile colored switch dome (Vis = LED color tinted polymer, IR = tactical dark slate) */\n"
    "        if (model == 6) {\n"
    "            /* Cyalume Glowstick J-hook & bottom pinch: full RGB-colored molded plastic catching tube glow */\n"
    "            baseCol = mix(lightLin * 0.90, vec3(1.0), 0.10) * (1.0 + fineGrain * 0.06);\n"
    "            specPow = 40.0;\n"
    "            specStr = 0.26;\n"
    "            emissive = mix(lightLin, vec3(1.0), 0.25) * (coreMag * vGlowW * 1.05);\n"
    "        } else {\n"
    "            baseCol = mix(vec3(0.032, 0.036, 0.042), lightLin * 0.68, isVis) * (1.0 + fineGrain * 0.10);\n"
    "            specPow = 32.0;\n"
    "            specStr = 0.18;\n"
    "            emissive = lightLin * (coreMag * vGlowW * 0.45);\n"
    "        }\n"
    "    } else if (matId == 3) {\n"
    "        /* Matte black rubber / dark anodized switch tracks, knurled cap, IC chip */\n"
    "        baseCol = vec3(0.022, 0.024, 0.027) * (1.0 + fineGrain * 0.18);\n"
    "        specPow = 24.0;\n"
    "        specStr = 0.12;\n"
    "        emissive = lightLin * (coreMag * vGlowW * 0.22);\n"
    "    } else if (matId == 4) {\n"
    "        /* Anisotropic brushed aluminum / stainless reflector cups, CR123A/CR2032, slider */\n"
    "        float streak = (valueNoise3(vec3(vLocalMm.x * 0.45, vLocalMm.y * 0.45, vLocalMm.z * 3.8)) - 0.5) * 0.14;\n"
    "        baseCol = vec3(0.56, 0.59, 0.63) * (1.0 + streak);\n"
    "        specPow = 72.0;\n"
    "        specStr = 0.62;\n"
    "        /* Reflector cups catch internal LED bounce light when firing! */\n"
    "        emissive = lightLin * (coreMag * vGlowW * 0.85);\n"
    "    } else if (matId == 6) {\n"
    "        /* Internal fiberglass PCB with subtle procedural micro-traces & solder mask */\n"
    "        float traceX = smoothstep(0.76, 0.92, abs(sin(vLocalMm.x * 2.6)));\n"
    "        float traceZ = smoothstep(0.78, 0.94, abs(sin(vLocalMm.z * 2.2)));\n"
    "        float traces = max(traceX, traceZ) * 0.35;\n"
    "        vec3 pcbDark  = vec3(0.018, 0.072, 0.032);\n"
    "        vec3 pcbTrace = vec3(0.065, 0.175, 0.078);\n"
    "        baseCol = mix(pcbDark, pcbTrace, traces) * (1.0 + fineGrain * 0.08);\n"
    "        specPow = 48.0;\n"
    "        specStr = 0.24;\n"
    "        emissive = lightLin * (coreMag * vGlowW * 0.32);\n"
    "    } else if (matId == 7) {\n"
    "        /* Warm brass / gold SMD pads, battery terminal, Manta tactile cap accent */\n"
    "        baseCol = vec3(0.58, 0.41, 0.14) * (1.0 + fineGrain * 0.10);\n"
    "        specPow = 68.0;\n"
    "        specStr = 0.58;\n"
    "        emissive = lightLin * (coreMag * vGlowW * 0.35);\n"
    "    } else {\n"
    "        /* matId == 5: Internal LED emitter dies / xenon flash tube / ChemLight inner liquid core */\n"
    "        if (model == 6) {\n"
    "            baseCol = mix(lightLin * 0.95, vec3(1.0), 0.08);\n"
    "            specPow = 54.0;\n"
    "            specStr = 0.30;\n"
    "            vec3 hot = mix(lightLin, vec3(1.0, 1.0, 1.0), clamp(coreMag * mix(0.80, 0.55, isVis), 0.0, mix(0.92, 0.80, isVis)));\n"
    "            emissive = hot * (coreMag * mix(3.40, 2.85, isVis));\n"
    "        } else {\n"
    "            baseCol = mix(vec3(0.18, 0.19, 0.16), lightLin * 0.45, 0.45);\n"
    "            specPow = 64.0;\n"
    "            specStr = 0.36;\n"
    "            vec3 hot = mix(lightLin, vec3(1.0, 1.0, 1.0), clamp(coreMag * mix(0.90, 0.65, isVis) * coreSpan, 0.0, mix(0.98, 0.92, isVis)));\n"
    "            emissive = hot * (coreMag * mix(4.20, 3.60, isVis));\n"
    "        }\n"
    "    }\n"
    "\n"
    "    float spec = pow(ndh, specPow) * specStr;\n"
    "    vec3 col = baseCol * sceneLight * ao + specTint * spec * (0.45 + 0.55 * ao) + emissive;\n"
    "    outFragColor0 = vec4(col, 1.0);\n"
    "}\n";

#endif /* HELMET_MODULES_3D_H */
