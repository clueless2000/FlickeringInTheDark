/*
 * realistic_helmet_ir.c
 *
 * Standalone dk2ml v3 native plugin for Door Kickers 2 (v1.0.16.0 / gameVersion 116):
 *   "Flickering in the Dark" (Helmet IR + Dual Visible V-Lite Strobes)
 *
 * Features:
 *   - 3 fully independent helmet light channels:
 *       * CH_IR   (0): Top-rear Helmet IR Strobe (Hel-Star 6 / MS2000, True IR NVG/Night-only default)
 *       * CH_VIS1 (1): Visible V-Lite #1 (day/night independent, Tactical Green steady default, rear-side flank)
 *       * CH_VIS2 (2): Visible V-Lite #2 (day/night independent, Tactical Green steady default, opposite rear flank)
 *   - Live RAM .khm 3D mesh scanner via CModelLibrary::GetModel (works automatically
 *     with vanilla helmets, Blue Vector multi-skin & layered cover/scrim helmets, and all workshop mods):
 *       * Detects 3D modeled top-rear IR strobe / crown surface for CH_IR.
 *       * Scans helmet rear-left & rear-right flanks for V-Lite surface-hugging coordinates
 *         and automatically determines per-helmet slot count (2 symmetric V-Lites when both
 *         flanks are clear, or 1 clean V-Lite on the unobstructed flank / rear shell when
 *         side rail lights or accessories occupy a flank).
 *       * Accounts for layered BV helmet skins/covers/scrims so lights sit cleanly on outer surface.
 *   - OpenGL 3.3 Core (#version 140) analytical SDF additive 3D billboard renderer supporting
 *     5 tactical shapes (Round/Dome, V-Lite Bar, Curved V-Lite, Oval Diffuser, Dual-LED)
 *     with helmet-tangent heading rotation, custom aspect ratio/angle, hot core, soft bloom halo,
 *     and optical diffraction starburst flare.
 *   - Dedicated global keybinds (I = IR On/Off, O = Visible On/Off) + optional per-operator toggles,
 *     per-channel patterns/Hz/duty/afterglow/Unit Sync, per-channel RGB & intensity, per-channel
 *     3D offsets & .khm model overrides, Esc-menu icon + movable 3-channel live editor window,
 *     and backwards-compatible INI persistence.
 *
 * 100% client-side visual rendering: zero gameplay/simulation/network mutations,
 * 100% Co-op and Replay safe, zero XML edits.
 */

#define WIN32_LEAN_AND_MEAN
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

#include "dk2ml/dk2ml.h"
#include "helmet_modules_3d.h"
#include "ir_patch_system.h"
#include "default_helmet_offsets.h"

#define MOD_NAME         "Flickering in the Dark"
#define MOD_VERSION      "1.1"
#define MOD_AUTHOR       "Local"
#define MOD_GAME_VERSION 116u

DK2ML_PLUGIN_MANIFEST(DK2ML_API_VERSION, MOD_NAME, MOD_VERSION, MOD_AUTHOR, "", MOD_GAME_VERSION);

/* =========================================================================
 * Constants & Basic Types
 * ========================================================================= */

#define PI_F                     3.14159265358979323846f
#define MAX_KHM_CACHE            512
#define MAX_MODEL_OVERRIDES      128
#define MAX_UNIT_OVERRIDES       128
#define MAX_RENDER_HUMANS        128
#define MAX_RENDER_STROBES       768 /* up to 6 lights x 128 operators */
#define MAX_RENDER_OBJECTS_SCAN  256

typedef struct Vec2   { float x, y; } Vec2;
typedef struct Vec3   { float x, y, z; } Vec3;
typedef struct Vec4   { float x, y, z, w; } Vec4;
typedef struct Mat3x4 { float m[12]; } Mat3x4;
typedef struct Mat4   { float m[16]; } Mat4;

/* DK2 HashedString layout (verified from DoorKickers2.pdb) */
typedef struct DK2_HashedString {
    const char* m_pString;
    uint32_t    m_hash;
    uint32_t    _pad;
} DK2_HashedString;

/* Independent light channels:
 *   0..2 = Helmet (Bip001 Head): Top Strobe, Right Side, Left Side
 *   3..5 = Plate Carrier / Vest (Bip001 Spine1): Back Right MOLLE, Back Left MOLLE, Shoulder/Chest (default OFF) */
enum {
    CH_IR    = 0,
    CH_VIS1  = 1,
    CH_VIS2  = 2,
    CH_VEST1 = 3,
    CH_VEST2 = 4,
    CH_VEST3 = 5,
    CH_COUNT = 6
};

#define IS_VEST_CHANNEL(c)    ((c) >= CH_VEST1)
#define CH_ALL_MASK           ((uint8_t)((1u << CH_COUNT) - 1u)) /* 0x3F */
#define CH_VIS_ALL_MASK       ((uint8_t)(((1u << CH_COUNT) - 1u) & ~(1u << CH_IR))) /* 0x3E */

static const char* const k_channelShortNames[CH_COUNT] = {
    "Top Strobe",
    "Helm #1",
    "Helm #2",
    "Vest #1",
    "Vest #2",
    "Vest #3"
};

/* Lighting environments for CH_IR ("IR/Visible Strobe") per-condition color & behavior */
enum {
    STROBE_ENV_DAY          = 0, /* Daytime maps (!nightMission) */
    STROBE_ENV_NIGHT_NO_NVG = 1, /* Night maps with NVG filter OFF (naked eye) */
    STROBE_ENV_NIGHT_NVG    = 2, /* Night maps with NVG filter ON */
    STROBE_ENV_COUNT        = 3
};

static const char* const k_strobeEnvNames[STROBE_ENV_COUNT] = {
    "Day",
    "Night (NVG Off)",
    "Night (NVG On)"
};

static const char* const k_strobeEnvShortNames[STROBE_ENV_COUNT] = {
    "Day",
    "Night: No NVG",
    "Night: NVG On"
};

/* Lighting / Time-of-Day visibility conditions */
enum {
    COND_ALWAYS     = 0, /* Always visible (Day & Night maps) */
    COND_NIGHT_NVG  = 1, /* True IR: Night map + NVG active */
    COND_DAY_ONLY   = 2, /* Day maps only */
    COND_NIGHT_ONLY = 3, /* Night maps (with or without NVG) */
    COND_SHELL_ONLY = 4, /* Light permanently OFF — physical 3D module shell only */
    COND_COUNT      = 5
};

static const char* const k_condNames[COND_COUNT] = {
    "Always (Day & Night)",
    "NVG / Night Only (True IR)",
    "Day Maps Only",
    "Night Maps Only",
    "Shell Only (Light Off)"
};

/* Visible per-helmet slot count policy */
enum {
    VIS_POLICY_AUTO    = 0, /* Use .khm 3D scan (2 lights if both flanks clear, else 1) */
    VIS_POLICY_FORCE_1 = 1, /* Force 1 visible light only on all helmets */
    VIS_POLICY_FORCE_2 = 2, /* Force dual (2) visible lights on all helmets */
    VIS_POLICY_COUNT   = 3
};

static const char* const k_visPolicyNames[VIS_POLICY_COUNT] = {
    "Auto by Helmet .khm (1 or 2)",
    "Force 1 Light Only",
    "Force Dual Light (2)"
};

/* Optical emitter shapes (analytical SDF in fragment shader) */
enum {
    SHAPE_ROUND        = 0, /* Hel-Star 6 / MS2000 circular dome + flare */
    SHAPE_VLITE_BAR    = 1, /* S&S Precision V-Lite straight LED strip */
    SHAPE_VLITE_CURVED = 2, /* Curved silicone V-Lite arc following helmet rim */
    SHAPE_OVAL         = 3, /* Wide tactical diffuser oval (side-view Hel-Star) */
    SHAPE_DUAL_LED     = 4, /* Twin side-by-side diode marker */
    SHAPE_COUNT        = 5
};

static const char* const k_shapeNames[SHAPE_COUNT] = {
    "Round / Dome (Hel-Star)",
    "V-Lite Bar (Straight)",
    "Curved V-Lite (Arc)",
    "Oval / Diffuser",
    "Dual-LED (Twin Diode)"
};

/* Strobe patterns */
enum {
    PATTERN_STEADY       = 0,
    PATTERN_SINGLE_BLINK = 1,
    PATTERN_DOUBLE_PULSE = 2, /* Hel-Star 6 IR signature */
    PATTERN_TRIPLE_PULSE = 3,
    PATTERN_IRREGULAR    = 4,
    PATTERN_COUNT        = 5
};

static const char* const k_patternNames[PATTERN_COUNT] = {
    "Steady (Constant)",
    "Single Blink (MS2000)",
    "Double-Pulse (Hel-Star 6)",
    "Triple-Pulse (Beacon)",
    "Irregular Flicker"
};

/* Multi-unit flicker synchronization modes */
enum {
    SYNC_INDEPENDENT = 0, /* Per-operator randomized phase + subtle hardware drift */
    SYNC_ALL_UNITS   = 1, /* All units blink in exact lockstep on mission clock */
    SYNC_BY_TEAM     = 2, /* Operators with same team color blink in lockstep */
    SYNC_MODE_COUNT  = 3
};

static const char* const k_syncModeNames[SYNC_MODE_COUNT] = {
    "Independent (Desynced)",
    "Synced (All Units)",
    "Synced by Team Color"
};

/* =========================================================================
 * OpenGL 3.3 Core Function Pointers & Constants
 * ========================================================================= */

#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER          0x8B30
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER            0x8B31
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS           0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS              0x8B82
#endif
#ifndef GL_CURRENT_PROGRAM
#define GL_CURRENT_PROGRAM          0x8B8D
#endif
#ifndef GL_VERTEX_ARRAY_BINDING
#define GL_VERTEX_ARRAY_BINDING     0x85B5
#endif
#ifndef GL_BLEND_SRC_RGB
#define GL_BLEND_SRC_RGB            0x80C9
#endif
#ifndef GL_BLEND_DST_RGB
#define GL_BLEND_DST_RGB            0x80C8
#endif
#ifndef GL_BLEND_SRC_ALPHA
#define GL_BLEND_SRC_ALPHA          0x80CB
#endif
#ifndef GL_BLEND_DST_ALPHA
#define GL_BLEND_DST_ALPHA          0x80CA
#endif
#ifndef GL_BLEND_EQUATION_RGB
#define GL_BLEND_EQUATION_RGB       0x8009
#endif
#ifndef GL_BLEND_EQUATION_ALPHA
#define GL_BLEND_EQUATION_ALPHA     0x883D
#endif
#ifndef GL_FUNC_ADD
#define GL_FUNC_ADD                 0x8006
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER         0x8CA9
#endif
#ifndef GL_DRAW_FRAMEBUFFER_BINDING
#define GL_DRAW_FRAMEBUFFER_BINDING 0x8CA6
#endif
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER             0x8892
#endif
#ifndef GL_ARRAY_BUFFER_BINDING
#define GL_ARRAY_BUFFER_BINDING     0x8894
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW              0x88E4
#endif
#ifndef GL_UNIFORM_BUFFER_BINDING
#define GL_UNIFORM_BUFFER_BINDING   0x8A28
#endif
#ifndef GL_UNIFORM_BLOCK_BINDING
#define GL_UNIFORM_BLOCK_BINDING    0x8A3F
#endif
#ifndef GL_INVALID_INDEX
#define GL_INVALID_INDEX            0xFFFFFFFFu
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0                 0x84C0
#endif
#ifndef GL_ACTIVE_TEXTURE
#define GL_ACTIVE_TEXTURE           0x84E0
#endif
#ifndef GL_TEXTURE_COMPARE_MODE
#define GL_TEXTURE_COMPARE_MODE     0x884C
#endif
#ifndef GL_COMPARE_REF_TO_TEXTURE
#define GL_COMPARE_REF_TO_TEXTURE   0x884E
#endif
#ifndef GL_CULL_FACE_MODE
#define GL_CULL_FACE_MODE           0x0B45
#endif
#ifndef GL_FRONT_FACE
#define GL_FRONT_FACE               0x0B46
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE            0x812F
#endif

typedef char GLchar;
typedef ptrdiff_t GLsizeiptr;

typedef GLuint (APIENTRY *PFN_glCreateShader)(GLenum);
typedef void   (APIENTRY *PFN_glShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*);
typedef void   (APIENTRY *PFN_glCompileShader)(GLuint);
typedef void   (APIENTRY *PFN_glGetShaderiv)(GLuint, GLenum, GLint*);
typedef void   (APIENTRY *PFN_glDeleteShader)(GLuint);
typedef GLuint (APIENTRY *PFN_glCreateProgram)(void);
typedef void   (APIENTRY *PFN_glAttachShader)(GLuint, GLuint);
typedef void   (APIENTRY *PFN_glBindAttribLocation)(GLuint, GLuint, const GLchar*);
typedef void   (APIENTRY *PFN_glLinkProgram)(GLuint);
typedef void   (APIENTRY *PFN_glGetProgramiv)(GLuint, GLenum, GLint*);
typedef void   (APIENTRY *PFN_glDeleteProgram)(GLuint);
typedef void   (APIENTRY *PFN_glUseProgram)(GLuint);
typedef GLint  (APIENTRY *PFN_glGetUniformLocation)(GLuint, const GLchar*);
typedef void   (APIENTRY *PFN_glUniform1i)(GLint, GLint);
typedef void   (APIENTRY *PFN_glUniform1f)(GLint, GLfloat);
typedef void   (APIENTRY *PFN_glUniform3f)(GLint, GLfloat, GLfloat, GLfloat);
typedef void   (APIENTRY *PFN_glUniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
typedef void   (APIENTRY *PFN_glUniformMatrix4fv)(GLint, GLsizei, GLboolean, const GLfloat*);
typedef void   (APIENTRY *PFN_glGetUniformiv)(GLuint, GLint, GLint*);
typedef GLuint (APIENTRY *PFN_glGetUniformBlockIndex)(GLuint, const GLchar*);
typedef void   (APIENTRY *PFN_glUniformBlockBinding)(GLuint, GLuint, GLuint);
typedef void   (APIENTRY *PFN_glGetActiveUniformBlockiv)(GLuint, GLuint, GLenum, GLint*);
typedef void   (APIENTRY *PFN_glGetIntegeri_v)(GLenum, GLuint, GLint*);
typedef void   (APIENTRY *PFN_glActiveTexture)(GLenum);
typedef void   (APIENTRY *PFN_glGenVertexArrays)(GLsizei, GLuint*);
typedef void   (APIENTRY *PFN_glBindVertexArray)(GLuint);
typedef void   (APIENTRY *PFN_glGenBuffers)(GLsizei, GLuint*);
typedef void   (APIENTRY *PFN_glBindBuffer)(GLenum, GLuint);
typedef void   (APIENTRY *PFN_glBufferData)(GLenum, GLsizeiptr, const void*, GLenum);
typedef void   (APIENTRY *PFN_glEnableVertexAttribArray)(GLuint);
typedef void   (APIENTRY *PFN_glVertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
typedef void   (APIENTRY *PFN_glBlendFuncSeparate)(GLenum, GLenum, GLenum, GLenum);
typedef void   (APIENTRY *PFN_glBlendEquationSeparate)(GLenum, GLenum);
typedef void   (APIENTRY *PFN_glBindFramebuffer)(GLenum, GLuint);

typedef struct GLProcs {
    bool                          tried;
    bool                          ready;
    PFN_glCreateShader            CreateShader;
    PFN_glShaderSource            ShaderSource;
    PFN_glCompileShader           CompileShader;
    PFN_glGetShaderiv             GetShaderiv;
    PFN_glDeleteShader            DeleteShader;
    PFN_glCreateProgram           CreateProgram;
    PFN_glAttachShader            AttachShader;
    PFN_glBindAttribLocation      BindAttribLocation;
    PFN_glLinkProgram             LinkProgram;
    PFN_glGetProgramiv            GetProgramiv;
    PFN_glDeleteProgram           DeleteProgram;
    PFN_glUseProgram              UseProgram;
    PFN_glGetUniformLocation      GetUniformLocation;
    PFN_glUniform1i               Uniform1i;
    PFN_glUniform1f               Uniform1f;
    PFN_glUniform3f               Uniform3f;
    PFN_glUniform4f               Uniform4f;
    PFN_glUniformMatrix4fv        UniformMatrix4fv;
    PFN_glGetUniformiv            GetUniformiv;
    PFN_glGetUniformBlockIndex    GetUniformBlockIndex;
    PFN_glUniformBlockBinding     UniformBlockBinding;
    PFN_glGetActiveUniformBlockiv GetActiveUniformBlockiv;
    PFN_glGetIntegeri_v           GetIntegeri_v;
    PFN_glActiveTexture           ActiveTexture;
    PFN_glGenVertexArrays         GenVertexArrays;
    PFN_glBindVertexArray         BindVertexArray;
    PFN_glGenBuffers              GenBuffers;
    PFN_glBindBuffer              BindBuffer;
    PFN_glBufferData              BufferData;
    PFN_glEnableVertexAttribArray EnableVertexAttribArray;
    PFN_glVertexAttribPointer     VertexAttribPointer;
    PFN_glBlendFuncSeparate       BlendFuncSeparate;
    PFN_glBlendEquationSeparate   BlendEquationSeparate;
    PFN_glBindFramebuffer         BindFramebuffer;

    /* Pass 2: Additive SDF internal light & bloom */
    GLuint prog;
    GLuint vao;
    GLint  uView;
    GLint  uProj;
    GLint  uWorldPos;
    GLint  uCamRight;
    GLint  uCamUp;
    GLint  uHalfSize;
    GLint  uColor;
    GLint  uParams0; /* x=pulse, y=coreIntensity, z=glowIntensity, w=flareIntensity */
    GLint  uParams1; /* x=coreRadiusNorm, y=masterBrightness, z=rotAngle, w=shapeId */
    GLint  uParams2; /* x=shapeAspect, y=isVisible, z=0, w=0 */

    /* Pass 1: Depth-tested 1:1 3D physical module shells (Pass 1A opaque + Pass 1B translucent) */
    bool    shellReady;
    GLuint  shellProg;
    GLint   uShellView;
    GLint   uShellProj;
    GLint   uShellOrigin;
    GLint   uShellAxisX;
    GLint   uShellAxisY;
    GLint   uShellAxisZ;
    GLint   uShellScale;
    GLint   uShellCamPos;
    GLint   uShellBodyCol;
    GLint   uShellLightCol;
    GLint   uShellParams;
    GLint   uShellSceneFlags;
    GLint   uShellLightMetrics;
    GLint   uShellShadowMap;
    GLint   uShellPatchAtlas;
    GLint   uShellPatchInfo;
    GLint   uShellPatchCurve;
    GLuint  patchAtlasTex;
    GLuint  shellUniformsBlockIdx;
    GLuint  shellBoundUboSlot;
    GLuint  shellVao[SHELL_COUNT];
    GLuint  shellVbo[SHELL_COUNT];
    GLsizei shellVertCount[SHELL_COUNT];
    GLsizei shellOpaqueCount[SHELL_COUNT];
    GLsizei shellTransStart[SHELL_COUNT];
    GLsizei shellTransCount[SHELL_COUNT];
} GLProcs;

static GLProcs g_gl = {0};

/* =========================================================================
 * 3-Channel Strobe Configuration & Per-Model / Per-Unit Overrides
 * ========================================================================= */

typedef struct ModelOffsetOverride {
    char  baseName[128]; /* Helmet skin key, e.g. "fths_gbrs.khm" or "swat_helmet.khm@swat_leader_helmet" */
    float upCm;
    float sideCm;
    float fwdCm;
    bool  hasShell;      /* true = full Skin 3D module + light shape + offset override */
    int   shellModel;
    float shellScale;
    float shellLengthScale; /* 0.35 .. 2.50 (longitudinal Z length multiplier, ideal for Glowstick) */
    float shellThickScale;  /* 0.35 .. 2.50 (cross-section X/Y thickness multiplier) */
    float shellYawDeg;
    float shellPitchDeg;
    float shellRollDeg;
    int   shellColorR;
    int   shellColorG;
    int   shellColorB;
    int   patchDesign;   /* 0..IR_PATCH_COUNT-1 (for SHELL_IR_PATCH) */
    float patchCurvePct; /* -50..150% flexible curvature wrap (100% = helmet dome wrap, 0% = flat) */
    int   shape;         /* SHAPE_* coupled to this 3D module */
    float shapeAspect;   /* 1.0 .. 4.5 */
    float shapeAngleDeg; /* -90 .. +90 */
    bool  disabled;      /* true = remove BOTH 3D module and light source for this helmet skin */
} ModelOffsetOverride;

typedef struct ResolvedPhysicalModule {
    int   shellModel;
    float shellScale;
    float shellLengthScale;
    float shellThickScale;
    float shellYawDeg;
    float shellPitchDeg;
    float shellRollDeg;
    int   shellColorR;
    int   shellColorG;
    int   shellColorB;
    int   patchDesign;
    float patchCurvePct;
    int   shape;
    float shapeAspect;
    float shapeAngleDeg;
    float upCm;
    float sideCm;
    float fwdCm;
    bool  skinHasShell; /* true when bound to a specific helmet skin's 3D module profile */
    bool  skinDisabled; /* true when this channel's 3D module + light source are removed for this skin */
} ResolvedPhysicalModule;

typedef struct StrobeLightProfile {
    bool  enabled;          /* Whether light emits in this environment (false = 3D shell only) */
    int   pattern;          /* PATTERN_* */
    int   syncMode;         /* SYNC_* */
    float freqHz;           /* 0.20 .. 5.00 */
    float dutyPct;          /* 5 .. 80 */
    float afterglowPct;     /* 0 .. 100 */
    int   colorR;
    int   colorG;
    int   colorB;
    float coreIntensityPct; /* 0 .. 300 */
    float glowIntensityPct; /* 0 .. 300 */
    float flareIntensityPct;/* 0 .. 250 */
    float coreSize;         /* 0.30 .. 3.00 */
    float glowSize;         /* 0.30 .. 3.00 */
    float masterBrightPct;  /* 10 .. 250 */
} StrobeLightProfile;

typedef struct StrobeChannel {
    bool  enabled;
    int   condMode;         /* COND_* (used by VIS1/VIS2; legacy mirror for CH_IR) */
    int   shape;            /* SHAPE_* */
    float shapeAspect;      /* 1.0 .. 4.5 (elongation for Bar / Curved / Oval / Dual) */
    float shapeAngleDeg;    /* -90 .. +90 extra rotation around view normal */
    int   pattern;          /* PATTERN_* */
    int   syncMode;         /* SYNC_* */
    float freqHz;           /* 0.20 .. 5.00 */
    float dutyPct;          /* 5 .. 80 */
    float afterglowPct;     /* 0 .. 100 */
    float offsetUpCm;       /* Bip001 Head +X */
    float offsetSideCm;     /* Bip001 Head +Y */
    float offsetFwdCm;      /* Bip001 Head -Z (+Fwd / -Back) */
    int   colorR;
    int   colorG;
    int   colorB;
    float coreIntensityPct; /* 0 .. 300 */
    float glowIntensityPct; /* 0 .. 300 */
    float flareIntensityPct;/* 0 .. 250 */
    float coreSize;         /* 0.30 .. 3.00 */
    float glowSize;         /* 0.30 .. 3.00 */
    float masterBrightPct;  /* 10 .. 250 */
    /* Per-environment light behavior & color for CH_IR (Day / Night NVG Off / Night NVG On) */
    StrobeLightProfile envProf[STROBE_ENV_COUNT];
    /* Physical 3D Module Shell settings */
    int   shellModel;       /* SHELL_* (0=None, 1=V-Lite, 2=HEL-STAR 6, 3=MS-2000, 4=Manta, 5=Trilobyte, 6=Glowstick) */
    float shellScale;       /* 0.50 .. 2.00 (1.00 = 1:1 real-life mm scale) */
    float shellLengthScale; /* 0.35 .. 2.50 (length along Z) */
    float shellThickScale;  /* 0.35 .. 2.50 (thickness along X/Y) */
    float shellYawDeg;      /* -180 .. +180 rotation around surface normal */
    float shellPitchDeg;    /* -180 .. +180 tilt forward/back */
    float shellRollDeg;     /* -180 .. +180 bank left/right */
    int   shellColorR;      /* Housing / Velcro frame RGB (0..255) */
    int   shellColorG;
    int   shellColorB;
    int   patchDesign;      /* 0..IR_PATCH_COUNT-1 (for SHELL_IR_PATCH) */
    float patchCurvePct;    /* -50..150% flexible curvature wrap (0=flat, 100=helmet dome) */
} StrobeChannel;

static StrobeChannel       g_ch[CH_COUNT];
static ModelOffsetOverride g_modelOverrides[CH_COUNT][MAX_MODEL_OVERRIDES];
static int                 g_modelOverrideCount[CH_COUNT] = {0};

/* Shared Opt-in Filters */
static bool g_optRequireNvgEqp   = false; /* Strict True IR: require friendly NVG equipped on night maps */
static bool g_optFriendlyOnly    = true;  /* Friendly operators only */
static bool g_optRequireHelmet   = true;  /* Skip bare heads, caps, boonies */
static bool g_optDisableOnDead   = true;  /* Legacy bool synced with g_optDeadStrobeMode */
static int  g_optDeadStrobeMode  = 0;     /* 0=Turn Off All, 1=Keep On, 2=Visible Off / Keep IR, 3=Casualty Slow IR Beacon */
static const char* const k_deadStrobeModeNames[] = {
    "Turn Off All",
    "Keep On",
    "Visible Off (Keep IR)",
    "Casualty Slow IR Beacon"
};
#define DEAD_STROBE_MODE_COUNT 4
static bool g_optHideInFow       = true;  /* Hide in Fog of War */
static bool g_optOccludeWalls    = false; /* 3D raycast camera -> strobe occlusion */
static bool g_optVisStartOn      = false; /* Visible strobes default OFF at mission start (press O to toggle) */
static bool g_optAutoSkipBuiltIn = true;  /* Skip duplicate 3D IR shell if .khm helmet already has a built-in strobe */
static int  g_optVisSlotPolicy   = VIS_POLICY_AUTO; /* 0=Auto KHM, 1=Force 1, 2=Force 2 */

/* Dedicated Keybinds (VK codes; 0 = unbound) */
static int  g_optKeyIrToggle     = 'I';   /* Dedicated IR On/Off */
static int  g_optKeyVisToggle    = 'O';   /* Dedicated Visible (#1 + #2) On/Off */
static int  g_optKeyUnitIrToggle = 0;     /* Selected operator IR toggle */
static int  g_optKeyUnitVisToggle= 0;     /* Selected operator Visible toggle */
static int  g_optKeyEditorToggle = VK_OEM_4; /* Live editor window hotkey (default: [) */

/* Runtime mission master states (toggled by dedicated keybinds) */
static bool g_missionIrOn        = true;
static bool g_missionVisOn       = false;

/* Dynamic IR Patch Registry (26 built-in + up to 70 drop-in PNG & Workshop Addon Pack patches) */
static IRPatchRegistry g_patchReg;
static bool            g_patchAtlasDirty = false;

static int get_patch_count(void) {
    return (g_patchReg.count > 0) ? g_patchReg.count : IR_PATCH_COUNT;
}

static const char* get_patch_name(int idx) {
    if (g_patchReg.count > 0 && idx >= 0 && idx < g_patchReg.count) {
        return g_patchReg.entries[idx].displayName;
    }
    if (idx >= 0 && idx < IR_PATCH_COUNT) {
        return k_irPatchNames[idx];
    }
    return "USA";
}

static const char* get_patch_id(int idx) {
    if (g_patchReg.count > 0 && idx >= 0 && idx < g_patchReg.count) {
        return g_patchReg.entries[idx].id;
    }
    if (idx >= 0 && idx < IR_PATCH_COUNT) {
        return k_irPatchNames[idx];
    }
    return "USA";
}

/* Per-operator custom profiles (keyed by persistent trooper name e.g. "SPOCK", or "#ent_<id>" fallback).
 * Allows each operator to independently override IR, Visible #1, Visible #2 settings & slot count! */
typedef struct UnitProfile {
    char          unitKey[64];
    bool          isPersistent;      /* true when keyed by real trooper name (saved to INI) */
    uint8_t       chMask;            /* bit 0=IR, bit 1=VIS1, bit 2=VIS2 (default 0x07) */
    int           visSlotPolicy;     /* -1=Inherit Global, 0=Auto KHM, 1=Force 1, 2=Force 2 */
    bool          chCustom[CH_COUNT];/* true = use chCfg[c] instead of global g_ch[c] */
    StrobeChannel chCfg[CH_COUNT];
} UnitProfile;

static UnitProfile g_unitProfiles[MAX_UNIT_OVERRIDES];
static int         g_unitProfileCount = 0;

/* =========================================================================
 * KHM Geometry Scan Cache (keyed by fileName)
 * ========================================================================= */

typedef enum KhmClass {
    KHM_UNKNOWN         = 0,
    KHM_HELMET_SHELL    = 1,
    KHM_SOFT_HEADGEAR   = 2,
    KHM_ACCESSORY       = 3,
    KHM_SEPARATE_STROBE = 4 /* Standalone head-attached strobe mesh (e.g. manta_strobe_*.khm, usf_helmet_strobe.khm) */
} KhmClass;

typedef struct KhmCacheEntry {
    char     fileName[128];
    char     baseName[96];
    uint32_t hash;
    KhmClass kind;
    bool     hasHelper;
    bool     isCoverLayer;    /* true for BV scrim / tape / cover overlays */
    bool     includeInComposite; /* true for helmet shells, covers, strobes & solid helmet-mounted gear */
    bool     hasBuiltInStrobe;/* true if .khm crown already has a >=12mm baked-in 3D strobe */
    float    domeRadius;      /* measured smooth ballistic shell radius in meters (default 0.115m) */
    Vec3     irAnchorLocal;   /* top-rear IR strobe anchor in Bip001 Head space (m) */
    Vec3     irTangentLocal;  /* longitudinal front->back surface tangent at crown IR anchor */
    Vec3     irNormalLocal;   /* outward surface normal at crown IR anchor */
    Vec3     visAnchorLocal[2]; /* V-Lite #1 and #2 surface-hugging anchors (m) */
    Vec3     visTangentLocal[2];/* local tangent vectors along helmet rear flank */
    Vec3     visNormalLocal[2]; /* outward surface normal at rear flank anchors */
    int      autoVisCount;    /* 1 or 2 automatically determined from .khm rear flanks */
    bool     flankObsR;       /* -Y flank occupied by side rail accessory */
    bool     flankObsL;       /* +Y flank occupied by side rail accessory */
    bool     isSkinnedBodySpace; /* true for body-rigged skinned helmets (e.g. Russian SSO) transformed to Bip001 Head space */
    float    meshCenterY;     /* Y-axis center offset (0.0 for normal helmets, e.g. -5.0 for TF Toro modular helmets) */
    float    crownMaxX;       /* peak +X of mesh */
    float    shellScore;      /* higher = primary helmet shell candidate */
} KhmCacheEntry;

static KhmCacheEntry g_khmCache[MAX_KHM_CACHE];
static int           g_khmCacheCount = 0;

/* Cache of solved composite helmet loadouts (base shell + attached covers/scrim/flashlights/packs) */
#define MAX_COMP_HELMET_CACHE 128
#define MAX_COMP_MESH_PARTS   8

typedef struct CompositeHelmetCacheEntry {
    uint32_t compHash;
    uint32_t baseHash;
    int      partCount;
    bool     hasBuiltInStrobe;
    float    domeRadius;
    Vec3     irAnchorLocal;
    Vec3     irTangentLocal;
    Vec3     irNormalLocal;
    Vec3     visAnchorLocal[2];
    Vec3     visTangentLocal[2];
    Vec3     visNormalLocal[2];
    int      autoVisCount;
} CompositeHelmetCacheEntry;

static CompositeHelmetCacheEntry g_compCache[MAX_COMP_HELMET_CACHE];
static int                       g_compCacheCount = 0;

/* Cache of solved composite plate carrier / vest loadouts (base carrier + kit/backpanel/pouches) */
typedef struct CompositeVestCacheEntry {
    uint32_t compHash;
    int      partCount;
    Vec3     vestAnchor[3];   /* 0=Back R GP/MOLLE, 1=Back L MOLLE, 2=Front Upper Chest Velcro */
    Vec3     vestTangent[3];
    Vec3     vestNormal[3];
    float    backCtrZ;        /* Scanned +Z at upper back center */
    float    shoulderUpX;     /* Scanned +X at top of shoulder straps */
    float    chestZ;          /* Scanned -Z at front upper chest Velcro */
} CompositeVestCacheEntry;

static CompositeVestCacheEntry g_compVestCache[MAX_COMP_HELMET_CACHE];
static int                     g_compVestCacheCount = 0;

/* Telemetry for currently selected operator (shown in Live Editor Window) */
typedef struct SelectedTelemetry {
    bool     hasSelected;
    uint32_t entityId;
    char     unitKey[64];
    bool     unitIsPersistent;
    uint8_t  unitChMask;
    bool     hasHelmet;
    bool     hasVest;
    bool     usedFallbackBone;
    bool     hasCoverOverlay;
    bool     hasBuiltInStrobe;
    float    domeRadiusMm;
    int      autoVisCount;
    bool     hasModelOverride[CH_COUNT];
    bool     hasSkinShellOverride[CH_COUNT];
    bool     skinDisabled[CH_COUNT];
    char     helmetBaseName[96];
    char     helmetSkinKey[128];
    char     vestBaseName[96];
    char     vestSkinKey[128];
    float    vestBackCtrZ;
    float    vestShoulderUpX;
    float    vestChestZ;
    Vec3     scannedAnchor[CH_COUNT];
    Vec3     scannedNormal[CH_COUNT];
    Vec3     scannedTangent[CH_COUNT];
    Vec3     finalLocal[CH_COUNT];
    /* Cached mesh descriptors for 1-click live Snap & Wrap raycasting */
    int      helmPartCount;
    char     helmPartFiles[MAX_COMP_MESH_PARTS][128];
    uint32_t helmPartHashes[MAX_COMP_MESH_PARTS];
    bool     helmPartSkinned[MAX_COMP_MESH_PARTS];
    int      vestPartCount;
    char     vestPartFiles[MAX_COMP_MESH_PARTS][128];
    uint32_t vestPartHashes[MAX_COMP_MESH_PARTS];
    bool     vestPartSkinned[MAX_COMP_MESH_PARTS];
} SelectedTelemetry;

static SelectedTelemetry g_selInfo = {0};

/* =========================================================================
 * Engine Symbols, Field Offsets & Function Pointers
 * ========================================================================= */

typedef const void* (*FnGetModel)(const DK2_HashedString* name);
typedef void*       (*FnGetSelectedHuman)(void* gameInput);
typedef bool        (*FnIsAnyMenuOpened)(void* gameGui);
typedef bool        (*FnRaycastClosest)(const void* colWorld, const void* params, void* result);

/* ImGui draw functions (for Live Editor Window) */
typedef void* (*FnGetFgDrawList)(void);
typedef void  (*FnAddRectFilled)(void* dl, const Vec2* a, const Vec2* b, uint32_t col, float rounding, int flags);
typedef void  (*FnAddRect)(void* dl, const Vec2* a, const Vec2* b, uint32_t col, float rounding, int flags, float thickness);
typedef void  (*FnAddLine)(void* dl, const Vec2* a, const Vec2* b, uint32_t col, float thickness);
typedef void  (*FnAddText4)(void* dl, const Vec2* pos, uint32_t col, const char* text_begin, const char* text_end);

static const DK2ML_API* g_api = NULL;
static wchar_t          g_iniPath[1024] = {0};

/* Globals */
static void** g_ppRenderer         = NULL;
static void** g_ppGameClient       = NULL;
static void** g_ppGameInput        = NULL;
static void** g_ppGameGUI          = NULL;
static void*  g_pHumanClientList   = NULL;

/* Functions */
static FnGetModel         g_fnGetModel         = NULL;
static FnGetSelectedHuman g_fnGetSelectedHuman = NULL;
static FnIsAnyMenuOpened  g_fnIsAnyMenuOpened  = NULL;
static FnRaycastClosest   g_fnRaycastClosest   = NULL;
static void*              g_fnRenderSceneSolid = NULL;
static void*              g_fnRenderSceneUI    = NULL;
static void*              g_fnRenderGame       = NULL;

/* ImGui */
static FnGetFgDrawList g_fnGetFgList      = NULL;
static FnAddRectFilled g_fnAddRectFilled  = NULL;
static FnAddRect       g_fnAddRect        = NULL;
static FnAddLine       g_fnAddLine        = NULL;
static FnAddText4      g_fnAddText4       = NULL;
static void**          g_ppImGuiContext   = NULL;
static int32_t         g_offImGuiIo       = -1;
static int32_t         g_offImGuiDispSize = -1;

/* Enum values */
static int64_t g_stateRunning  = 8;
static int64_t g_humanGoodGuy  = 0;

/* Offsets: LinkedList<Human_Client> */
static int32_t g_offListHead   = -1;
static int32_t g_offListNext   = -1;
static int32_t g_offListOwner  = -1;

/* Offsets: GameCommon / GameClient */
static int32_t g_offGcColWorld   = -1;
static int32_t g_offGcIsNight    = -1;
static int32_t g_offGcGameTime   = -1;
static int32_t g_offGcClientTime = -1;
static int32_t g_offGcIsMulti    = -1;
static int32_t g_offGcChatMsgs   = -1;
static int32_t g_offGcNumChat    = -1;
static int32_t g_offChatMsgTxt   = -1;
static uint32_t g_szChatMsg      = 0;
typedef void (*FnNetSendChat)(void* gameClient, const char* msg);
static FnNetSendChat g_fnNetSendChat   = NULL;
static void*         g_fnNetProcCmd    = NULL;

/* --- FitD Replay Timeline & Co-op Sync (\x01FI) --- */
#define FITD_REPLAY_MAGIC   0x44544946u /* 'FITD' */
#define FITD_REPLAY_VERSION 1u
#define FITD_REPLAY_MAX_EV  4096u

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint8_t  initIrMaster;
    uint8_t  initVisMaster;
    uint16_t reserved;
    uint32_t eventCount;
} FitdReplayHeader;

typedef struct {
    int32_t  timeMs;
    uint32_t entityId; /* 0 = global master toggle; >0 = unit channel mask toggle */
    uint8_t  irMaster;
    uint8_t  visMaster;
    uint8_t  unitMask;
    uint8_t  flags;
} FitdReplayEvent;

static FitdReplayEvent  g_fitdRecEvents[FITD_REPLAY_MAX_EV];
static uint32_t         g_fitdRecCount = 0;
static bool             g_fitdRecInitIr = true;
static bool             g_fitdRecInitVis = false;
static bool             g_fitdPlayHasData = false;
static FitdReplayHeader g_fitdPlayHeader;
static FitdReplayEvent  g_fitdPlayEvents[FITD_REPLAY_MAX_EV];
static uint32_t         g_fitdPlayCount = 0;
static bool             g_fitdCoopInRecv = false;

/* Offsets: GameRenderer & Camera */
static int32_t g_offRenOpts          = -1;
static int32_t g_offRenOptsNvg       = -1;
static int32_t g_offRenMap           = -1;
static int32_t g_offRenMapNight      = -1;
static int32_t g_offRenCamera        = -1;
static int32_t g_offRenObjPool       = -1;
static int32_t g_offCamPos           = -1;
static int32_t g_offCamMatView       = -1;
static int32_t g_offCamMatProj       = -1;

/* Offsets: Entity_Common / Entity_Client / Human_Client / Human_Template */
static int32_t g_offEntId            = -1;
static int32_t g_offEntTemplate      = -1;
static int32_t g_offEntHealth        = -1;
static int32_t g_offEntOrigin        = -1;
static int32_t g_offEntRenderObjs    = -1;
static int32_t g_offEntAnimMgr       = -1;
static int32_t g_offEntHiddenFow     = -1;
static int32_t g_offHumanHasNvg      = -1;
static int32_t g_offHumanHasPermNvg  = -1;
static int32_t g_offHumanHasScopeNvg = -1;
static int32_t g_offHumanColorIdx    = -1;
static int32_t g_offHumanId          = -1;
static int32_t g_offHumanIdName      = -1;
static int32_t g_offStaticStrBuf     = 0;
static int32_t g_offHumanTmplType    = -1;

/* Offsets: sRenderObject / sRenderObject_Template / sRenderGeometry / sRenderObjectData */
static uint32_t g_szRenderObj        = 0;
static int32_t  g_offRoGeom          = -1;
static int32_t  g_offRoData          = -1;
static int32_t  g_offRoTemplate      = -1;
static int32_t  g_offRoAttachNode    = -1;
static int32_t  g_offRoDataTr        = -1;
static int32_t  g_offRoDataNumBones  = -1;
static int32_t  g_offRoTmplFileName  = -1;
static int32_t  g_offRoTmplAttach    = -1;
static int32_t  g_offRoTmplDiffuseTex= -1;
static int32_t  g_offGeomKhmHash     = -1;

/* Offsets: KHM::sModelDefinition / sObjectMesh / sObjectBase / sSkeleton / sSkeletonNode */
static int32_t  g_offModelFileName   = -1;
static int32_t  g_offModelMesh       = -1;
static int32_t  g_offModelNumHelpers = -1;
static int32_t  g_offModelHelpers    = -1;
static uint32_t g_szObjBase          = 0;
static int32_t  g_offObjBaseName     = -1;
static int32_t  g_offObjBaseMatG     = -1;
static int32_t  g_offMeshNumVerts    = -1;
static int32_t  g_offMeshVerts       = -1;
static int32_t  g_offMeshNumIndices  = -1;
static int32_t  g_offMeshIndices     = -1;
static int32_t  g_offMeshMin         = -1;
static int32_t  g_offMeshMax         = -1;
static int32_t  g_offMeshVolume      = -1;
static int32_t  g_offAnimSkel        = -1;
static int32_t  g_offSkelNumNodes    = -1;
static int32_t  g_offSkelNodes       = -1;
static int32_t  g_offSkelAttachments = -1;
static uint32_t g_szSkelNode         = 0;
static int32_t  g_offSkelNodeMatG    = -1;
static int32_t  g_offSkelNodeName    = -1;
static int32_t  g_offSkelNodeParentId= -1;
static int32_t  g_offListSkelData    = 8;
static int32_t  g_offListSkelCount   = 16;

/* Offsets: CollisionWorld::sRaycastParams / sRaycastResult */
static uint32_t g_szRayParams        = 0;
static uint32_t g_szRayResult        = 0;
static int32_t  g_offRayOrigin       = -1;
static int32_t  g_offRayDir          = -1;
static int32_t  g_offRayDist         = -1;
static int32_t  g_offRayFlags        = -1;
static int32_t  g_offRayIgnore       = -1;
static int32_t  g_offRayResBlocking  = -1;
static int32_t  g_offRayResDist      = -1;

/* List<T> layout (verified: m_size +0, m_list +8, m_elements +16) */
static int32_t  g_offListData        = 8;
static int32_t  g_offListCount       = 16;

/* Captured camera matrices from RenderSceneSolid / RenderGame */
static Mat4     g_sceneView          = {{0}};
static Mat4     g_sceneProj          = {{0}};
static Vec3     g_sceneCamPos        = {0, 0, 0};
static bool     g_cameraReady        = false;
static bool     g_deferredReplayDraw = false;

/* Live Editor Window UI state */
static const float k_uiWinW          = 488.0f;
static const float k_uiWinH          = 668.0f;
static bool     g_uiOpen             = false;
static bool     g_uiEditUnit         = false; /* false=All Operators (Global), true=Selected Unit */
static bool     g_uiEditSkin         = true;  /* true=Bind 3D Gear/Position to Selected Helmet/Vest Skin, false=Global */
static int      g_uiChannel          = CH_IR; /* Active slot (0..2 Helmet, 3..5 Plate Carrier) */
static int      g_uiStrobeEnv        = STROBE_ENV_NIGHT_NVG; /* Selected lighting env tab for CH_IR */
static int      g_liveStrobeEnv      = STROBE_ENV_DAY;       /* Live mission lighting env (updated per frame) */
static int      g_uiTab              = 0;     /* 0=Gear & Patch, 1=Light & Color, 2=Position, 3=Options */
static Vec2     g_uiPos              = { 48.0f, 64.0f };
static uint32_t g_uiPinnedEntId      = 0u;    /* Persistent operator target in Live Editor (survives Planning Mode / clicks) */
static uint32_t g_lastGameSelEntId   = 0u;
static uint32_t g_uiSquadEntIds[16]  = {0};
static int      g_uiSquadCount       = 0;
static bool     g_uiDragging         = false;
static bool     g_uiCapturing        = false;
static Vec2     g_uiDragOffset       = { 0.0f, 0.0f };
static int      g_uiActiveSlider     = -1;
static int      g_uiCaptureKeyTarget = 0;     /* 0=none, 1=IR, 2=Vis, 3=UnitIR, 4=UnitVis, 5=Editor */
static bool     g_prevLmbDown        = false;
static bool     g_prevKeyIr          = false;
static bool     g_prevKeyVis         = false;
static bool     g_prevKeyUnitIr      = false;
static bool     g_prevKeyUnitVis     = false;
static bool     g_prevKeyEditor      = false;
static uint64_t g_startTickMs        = 0;

/* =========================================================================
 * Small Math & String Utilities
 * ========================================================================= */

static float clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static int clampi(int v, int lo, int hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static Vec3 vec3_sub(Vec3 a, Vec3 b) {
    Vec3 r = { a.x - b.x, a.y - b.y, a.z - b.z };
    return r;
}

static float vec3_dot(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static float vec3_len(Vec3 v) {
    return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
}

static Vec3 vec3_norm(Vec3 v) {
    float l = vec3_len(v);
    if (l > 1e-5f) {
        Vec3 r = { v.x / l, v.y / l, v.z / l };
        return r;
    }
    Vec3 z = { 0.0f, 1.0f, 0.0f };
    return z;
}

static Vec3 vec3_add(Vec3 a, Vec3 b) {
    Vec3 r = { a.x + b.x, a.y + b.y, a.z + b.z };
    return r;
}

static Vec3 vec3_scale(Vec3 v, float s) {
    Vec3 r = { v.x * s, v.y * s, v.z * s };
    return r;
}

static Vec3 vec3_cross(Vec3 a, Vec3 b) {
    Vec3 r = {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
    return r;
}

static Vec3 mat3x4_mul_point(const Mat3x4* m, Vec3 p) {
    Vec3 r;
    r.x = m->m[0] * p.x + m->m[1] * p.y + m->m[2]  * p.z + m->m[3];
    r.y = m->m[4] * p.x + m->m[5] * p.y + m->m[6]  * p.z + m->m[7];
    r.z = m->m[8] * p.x + m->m[9] * p.y + m->m[10] * p.z + m->m[11];
    return r;
}

static Vec3 mat3x4_mul_dir(const Mat3x4* m, Vec3 d) {
    Vec3 r;
    r.x = m->m[0] * d.x + m->m[1] * d.y + m->m[2]  * d.z;
    r.y = m->m[4] * d.x + m->m[5] * d.y + m->m[6]  * d.z;
    r.z = m->m[8] * d.x + m->m[9] * d.y + m->m[10] * d.z;
    return r;
}

static bool mat3x4_is_valid(const Mat3x4* m) {
    for (int i = 0; i < 12; ++i) {
        if (!isfinite(m->m[i])) return false;
    }
    float len0 = m->m[0] * m->m[0] + m->m[4] * m->m[4] + m->m[8] * m->m[8];
    float len1 = m->m[1] * m->m[1] + m->m[5] * m->m[5] + m->m[9] * m->m[9];
    return (len0 > 1e-4f && len0 < 100.0f && len1 > 1e-4f && len1 < 100.0f);
}

static uint32_t fnv1a_32_ci(const char* s) {
    uint32_t h = 0x811c9dc5u;
    if (!s) return 0u;
    while (*s) {
        unsigned char c = (unsigned char)*s++;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        if (c == '\\') c = '/';
        h ^= c;
        h *= 0x01000193u;
    }
    return h;
}

static bool str_contains_ci(const char* haystack, const char* needle) {
    if (!haystack || !needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    for (const char* p = haystack; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            ++i;
        }
        if (i == nlen) return true;
    }
    return false;
}

static void extract_basename_lower(const char* path, char* out, size_t outSz) {
    if (!out || outSz == 0) return;
    out[0] = '\0';
    if (!path) return;
    const char* last = path;
    for (const char* p = path; *p; ++p) {
        if (*p == '/' || *p == '\\') last = p + 1;
    }
    size_t i = 0;
    while (last[i] && i + 1 < outSz) {
        out[i] = (char)tolower((unsigned char)last[i]);
        ++i;
    }
    out[i] = '\0';
}

static void extract_stem_lower(const char* base, char* out, size_t outSz) {
    if (!out || outSz == 0) return;
    out[0] = '\0';
    if (!base || !base[0]) return;
    const char* dot = strrchr(base, '.');
    size_t len = (dot && dot > base) ? (size_t)(dot - base) : strlen(base);
    if (len >= outSz) len = outSz - 1;
    for (size_t i = 0; i < len; ++i) {
        out[i] = (char)tolower((unsigned char)base[i]);
    }
    out[len] = '\0';
}

static void build_helmet_skin_key(const char* khmBase, const char* diffuseTexPath,
                                  const char* coverBase, char* outKey, size_t outSz) {
    if (!outKey || outSz == 0) return;
    outKey[0] = '\0';
    if (!khmBase || !khmBase[0]) return;

    char khmStem[96] = {0};
    extract_stem_lower(khmBase, khmStem, sizeof(khmStem));

    char texBase[96] = {0};
    char texStem[96] = {0};
    if (diffuseTexPath && diffuseTexPath[0]) {
        extract_basename_lower(diffuseTexPath, texBase, sizeof(texBase));
        extract_stem_lower(texBase, texStem, sizeof(texStem));
    }

    char covStem[96] = {0};
    if (coverBase && coverBase[0] && _stricmp(coverBase, khmBase) != 0) {
        extract_stem_lower(coverBase, covStem, sizeof(covStem));
    }

    bool addTex = (texStem[0] != '\0' && _stricmp(texStem, khmStem) != 0);
    bool addCov = (covStem[0] != '\0');

    if (addTex && addCov) {
        snprintf(outKey, outSz, "%s@%s+%s", khmBase, texStem, covStem);
    } else if (addTex) {
        snprintf(outKey, outSz, "%s@%s", khmBase, texStem);
    } else if (addCov) {
        snprintf(outKey, outSz, "%s+%s", khmBase, covStem);
    } else {
        snprintf(outKey, outSz, "%s", khmBase);
    }
}

static void format_short_skin_label(const char* skinKey, char* out, size_t outSz, size_t maxChars) {
    if (!out || outSz == 0) return;
    out[0] = '\0';
    if (!skinKey || !skinKey[0]) return;

    char clean[128] = {0};
    const char* khmExt = strstr(skinKey, ".khm");
    if (khmExt) {
        size_t pre = (size_t)(khmExt - skinKey);
        if (pre >= sizeof(clean)) pre = sizeof(clean) - 1;
        memcpy(clean, skinKey, pre);
        snprintf(clean + pre, sizeof(clean) - pre, "%s", khmExt + 4);
    } else {
        snprintf(clean, sizeof(clean), "%s", skinKey);
    }

    size_t len = strlen(clean);
    if (maxChars >= 4 && len > maxChars) {
        size_t keep = maxChars - 2;
        if (keep >= outSz - 3) keep = outSz - 3;
        memcpy(out, clean, keep);
        out[keep]     = '.';
        out[keep + 1] = '.';
        out[keep + 2] = '\0';
    } else {
        snprintf(out, outSz, "%s", clean);
    }
}

static void vk_to_name(int vk, char* buf, size_t sz) {
    if (vk <= 0 || vk >= 255) { snprintf(buf, sz, "None"); return; }
    if (vk >= VK_F1 && vk <= VK_F12) { snprintf(buf, sz, "F%d", vk - VK_F1 + 1); return; }
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) { snprintf(buf, sz, "%c", (char)vk); return; }
    switch (vk) {
        case VK_TAB:      snprintf(buf, sz, "Tab"); return;
        case VK_SPACE:    snprintf(buf, sz, "Space"); return;
        case VK_OEM_3:    snprintf(buf, sz, "~"); return;
        case VK_OEM_2:    snprintf(buf, sz, "/"); return;
        case VK_OEM_4:    snprintf(buf, sz, "["); return;
        case VK_OEM_6:    snprintf(buf, sz, "]"); return;
        case VK_OEM_MINUS:snprintf(buf, sz, "-"); return;
        case VK_OEM_PLUS: snprintf(buf, sz, "="); return;
        case VK_INSERT:   snprintf(buf, sz, "Ins"); return;
        case VK_DELETE:   snprintf(buf, sz, "Del"); return;
        case VK_HOME:     snprintf(buf, sz, "Home"); return;
        case VK_END:      snprintf(buf, sz, "End"); return;
        case VK_PRIOR:    snprintf(buf, sz, "PgUp"); return;
        case VK_NEXT:     snprintf(buf, sz, "PgDn"); return;
        case VK_MBUTTON:  snprintf(buf, sz, "Mouse3"); return;
        case VK_XBUTTON1: snprintf(buf, sz, "Mouse4"); return;
        case VK_XBUTTON2: snprintf(buf, sz, "Mouse5"); return;
        default:          snprintf(buf, sz, "VK_%d", vk); return;
    }
}

/* =========================================================================
 * Default Channel Profiles
 * ========================================================================= */

static float get_default_shell_scale(int shellModel) {
    /* Effective scale is multiplied by per-helmet dome ratio on helmet channels (1.0 on vest). */
    switch (shellModel) {
        case SHELL_HELSTAR6:  return 0.96f;
        case SHELL_VLITE:     return 0.84f;
        case SHELL_MS2000:    return 0.90f;
        case SHELL_MANTA:     return 0.98f;
        case SHELL_TRILOBYTE: return 0.96f;
        case SHELL_GLOWSTICK: return 1.00f;
        case SHELL_IR_PATCH:  return 1.00f;
        default:              return 1.00f;
    }
}

static void get_default_shell_light_shape(int shellModel, int* outShape, float* outAspect) {
    /* Physically matching emitter shape & aspect ratio for each 3D module */
    switch (shellModel) {
        case SHELL_VLITE:
            if (outShape)  *outShape  = SHAPE_VLITE_CURVED;
            if (outAspect) *outAspect = 2.65f;
            break;
        case SHELL_GLOWSTICK:
            if (outShape)  *outShape  = SHAPE_VLITE_BAR;
            if (outAspect) *outAspect = 3.40f;
            break;
        case SHELL_TRILOBYTE:
            if (outShape)  *outShape  = SHAPE_OVAL;
            if (outAspect) *outAspect = 1.45f;
            break;
        case SHELL_HELSTAR6:
        case SHELL_MANTA:
        case SHELL_MS2000:
            if (outShape)  *outShape  = SHAPE_ROUND;
            if (outAspect) *outAspect = 1.00f;
            break;
        default:
            /* SHELL_NONE (Light Only): keep caller's custom shape & aspect */
            break;
    }
}

static float get_shell_surface_nudge(int shellModel, int chIdx) {
    if (IS_VEST_CHANNEL(chIdx) || shellModel == SHELL_GLOWSTICK || shellModel == SHELL_IR_PATCH) {
        return 0.0f;
    }
    if (chIdx == CH_IR) {
        if (shellModel == SHELL_VLITE) return 0.0005f;
        return 0.0f;
    } else {
        if (shellModel == SHELL_HELSTAR6 || shellModel == SHELL_MANTA ||
            shellModel == SHELL_TRILOBYTE || shellModel == SHELL_MS2000) {
            return -0.0010f;
        }
        return 0.0f;
    }
}

static void init_light_profile_vis_default(StrobeLightProfile* lp, bool enabled) {
    memset(lp, 0, sizeof(*lp));
    lp->enabled           = enabled;
    lp->pattern           = PATTERN_STEADY;
    lp->syncMode          = SYNC_INDEPENDENT;
    lp->freqHz            = 0.80f;
    lp->dutyPct           = 18.0f;
    lp->afterglowPct      = 24.0f;
    lp->colorR            = 95;
    lp->colorG            = 255;
    lp->colorB            = 115;
    lp->coreIntensityPct  = 105.0f;
    lp->glowIntensityPct  = 34.0f;
    lp->flareIntensityPct = 5.0f;
    lp->coreSize          = 0.56f;
    lp->glowSize          = 0.48f;
    lp->masterBrightPct   = 55.0f;
}

static void init_light_profile_ir_default(StrobeLightProfile* lp, bool enabled) {
    memset(lp, 0, sizeof(*lp));
    lp->enabled           = enabled;
    lp->pattern           = PATTERN_DOUBLE_PULSE;
    lp->syncMode          = SYNC_INDEPENDENT;
    lp->freqHz            = 0.68f;
    lp->dutyPct           = 11.0f;
    lp->afterglowPct      = 42.0f;
    lp->colorR            = 218;
    lp->colorG            = 246;
    lp->colorB            = 255;
    lp->coreIntensityPct  = 175.0f;
    lp->glowIntensityPct  = 88.0f;
    lp->flareIntensityPct = 48.0f;
    lp->coreSize          = 0.72f;
    lp->glowSize          = 0.78f;
    lp->masterBrightPct   = 95.0f;
}

static void sync_ir_legacy_from_nvg(StrobeChannel* ir) {
    if (!ir) return;
    const StrobeLightProfile* nvg = &ir->envProf[STROBE_ENV_NIGHT_NVG];
    ir->pattern           = nvg->pattern;
    ir->syncMode          = nvg->syncMode;
    ir->freqHz            = nvg->freqHz;
    ir->dutyPct           = nvg->dutyPct;
    ir->afterglowPct      = nvg->afterglowPct;
    ir->colorR            = nvg->colorR;
    ir->colorG            = nvg->colorG;
    ir->colorB            = nvg->colorB;
    ir->coreIntensityPct  = nvg->coreIntensityPct;
    ir->glowIntensityPct  = nvg->glowIntensityPct;
    ir->flareIntensityPct = nvg->flareIntensityPct;
    ir->coreSize          = nvg->coreSize;
    ir->glowSize          = nvg->glowSize;
    ir->masterBrightPct   = nvg->masterBrightPct;
    bool d = ir->envProf[STROBE_ENV_DAY].enabled;
    bool n = ir->envProf[STROBE_ENV_NIGHT_NO_NVG].enabled;
    bool g = ir->envProf[STROBE_ENV_NIGHT_NVG].enabled;
    if (!d && !n && !g)      ir->condMode = COND_SHELL_ONLY;
    else if (!d && !n && g)  ir->condMode = COND_NIGHT_NVG;
    else if (d && !n && !g)  ir->condMode = COND_DAY_ONLY;
    else if (!d && n && g)   ir->condMode = COND_NIGHT_ONLY;
    else                     ir->condMode = COND_ALWAYS;
}

static void copy_channel_to_light_profile(const StrobeChannel* c, StrobeLightProfile* out) {
    memset(out, 0, sizeof(*out));
    if (!c) return;
    out->enabled           = c->enabled;
    out->pattern           = c->pattern;
    out->syncMode          = c->syncMode;
    out->freqHz            = c->freqHz;
    out->dutyPct           = c->dutyPct;
    out->afterglowPct      = c->afterglowPct;
    out->colorR            = c->colorR;
    out->colorG            = c->colorG;
    out->colorB            = c->colorB;
    out->coreIntensityPct  = c->coreIntensityPct;
    out->glowIntensityPct  = c->glowIntensityPct;
    out->flareIntensityPct = c->flareIntensityPct;
    out->coreSize          = c->coreSize;
    out->glowSize          = c->glowSize;
    out->masterBrightPct   = c->masterBrightPct;
}

static void init_channel_defaults(int ch) {
    StrobeChannel* c = &g_ch[ch];
    memset(c, 0, sizeof(*c));
    c->syncMode         = SYNC_INDEPENDENT;
    c->shellLengthScale = 1.00f;
    c->shellThickScale  = 1.00f;

    if (ch == CH_IR) {
        /* Multi-spectrum Helmet Crown Strobe (Day / Night NVG Off / Night NVG On profiles) */
        c->enabled           = true;
        c->condMode          = COND_NIGHT_NVG;
        c->shape             = SHAPE_ROUND;
        c->shapeAspect       = 2.20f;
        c->shapeAngleDeg     = 0.0f;
        init_light_profile_vis_default(&c->envProf[STROBE_ENV_DAY],          false);
        init_light_profile_vis_default(&c->envProf[STROBE_ENV_NIGHT_NO_NVG], false);
        init_light_profile_ir_default (&c->envProf[STROBE_ENV_NIGHT_NVG],    true);
        sync_ir_legacy_from_nvg(c);
        c->shellModel        = SHELL_HELSTAR6;
        c->shellScale        = get_default_shell_scale(SHELL_HELSTAR6);
        c->shellYawDeg       = 0.0f;
        c->shellPitchDeg     = 0.0f;
        c->shellRollDeg      = 0.0f;
        c->shellColorR       = 132;
        c->shellColorG       = 118;
        c->shellColorB       = 96;
    } else if (ch == CH_VIS1 || ch == CH_VIS2) {
        /* Helmet Side Lights #1/#2: Rear-side V-Lite Tactical Green */
        c->enabled           = true;
        c->condMode          = COND_ALWAYS;
        c->shape             = SHAPE_VLITE_BAR;
        c->shapeAspect       = 2.65f;
        c->shapeAngleDeg     = 0.0f;
        c->pattern           = PATTERN_STEADY;
        c->freqHz            = 0.80f;
        c->dutyPct           = 18.0f;
        c->afterglowPct      = 24.0f;
        c->colorR            = 95;
        c->colorG            = 255;
        c->colorB            = 115;
        c->coreIntensityPct  = 105.0f;
        c->glowIntensityPct  = 34.0f;
        c->flareIntensityPct = 5.0f;
        c->coreSize          = 0.56f;
        c->glowSize          = 0.48f;
        c->masterBrightPct   = 55.0f;
        c->shellModel        = SHELL_VLITE;
        c->shellScale        = get_default_shell_scale(SHELL_VLITE);
        c->shellYawDeg       = 0.0f;
        c->shellPitchDeg     = 0.0f;
        c->shellRollDeg      = 0.0f;
        c->shellColorR       = 152;
        c->shellColorG       = 136;
        c->shellColorB       = 112;
        c->patchCurvePct     = 100.0f; /* Auto-wrap around curved helmet dome if user picks IR Patch */
    } else {
        /* Plate Carrier / MOLLE channels (CH_VEST1..3):
         * Default OFF so nothing spawns on vests until the user enables them!
         * Auto-scanned live on every plate carrier (LV-119, FCPC, JPC, AVS, A18, Vanilla, etc.):
         *   - Vest #1: Back Right GP Pouch / MOLLE  -> Laser-Cut USA IR Patch (0.92x, Black Cordura)
         *   - Vest #2: Back Left Vertical MOLLE     -> 1:1 3D Cyalume Glowstick (Tactical Green)
         *   - Vest #3: Front Upper Chest Velcro     -> Laser-Cut USA IR Patch (1.00x, Black Cordura) */
        c->enabled           = false;
        c->shape             = SHAPE_VLITE_BAR;
        c->shapeAspect       = 3.40f;
        c->shapeAngleDeg     = 0.0f;
        c->pattern           = PATTERN_STEADY;
        c->freqHz            = 0.80f;
        c->dutyPct           = 20.0f;
        c->afterglowPct      = 25.0f;
        c->shellLengthScale  = 1.00f;
        c->shellThickScale   = 1.00f;
        c->shellYawDeg       = 0.0f;
        c->shellPitchDeg     = 0.0f;
        c->shellRollDeg      = 0.0f;
        c->patchDesign       = 0; /* USA */
        c->patchCurvePct     = 10.0f; /* Subtle plate contour on vests (0%=flat, 100%=sharp wrap) */
        if (ch == CH_VEST2) {
            c->condMode          = COND_ALWAYS;
            c->colorR            = 88;
            c->colorG            = 255;
            c->colorB            = 118; /* Tactical Green ChemLight */
            c->coreIntensityPct  = 118.0f;
            c->glowIntensityPct  = 46.0f;
            c->flareIntensityPct = 4.0f;
            c->coreSize          = 0.62f;
            c->glowSize          = 0.56f;
            c->masterBrightPct   = 78.0f;
            c->shellModel        = SHELL_GLOWSTICK;
            c->shellScale        = 1.00f;
            c->shellColorR       = 152;
            c->shellColorG       = 136;
            c->shellColorB       = 112;
        } else {
            c->condMode          = COND_NIGHT_NVG; /* Passive SOLAS IR Velcro patch */
            c->colorR            = 218;
            c->colorG            = 246;
            c->colorB            = 255;
            c->coreIntensityPct  = 110.0f;
            c->glowIntensityPct  = 0.0f;
            c->flareIntensityPct = 0.0f;
            c->coreSize          = 0.62f;
            c->glowSize          = 0.56f;
            c->masterBrightPct   = 75.0f;
            c->shellModel        = SHELL_IR_PATCH;
            c->shellScale        = (ch == CH_VEST1) ? 0.92f : 1.00f;
            c->shellColorR       = 26;
            c->shellColorG       = 28;
            c->shellColorB       = 32; /* Matte Black Cordura */
        }
    }
}

/* =========================================================================
 * INI Persistence, Per-Channel Model Overrides & Per-Unit Profiles
 * ========================================================================= */

static ModelOffsetOverride* find_model_override(int ch, const char* baseName) {
    if (ch < 0 || ch >= CH_COUNT || !baseName || !baseName[0]) return NULL;
    for (int i = 0; i < g_modelOverrideCount[ch]; ++i) {
        if (_stricmp(g_modelOverrides[ch][i].baseName, baseName) == 0) {
            return &g_modelOverrides[ch][i];
        }
    }
    return NULL;
}

static ModelOffsetOverride* find_model_override_ex(int ch, const char* skinKey, const char* baseKhm) {
    ModelOffsetOverride* ov = find_model_override(ch, skinKey);
    if (ov) return ov;
    if (baseKhm && baseKhm[0] && (!skinKey || _stricmp(skinKey, baseKhm) != 0)) {
        return find_model_override(ch, baseKhm);
    }
    return NULL;
}

static void init_resolved_phys_from_channel(const StrobeChannel* c, ResolvedPhysicalModule* out) {
    memset(out, 0, sizeof(*out));
    if (!c) return;
    out->shellModel       = c->shellModel;
    out->shellScale       = c->shellScale;
    out->shellLengthScale = (c->shellLengthScale > 0.05f) ? c->shellLengthScale : 1.00f;
    out->shellThickScale  = (c->shellThickScale  > 0.05f) ? c->shellThickScale  : 1.00f;
    out->shellYawDeg      = c->shellYawDeg;
    out->shellPitchDeg    = c->shellPitchDeg;
    out->shellRollDeg     = c->shellRollDeg;
    out->shellColorR      = c->shellColorR;
    out->shellColorG      = c->shellColorG;
    out->shellColorB      = c->shellColorB;
    out->patchDesign      = clampi(c->patchDesign, 0, get_patch_count() - 1);
    out->patchCurvePct    = clampf(c->patchCurvePct, -50.0f, 150.0f);
    out->shape            = c->shape;
    out->shapeAspect      = c->shapeAspect;
    out->shapeAngleDeg    = c->shapeAngleDeg;
    out->upCm             = c->offsetUpCm;
    out->sideCm           = c->offsetSideCm;
    out->fwdCm            = c->offsetFwdCm;
    out->skinHasShell     = false;
    out->skinDisabled     = false;
}

static void resolve_physical_module(int ch, const char* skinKey, const char* baseKhm,
                                    ResolvedPhysicalModule* out) {
    if (ch < 0 || ch >= CH_COUNT) {
        memset(out, 0, sizeof(*out));
        return;
    }
    init_resolved_phys_from_channel(&g_ch[ch], out);
    const ModelOffsetOverride* ov = find_model_override_ex(ch, skinKey, baseKhm);
    if (!ov) return;

    float maxOff = IS_VEST_CHANNEL(ch) ? 45.0f : 35.0f;
    if (ov->hasShell) {
        out->shellModel       = clampi(ov->shellModel, 0, SHELL_COUNT - 1);
        out->shellScale       = clampf(ov->shellScale, 0.40f, 2.50f);
        out->shellLengthScale = clampf((ov->shellLengthScale > 0.05f) ? ov->shellLengthScale : 1.00f, 0.35f, 2.50f);
        out->shellThickScale  = clampf((ov->shellThickScale  > 0.05f) ? ov->shellThickScale  : 1.00f, 0.35f, 2.50f);
        out->shellYawDeg      = clampf(ov->shellYawDeg,   -180.0f, 180.0f);
        out->shellPitchDeg    = clampf(ov->shellPitchDeg, -180.0f, 180.0f);
        out->shellRollDeg     = clampf(ov->shellRollDeg,  -180.0f, 180.0f);
        out->shellColorR      = clampi(ov->shellColorR, 0, 255);
        out->shellColorG      = clampi(ov->shellColorG, 0, 255);
        out->shellColorB      = clampi(ov->shellColorB, 0, 255);
        out->patchDesign      = clampi(ov->patchDesign, 0, get_patch_count() - 1);
        out->patchCurvePct    = clampf(ov->patchCurvePct, -50.0f, 150.0f);
        out->shape            = clampi(ov->shape, 0, SHAPE_COUNT - 1);
        out->shapeAspect      = clampf(ov->shapeAspect, 1.0f, 4.5f);
        out->shapeAngleDeg    = clampf(ov->shapeAngleDeg, -90.0f, 90.0f);
        out->upCm             = clampf(ov->upCm,   -maxOff, maxOff);
        out->sideCm           = clampf(ov->sideCm, -maxOff, maxOff);
        out->fwdCm            = clampf(ov->fwdCm,  -maxOff, maxOff);
        out->skinHasShell     = true;
        out->skinDisabled     = ov->disabled;
    } else {
        out->upCm             = clampf(out->upCm   + ov->upCm,   -maxOff, maxOff);
        out->sideCm           = clampf(out->sideCm + ov->sideCm, -maxOff, maxOff);
        out->fwdCm            = clampf(out->fwdCm  + ov->fwdCm,  -maxOff, maxOff);
        out->skinDisabled     = ov->disabled;
    }
}

static void set_model_override(int ch, const char* baseName, float upCm, float sideCm, float fwdCm) {
    if (ch < 0 || ch >= CH_COUNT || !baseName || !baseName[0]) return;
    float maxOff = IS_VEST_CHANNEL(ch) ? 45.0f : 35.0f;
    ModelOffsetOverride* ov = find_model_override(ch, baseName);
    if (!ov) {
        if (g_modelOverrideCount[ch] >= MAX_MODEL_OVERRIDES) return;
        ov = &g_modelOverrides[ch][g_modelOverrideCount[ch]++];
        memset(ov, 0, sizeof(*ov));
        snprintf(ov->baseName, sizeof(ov->baseName), "%s", baseName);
        ov->hasShell         = false;
        ov->shellModel       = g_ch[ch].shellModel;
        ov->shellScale       = g_ch[ch].shellScale;
        ov->shellLengthScale = g_ch[ch].shellLengthScale;
        ov->shellThickScale  = g_ch[ch].shellThickScale;
        ov->shellYawDeg      = g_ch[ch].shellYawDeg;
        ov->shellPitchDeg    = g_ch[ch].shellPitchDeg;
        ov->shellRollDeg     = g_ch[ch].shellRollDeg;
        ov->shellColorR      = g_ch[ch].shellColorR;
        ov->shellColorG      = g_ch[ch].shellColorG;
        ov->shellColorB      = g_ch[ch].shellColorB;
        ov->patchDesign      = g_ch[ch].patchDesign;
        ov->patchCurvePct    = g_ch[ch].patchCurvePct;
        ov->shape            = g_ch[ch].shape;
        ov->shapeAspect      = g_ch[ch].shapeAspect;
        ov->shapeAngleDeg    = g_ch[ch].shapeAngleDeg;
    }
    ov->upCm   = clampf(upCm,   -maxOff, maxOff);
    ov->sideCm = clampf(sideCm, -maxOff, maxOff);
    ov->fwdCm  = clampf(fwdCm,  -maxOff, maxOff);
}

static void set_skin_shell_override(int ch, const char* skinKey, const ResolvedPhysicalModule* phys) {
    if (ch < 0 || ch >= CH_COUNT || !skinKey || !skinKey[0] || !phys) return;
    float maxOff = IS_VEST_CHANNEL(ch) ? 45.0f : 35.0f;
    ModelOffsetOverride* ov = find_model_override(ch, skinKey);
    if (!ov) {
        if (g_modelOverrideCount[ch] >= MAX_MODEL_OVERRIDES) return;
        ov = &g_modelOverrides[ch][g_modelOverrideCount[ch]++];
        memset(ov, 0, sizeof(*ov));
        snprintf(ov->baseName, sizeof(ov->baseName), "%s", skinKey);
    }
    ov->hasShell         = true;
    ov->upCm             = clampf(phys->upCm,             -maxOff,  maxOff);
    ov->sideCm           = clampf(phys->sideCm,           -maxOff,  maxOff);
    ov->fwdCm            = clampf(phys->fwdCm,            -maxOff,  maxOff);
    ov->shellModel       = clampi(phys->shellModel,        0,       SHELL_COUNT - 1);
    ov->shellScale       = clampf(phys->shellScale,        0.40f,   2.50f);
    ov->shellLengthScale = clampf((phys->shellLengthScale > 0.05f) ? phys->shellLengthScale : 1.00f, 0.35f, 2.50f);
    ov->shellThickScale  = clampf((phys->shellThickScale  > 0.05f) ? phys->shellThickScale  : 1.00f, 0.35f, 2.50f);
    ov->shellYawDeg      = clampf(phys->shellYawDeg,     -180.0f,  180.0f);
    ov->shellPitchDeg    = clampf(phys->shellPitchDeg,   -180.0f,  180.0f);
    ov->shellRollDeg     = clampf(phys->shellRollDeg,    -180.0f,  180.0f);
    ov->shellColorR      = clampi(phys->shellColorR,       0,       255);
    ov->shellColorG      = clampi(phys->shellColorG,       0,       255);
    ov->shellColorB      = clampi(phys->shellColorB,       0,       255);
    ov->patchDesign      = clampi(phys->patchDesign,       0,       get_patch_count() - 1);
    ov->patchCurvePct    = clampf(phys->patchCurvePct,   -50.0f,    150.0f);
    ov->shape            = clampi(phys->shape,             0,       SHAPE_COUNT - 1);
    ov->shapeAspect      = clampf(phys->shapeAspect,       1.0f,    4.5f);
    ov->shapeAngleDeg    = clampf(phys->shapeAngleDeg,    -90.0f,   90.0f);
    ov->disabled         = phys->skinDisabled;
}

static void set_skin_channel_disabled(int ch, const char* skinKey, const char* baseKhm, bool disabled) {
    if (ch < 0 || ch >= CH_COUNT || !skinKey || !skinKey[0]) return;
    ResolvedPhysicalModule phys;
    resolve_physical_module(ch, skinKey, baseKhm, &phys);
    phys.skinDisabled = disabled;
    set_skin_shell_override(ch, skinKey, &phys);
}

static int count_total_skin_overrides(void) {
    int total = 0;
    for (int c = 0; c < CH_COUNT; ++c) total += g_modelOverrideCount[c];
    return total;
}

static void remove_model_override(int ch, const char* baseName) {
    if (ch < 0 || ch >= CH_COUNT || !baseName || !baseName[0]) return;
    for (int i = 0; i < g_modelOverrideCount[ch]; ++i) {
        if (_stricmp(g_modelOverrides[ch][i].baseName, baseName) == 0) {
            for (int j = i; j + 1 < g_modelOverrideCount[ch]; ++j) {
                g_modelOverrides[ch][j] = g_modelOverrides[ch][j + 1];
            }
            --g_modelOverrideCount[ch];
            return;
        }
    }
}

static UnitProfile* find_unit_profile(const char* unitKey) {
    if (!unitKey || !unitKey[0]) return NULL;
    for (int i = 0; i < g_unitProfileCount; ++i) {
        if (_stricmp(g_unitProfiles[i].unitKey, unitKey) == 0) {
            return &g_unitProfiles[i];
        }
    }
    return NULL;
}

static UnitProfile* get_or_create_unit_profile(const char* unitKey, bool isPersistent) {
    UnitProfile* up = find_unit_profile(unitKey);
    if (up) {
        if (isPersistent) up->isPersistent = true;
        return up;
    }
    if (!unitKey || !unitKey[0] || g_unitProfileCount >= MAX_UNIT_OVERRIDES) return NULL;
    up = &g_unitProfiles[g_unitProfileCount++];
    memset(up, 0, sizeof(*up));
    snprintf(up->unitKey, sizeof(up->unitKey), "%s", unitKey);
    up->isPersistent  = isPersistent;
    up->chMask        = CH_ALL_MASK;
    up->visSlotPolicy = -1; /* Inherit Global */
    for (int c = 0; c < CH_COUNT; ++c) {
        up->chCustom[c] = false;
        up->chCfg[c]    = g_ch[c];
    }
    return up;
}

static void ensure_unit_channel_custom(UnitProfile* up, int ch) {
    if (!up || ch < 0 || ch >= CH_COUNT) return;
    if (!up->chCustom[ch]) {
        up->chCfg[ch]    = g_ch[ch];
        up->chCustom[ch] = true;
    }
}

static uint8_t get_unit_ch_mask_by_key(const char* unitKey) {
    const UnitProfile* up = find_unit_profile(unitKey);
    return up ? up->chMask : CH_ALL_MASK;
}

static void toggle_unit_channel_by_key(const char* unitKey, bool isPersistent, int ch) {
    if (ch < 0 || ch >= CH_COUNT) return;
    UnitProfile* up = get_or_create_unit_profile(unitKey, isPersistent);
    if (!up) return;
    up->chMask ^= (uint8_t)(1u << ch);
}

static void set_unit_channel_enabled(const char* unitKey, bool isPersistent, int ch, bool enable) {
    if (!unitKey || !unitKey[0] || ch < 0 || ch >= CH_COUNT) return;
    UnitProfile* up = get_or_create_unit_profile(unitKey, isPersistent);
    if (!up) return;
    if (enable) {
        up->chMask |= (uint8_t)(1u << ch);
        if (up->chCustom[ch]) {
            up->chCfg[ch].enabled = true;
        } else if (!g_ch[ch].enabled) {
            ensure_unit_channel_custom(up, ch);
            up->chCfg[ch].enabled = true;
        }
    } else {
        up->chMask &= (uint8_t)~(1u << ch);
    }
}

static void set_global_channel_enabled(int ch, bool enable) {
    if (ch < 0 || ch >= CH_COUNT) return;
    g_ch[ch].enabled = enable;
    for (int i = 0; i < g_unitProfileCount; ++i) {
        UnitProfile* u = &g_unitProfiles[i];
        if (!u->chCustom[ch]) continue;
        if (!enable) {
            u->chCfg[ch].enabled = false;
        } else if ((u->chMask & (1u << ch)) != 0u) {
            u->chCfg[ch].enabled = true;
        }
    }
}

static void toggle_unit_visible_both_by_key(const char* unitKey, bool isPersistent) {
    UnitProfile* up = get_or_create_unit_profile(unitKey, isPersistent);
    if (!up) return;
    bool anyVis = ((up->chMask & CH_VIS_ALL_MASK) != 0u);
    if (anyVis) up->chMask &= (uint8_t)~CH_VIS_ALL_MASK;
    else        up->chMask |= CH_VIS_ALL_MASK;
}

static bool extract_human_unit_key(const uint8_t* human, uint32_t entId, char* outKey, size_t outSz) {
    if (human && g_offHumanId >= 0 && g_offHumanIdName >= 0 && g_offStaticStrBuf >= 0) {
        const char* name = (const char*)(human + g_offHumanId + g_offHumanIdName + g_offStaticStrBuf);
        if (name && name[0] >= 32 && name[0] < 127) {
            size_t len = strnlen(name, 47);
            if (len > 0) {
                snprintf(outKey, outSz, "%.*s", (int)len, name);
                return true; /* persistent named trooper */
            }
        }
    }
    snprintf(outKey, outSz, "#%u", entId);
    return false;
}

static void write_ini_int(const wchar_t* sec, const wchar_t* key, int val) {
    wchar_t buf[32];
    swprintf(buf, 32, L"%d", val);
    WritePrivateProfileStringW(sec, key, buf, g_iniPath);
}

static void save_model_overrides_section(int ch, const wchar_t* secName) {
    WritePrivateProfileStringW(secName, NULL, NULL, g_iniPath);
    for (int i = 0; i < g_modelOverrideCount[ch]; ++i) {
        const ModelOffsetOverride* ov = &g_modelOverrides[ch][i];
        wchar_t wKey[160], wVal[256];
        MultiByteToWideChar(CP_UTF8, 0, ov->baseName, -1, wKey, 160);
        if (ov->hasShell) {
            float lsc = (ov->shellLengthScale > 0.05f) ? ov->shellLengthScale : 1.00f;
            float tsc = (ov->shellThickScale  > 0.05f) ? ov->shellThickScale  : 1.00f;
            swprintf(wVal, 256, L"%.2f,%.2f,%.2f,%d,%.2f,%.1f,%.1f,%.1f,%d,%d,%d,%d,%.2f,%.1f,%d,%.2f,%.2f,%d,%.1f",
                     ov->upCm, ov->sideCm, ov->fwdCm,
                     ov->shellModel, ov->shellScale,
                     ov->shellYawDeg, ov->shellPitchDeg, ov->shellRollDeg,
                     ov->shellColorR, ov->shellColorG, ov->shellColorB,
                     ov->shape, ov->shapeAspect, ov->shapeAngleDeg,
                     ov->disabled ? 1 : 0, lsc, tsc, ov->patchDesign, ov->patchCurvePct);
        } else {
            swprintf(wVal, 256, L"%.2f,%.2f,%.2f",
                     ov->upCm, ov->sideCm, ov->fwdCm);
        }
        WritePrivateProfileStringW(secName, wKey, wVal, g_iniPath);
    }
}

static void seed_default_model_overrides(void) {
    for (int ch = 0; ch < CH_COUNT; ++ch) g_modelOverrideCount[ch] = 0;
    const size_t n = sizeof(k_defaultHelmetOffsets) / sizeof(k_defaultHelmetOffsets[0]);
    for (size_t i = 0; i < n; ++i) {
        const DefaultHelmetOffsetSeed* s = &k_defaultHelmetOffsets[i];
        ResolvedPhysicalModule phys;
        memset(&phys, 0, sizeof(phys));
        phys.upCm          = s->upCm;
        phys.sideCm        = s->sideCm;
        phys.fwdCm         = s->fwdCm;
        phys.shellModel    = s->shellModel;
        phys.shellScale    = s->shellScale;
        phys.shellYawDeg   = s->yawDeg;
        phys.shellPitchDeg = s->pitchDeg;
        phys.shellRollDeg  = s->rollDeg;
        phys.shellColorR   = s->colorR;
        phys.shellColorG   = s->colorG;
        phys.shellColorB   = s->colorB;
        phys.shape         = s->shape;
        phys.shapeAspect   = s->shapeAspect;
        phys.shapeAngleDeg = s->shapeAngleDeg;
        phys.skinHasShell  = true;
        set_skin_shell_override(s->ch, s->key, &phys);
    }
}

static void load_model_overrides_section(int ch, const wchar_t* secName) {
    wchar_t secBuf[16384];
    DWORD len = GetPrivateProfileSectionW(secName, secBuf, (DWORD)(sizeof(secBuf) / sizeof(secBuf[0])), g_iniPath);
    if (len == 0) return;
    const wchar_t* p = secBuf;
    while (*p && g_modelOverrideCount[ch] < MAX_MODEL_OVERRIDES) {
        const wchar_t* eq = wcschr(p, L'=');
        if (eq && eq > p) {
            wchar_t wKey[160];
            size_t klen = (size_t)(eq - p);
            if (klen >= 159) klen = 159;
            memcpy(wKey, p, klen * sizeof(wchar_t));
            wKey[klen] = L'\0';
            char keyUtf8[128];
            WideCharToMultiByte(CP_UTF8, 0, wKey, -1, keyUtf8, sizeof(keyUtf8), NULL, NULL);
            float u = 0.0f, s = 0.0f, f = 0.0f;
            int sm = 0, cr = 132, cg = 118, cb = 96;
            float sc = 1.0f, yw = 0.0f, pt = 0.0f, rl = 0.0f;
            int sh = g_ch[ch].shape;
            float asp = g_ch[ch].shapeAspect, ang = 0.0f;
            int dis = 0, pDes = 0;
            float lsc = 1.0f, tsc = 1.0f, pCrv = IS_VEST_CHANNEL(ch) ? 10.0f : 100.0f;
            int parsed = swscanf(eq + 1, L"%f,%f,%f,%d,%f,%f,%f,%f,%d,%d,%d,%d,%f,%f,%d,%f,%f,%d,%f",
                                 &u, &s, &f, &sm, &sc, &yw, &pt, &rl, &cr, &cg, &cb, &sh, &asp, &ang, &dis, &lsc, &tsc, &pDes, &pCrv);
            if (parsed >= 11) {
                ResolvedPhysicalModule phys;
                memset(&phys, 0, sizeof(phys));
                phys.upCm             = u;
                phys.sideCm           = s;
                phys.fwdCm            = f;
                phys.shellModel       = sm;
                phys.shellScale       = sc;
                phys.shellLengthScale = (parsed >= 16) ? lsc : 1.00f;
                phys.shellThickScale  = (parsed >= 17) ? tsc : 1.00f;
                phys.patchDesign      = (parsed >= 18) ? clampi(pDes, 0, get_patch_count() - 1) : 0;
                phys.patchCurvePct    = (parsed >= 19) ? clampf(pCrv, -50.0f, 150.0f) : (IS_VEST_CHANNEL(ch) ? 10.0f : 100.0f);
                phys.shellYawDeg      = yw;
                phys.shellPitchDeg    = pt;
                phys.shellRollDeg     = rl;
                phys.shellColorR      = cr;
                phys.shellColorG      = cg;
                phys.shellColorB      = cb;
                if (parsed >= 14) {
                    phys.shape         = sh;
                    phys.shapeAspect   = asp;
                    phys.shapeAngleDeg = ang;
                } else {
                    phys.shape         = g_ch[ch].shape;
                    phys.shapeAspect   = g_ch[ch].shapeAspect;
                    phys.shapeAngleDeg = 0.0f;
                    get_default_shell_light_shape(sm, &phys.shape, &phys.shapeAspect);
                }
                phys.skinHasShell  = true;
                phys.skinDisabled  = (parsed >= 15 && dis != 0);
                set_skin_shell_override(ch, keyUtf8, &phys);
            } else if (parsed >= 3) {
                set_model_override(ch, keyUtf8, u, s, f);
            }
        }
        p += wcslen(p) + 1;
    }
}

static void save_channel_struct_ini(const StrobeChannel* c, const wchar_t* sec) {
    write_ini_int(sec, L"enabled",            c->enabled ? 1 : 0);
    write_ini_int(sec, L"cond_mode",          c->condMode);
    write_ini_int(sec, L"shape",              c->shape);
    write_ini_int(sec, L"shape_aspect_x100",  (int)lroundf(c->shapeAspect * 100.0f));
    write_ini_int(sec, L"shape_angle_x10",    (int)lroundf(c->shapeAngleDeg * 10.0f));
    write_ini_int(sec, L"pattern",            c->pattern);
    write_ini_int(sec, L"sync_mode",          c->syncMode);
    write_ini_int(sec, L"freq_hz_x100",       (int)lroundf(c->freqHz * 100.0f));
    write_ini_int(sec, L"duty_pct",           (int)lroundf(c->dutyPct));
    write_ini_int(sec, L"afterglow_pct",      (int)lroundf(c->afterglowPct));
    write_ini_int(sec, L"up_cm_x10",          (int)lroundf(c->offsetUpCm * 10.0f));
    write_ini_int(sec, L"side_cm_x10",        (int)lroundf(c->offsetSideCm * 10.0f));
    write_ini_int(sec, L"fwd_cm_x10",         (int)lroundf(c->offsetFwdCm * 10.0f));
    write_ini_int(sec, L"color_r",            c->colorR);
    write_ini_int(sec, L"color_g",            c->colorG);
    write_ini_int(sec, L"color_b",            c->colorB);
    write_ini_int(sec, L"core_intensity_pct", (int)lroundf(c->coreIntensityPct));
    write_ini_int(sec, L"glow_intensity_pct", (int)lroundf(c->glowIntensityPct));
    write_ini_int(sec, L"flare_intensity_pct",(int)lroundf(c->flareIntensityPct));
    write_ini_int(sec, L"core_size_x100",     (int)lroundf(c->coreSize * 100.0f));
    write_ini_int(sec, L"glow_size_x100",     (int)lroundf(c->glowSize * 100.0f));
    write_ini_int(sec, L"master_bright_pct",  (int)lroundf(c->masterBrightPct));
    write_ini_int(sec, L"shell_model",        c->shellModel);
    write_ini_int(sec, L"shell_scale_x100",   (int)lroundf(c->shellScale * 100.0f));
    write_ini_int(sec, L"shell_len_x100",     (int)lroundf(((c->shellLengthScale > 0.05f) ? c->shellLengthScale : 1.0f) * 100.0f));
    write_ini_int(sec, L"shell_thick_x100",   (int)lroundf(((c->shellThickScale  > 0.05f) ? c->shellThickScale  : 1.0f) * 100.0f));
    write_ini_int(sec, L"shell_yaw_x10",      (int)lroundf(c->shellYawDeg * 10.0f));
    write_ini_int(sec, L"shell_pitch_x10",    (int)lroundf(c->shellPitchDeg * 10.0f));
    write_ini_int(sec, L"shell_roll_x10",     (int)lroundf(c->shellRollDeg * 10.0f));
    write_ini_int(sec, L"shell_color_r",      c->shellColorR);
    write_ini_int(sec, L"shell_color_g",      c->shellColorG);
    write_ini_int(sec, L"shell_color_b",      c->shellColorB);
    write_ini_int(sec, L"patch_design",       c->patchDesign);
    write_ini_int(sec, L"patch_curve_pct",    (int)lroundf(c->patchCurvePct));
    {
        wchar_t wPid[96];
        MultiByteToWideChar(CP_UTF8, 0, get_patch_id(c->patchDesign), -1, wPid, 96);
        WritePrivateProfileStringW(sec, L"patch_name", wPid, g_iniPath);
    }
}

static void load_channel_struct_ini(StrobeChannel* c, const wchar_t* sec) {
    c->enabled           = GetPrivateProfileIntW(sec, L"enabled",            c->enabled ? 1 : 0, g_iniPath) != 0;
    c->condMode          = clampi((int)GetPrivateProfileIntW(sec, L"cond_mode", c->condMode, g_iniPath), 0, COND_COUNT - 1);
    c->shape             = clampi((int)GetPrivateProfileIntW(sec, L"shape", c->shape, g_iniPath), 0, SHAPE_COUNT - 1);
    c->shapeAspect       = clampf((float)(int)GetPrivateProfileIntW(sec, L"shape_aspect_x100", (int)lroundf(c->shapeAspect * 100.0f), g_iniPath) / 100.0f, 1.0f, 4.5f);
    c->shapeAngleDeg     = clampf((float)(int)GetPrivateProfileIntW(sec, L"shape_angle_x10", (int)lroundf(c->shapeAngleDeg * 10.0f), g_iniPath) / 10.0f, -90.0f, 90.0f);
    c->pattern           = clampi((int)GetPrivateProfileIntW(sec, L"pattern", c->pattern, g_iniPath), 0, PATTERN_COUNT - 1);
    c->syncMode          = clampi((int)GetPrivateProfileIntW(sec, L"sync_mode", c->syncMode, g_iniPath), 0, SYNC_MODE_COUNT - 1);
    c->freqHz            = clampf((float)(int)GetPrivateProfileIntW(sec, L"freq_hz_x100", (int)lroundf(c->freqHz * 100.0f), g_iniPath) / 100.0f, 0.20f, 5.00f);
    c->dutyPct           = clampf((float)(int)GetPrivateProfileIntW(sec, L"duty_pct", (int)lroundf(c->dutyPct), g_iniPath), 5.0f, 80.0f);
    c->afterglowPct      = clampf((float)(int)GetPrivateProfileIntW(sec, L"afterglow_pct", (int)lroundf(c->afterglowPct), g_iniPath), 0.0f, 100.0f);
    c->offsetUpCm        = clampf((float)(int)GetPrivateProfileIntW(sec, L"up_cm_x10", (int)lroundf(c->offsetUpCm * 10.0f), g_iniPath) / 10.0f, -45.0f, 45.0f);
    c->offsetSideCm      = clampf((float)(int)GetPrivateProfileIntW(sec, L"side_cm_x10", (int)lroundf(c->offsetSideCm * 10.0f), g_iniPath) / 10.0f, -45.0f, 45.0f);
    c->offsetFwdCm       = clampf((float)(int)GetPrivateProfileIntW(sec, L"fwd_cm_x10", (int)lroundf(c->offsetFwdCm * 10.0f), g_iniPath) / 10.0f, -45.0f, 45.0f);
    c->colorR            = clampi((int)GetPrivateProfileIntW(sec, L"color_r", c->colorR, g_iniPath), 0, 255);
    c->colorG            = clampi((int)GetPrivateProfileIntW(sec, L"color_g", c->colorG, g_iniPath), 0, 255);
    c->colorB            = clampi((int)GetPrivateProfileIntW(sec, L"color_b", c->colorB, g_iniPath), 0, 255);
    c->coreIntensityPct  = clampf((float)(int)GetPrivateProfileIntW(sec, L"core_intensity_pct", (int)lroundf(c->coreIntensityPct), g_iniPath), 0.0f, 300.0f);
    c->glowIntensityPct  = clampf((float)(int)GetPrivateProfileIntW(sec, L"glow_intensity_pct", (int)lroundf(c->glowIntensityPct), g_iniPath), 0.0f, 300.0f);
    c->flareIntensityPct = clampf((float)(int)GetPrivateProfileIntW(sec, L"flare_intensity_pct", (int)lroundf(c->flareIntensityPct), g_iniPath), 0.0f, 250.0f);
    c->coreSize          = clampf((float)(int)GetPrivateProfileIntW(sec, L"core_size_x100", (int)lroundf(c->coreSize * 100.0f), g_iniPath) / 100.0f, 0.30f, 3.00f);
    c->glowSize          = clampf((float)(int)GetPrivateProfileIntW(sec, L"glow_size_x100", (int)lroundf(c->glowSize * 100.0f), g_iniPath) / 100.0f, 0.30f, 3.00f);
    c->masterBrightPct   = clampf((float)(int)GetPrivateProfileIntW(sec, L"master_bright_pct", (int)lroundf(c->masterBrightPct), g_iniPath), 10.0f, 250.0f);
    c->shellModel        = clampi((int)GetPrivateProfileIntW(sec, L"shell_model", c->shellModel, g_iniPath), 0, SHELL_COUNT - 1);
    c->shellScale        = clampf((float)(int)GetPrivateProfileIntW(sec, L"shell_scale_x100", (int)lroundf(c->shellScale * 100.0f), g_iniPath) / 100.0f, 0.40f, 2.50f);
    c->shellLengthScale  = clampf((float)(int)GetPrivateProfileIntW(sec, L"shell_len_x100", (int)lroundf(c->shellLengthScale * 100.0f), g_iniPath) / 100.0f, 0.35f, 2.50f);
    c->shellThickScale   = clampf((float)(int)GetPrivateProfileIntW(sec, L"shell_thick_x100", (int)lroundf(c->shellThickScale * 100.0f), g_iniPath) / 100.0f, 0.35f, 2.50f);
    c->shellYawDeg       = clampf((float)(int)GetPrivateProfileIntW(sec, L"shell_yaw_x10", (int)lroundf(c->shellYawDeg * 10.0f), g_iniPath) / 10.0f, -180.0f, 180.0f);
    c->shellPitchDeg     = clampf((float)(int)GetPrivateProfileIntW(sec, L"shell_pitch_x10", (int)lroundf(c->shellPitchDeg * 10.0f), g_iniPath) / 10.0f, -180.0f, 180.0f);
    c->shellRollDeg      = clampf((float)(int)GetPrivateProfileIntW(sec, L"shell_roll_x10", (int)lroundf(c->shellRollDeg * 10.0f), g_iniPath) / 10.0f, -180.0f, 180.0f);
    c->shellColorR       = clampi((int)GetPrivateProfileIntW(sec, L"shell_color_r", c->shellColorR, g_iniPath), 0, 255);
    c->shellColorG       = clampi((int)GetPrivateProfileIntW(sec, L"shell_color_g", c->shellColorG, g_iniPath), 0, 255);
    c->shellColorB       = clampi((int)GetPrivateProfileIntW(sec, L"shell_color_b", c->shellColorB, g_iniPath), 0, 255);
    c->patchDesign       = clampi((int)GetPrivateProfileIntW(sec, L"patch_design",  c->patchDesign, g_iniPath), 0, get_patch_count() - 1);
    c->patchCurvePct     = clampf((float)(int)GetPrivateProfileIntW(sec, L"patch_curve_pct", (int)lroundf(c->patchCurvePct), g_iniPath), -50.0f, 150.0f);
    {
        wchar_t wPid[96];
        if (GetPrivateProfileStringW(sec, L"patch_name", L"", wPid, 96, g_iniPath) > 0) {
            char pid[96];
            WideCharToMultiByte(CP_UTF8, 0, wPid, -1, pid, (int)sizeof(pid), NULL, NULL);
            int found = ir_patch_find_by_id(&g_patchReg, pid);
            if (found >= 0) c->patchDesign = found;
        }
    }
}

static const wchar_t* const k_envIniSuffix[STROBE_ENV_COUNT] = {
    L"Day",
    L"NightNoNvg",
    L"NightNvg"
};

static void save_light_profile_ini(const StrobeLightProfile* lp, const wchar_t* sec) {
    write_ini_int(sec, L"enabled",             lp->enabled ? 1 : 0);
    write_ini_int(sec, L"pattern",             lp->pattern);
    write_ini_int(sec, L"sync_mode",           lp->syncMode);
    write_ini_int(sec, L"freq_hz_x100",        (int)lroundf(lp->freqHz * 100.0f));
    write_ini_int(sec, L"duty_pct",            (int)lroundf(lp->dutyPct));
    write_ini_int(sec, L"afterglow_pct",       (int)lroundf(lp->afterglowPct));
    write_ini_int(sec, L"color_r",             lp->colorR);
    write_ini_int(sec, L"color_g",             lp->colorG);
    write_ini_int(sec, L"color_b",             lp->colorB);
    write_ini_int(sec, L"core_intensity_pct",  (int)lroundf(lp->coreIntensityPct));
    write_ini_int(sec, L"glow_intensity_pct",  (int)lroundf(lp->glowIntensityPct));
    write_ini_int(sec, L"flare_intensity_pct", (int)lroundf(lp->flareIntensityPct));
    write_ini_int(sec, L"core_size_x100",      (int)lroundf(lp->coreSize * 100.0f));
    write_ini_int(sec, L"glow_size_x100",      (int)lroundf(lp->glowSize * 100.0f));
    write_ini_int(sec, L"master_bright_pct",   (int)lroundf(lp->masterBrightPct));
}

static void load_light_profile_ini(StrobeLightProfile* lp, const wchar_t* sec) {
    lp->enabled           = GetPrivateProfileIntW(sec, L"enabled", lp->enabled ? 1 : 0, g_iniPath) != 0;
    lp->pattern           = clampi((int)GetPrivateProfileIntW(sec, L"pattern", lp->pattern, g_iniPath), 0, PATTERN_COUNT - 1);
    lp->syncMode          = clampi((int)GetPrivateProfileIntW(sec, L"sync_mode", lp->syncMode, g_iniPath), 0, SYNC_MODE_COUNT - 1);
    lp->freqHz            = clampf((float)(int)GetPrivateProfileIntW(sec, L"freq_hz_x100", (int)lroundf(lp->freqHz * 100.0f), g_iniPath) / 100.0f, 0.20f, 5.00f);
    lp->dutyPct           = clampf((float)(int)GetPrivateProfileIntW(sec, L"duty_pct", (int)lroundf(lp->dutyPct), g_iniPath), 5.0f, 80.0f);
    lp->afterglowPct      = clampf((float)(int)GetPrivateProfileIntW(sec, L"afterglow_pct", (int)lroundf(lp->afterglowPct), g_iniPath), 0.0f, 100.0f);
    lp->colorR            = clampi((int)GetPrivateProfileIntW(sec, L"color_r", lp->colorR, g_iniPath), 0, 255);
    lp->colorG            = clampi((int)GetPrivateProfileIntW(sec, L"color_g", lp->colorG, g_iniPath), 0, 255);
    lp->colorB            = clampi((int)GetPrivateProfileIntW(sec, L"color_b", lp->colorB, g_iniPath), 0, 255);
    lp->coreIntensityPct  = clampf((float)(int)GetPrivateProfileIntW(sec, L"core_intensity_pct", (int)lroundf(lp->coreIntensityPct), g_iniPath), 0.0f, 300.0f);
    lp->glowIntensityPct  = clampf((float)(int)GetPrivateProfileIntW(sec, L"glow_intensity_pct", (int)lroundf(lp->glowIntensityPct), g_iniPath), 0.0f, 300.0f);
    lp->flareIntensityPct = clampf((float)(int)GetPrivateProfileIntW(sec, L"flare_intensity_pct", (int)lroundf(lp->flareIntensityPct), g_iniPath), 0.0f, 250.0f);
    lp->coreSize          = clampf((float)(int)GetPrivateProfileIntW(sec, L"core_size_x100", (int)lroundf(lp->coreSize * 100.0f), g_iniPath) / 100.0f, 0.30f, 3.00f);
    lp->glowSize          = clampf((float)(int)GetPrivateProfileIntW(sec, L"glow_size_x100", (int)lroundf(lp->glowSize * 100.0f), g_iniPath) / 100.0f, 0.30f, 3.00f);
    lp->masterBrightPct   = clampf((float)(int)GetPrivateProfileIntW(sec, L"master_bright_pct", (int)lroundf(lp->masterBrightPct), g_iniPath), 10.0f, 250.0f);
}

static bool unit_profile_has_any_override(const UnitProfile* up) {
    if (!up) return false;
    if (up->chMask != CH_ALL_MASK || up->visSlotPolicy >= 0) return true;
    for (int c = 0; c < CH_COUNT; ++c) {
        if (up->chCustom[c]) return true;
    }
    return false;
}

static void save_unit_profiles_ini(void) {
    static const wchar_t* const k_chSuffix[CH_COUNT] = { L"IR", L"Vis1", L"Vis2", L"Vest1", L"Vest2", L"Vest3" };
    WritePrivateProfileStringW(L"UnitProfiles", NULL, NULL, g_iniPath);

    int saved = 0;
    for (int i = 0; i < g_unitProfileCount; ++i) {
        const UnitProfile* up = &g_unitProfiles[i];
        if (!up->isPersistent || !unit_profile_has_any_override(up)) continue;

        wchar_t wKey[32], wName[96], wSec[128];
        swprintf(wKey, 32, L"u%d", saved);
        MultiByteToWideChar(CP_UTF8, 0, up->unitKey, -1, wName, 96);
        WritePrivateProfileStringW(L"UnitProfiles", wKey, wName, g_iniPath);

        swprintf(wSec, 128, L"Unit_%ls_Meta", wName);
        write_ini_int(wSec, L"ch_mask",    (int)up->chMask);
        write_ini_int(wSec, L"ch_mask_v2", 1);
        write_ini_int(wSec, L"vis_policy", up->visSlotPolicy);
        for (int c = 0; c < CH_COUNT; ++c) {
            wchar_t ck[16];
            swprintf(ck, 16, L"custom%d", c);
            write_ini_int(wSec, ck, up->chCustom[c] ? 1 : 0);
            swprintf(wSec, 128, L"Unit_%ls_%ls", wName, k_chSuffix[c]);
            if (up->chCustom[c]) {
                save_channel_struct_ini(&up->chCfg[c], wSec);
                if (c == CH_IR) {
                    for (int e = 0; e < STROBE_ENV_COUNT; ++e) {
                        wchar_t eSec[144];
                        swprintf(eSec, 144, L"Unit_%ls_IR_%ls", wName, k_envIniSuffix[e]);
                        save_light_profile_ini(&up->chCfg[CH_IR].envProf[e], eSec);
                    }
                }
            } else {
                WritePrivateProfileStringW(wSec, NULL, NULL, g_iniPath);
                if (c == CH_IR) {
                    for (int e = 0; e < STROBE_ENV_COUNT; ++e) {
                        wchar_t eSec[144];
                        swprintf(eSec, 144, L"Unit_%ls_IR_%ls", wName, k_envIniSuffix[e]);
                        WritePrivateProfileStringW(eSec, NULL, NULL, g_iniPath);
                    }
                }
            }
            swprintf(wSec, 128, L"Unit_%ls_Meta", wName);
        }
        ++saved;
    }
    write_ini_int(L"UnitProfiles", L"count", saved);
}

static void load_unit_profiles_ini(void) {
    static const wchar_t* const k_chSuffix[CH_COUNT] = { L"IR", L"Vis1", L"Vis2", L"Vest1", L"Vest2", L"Vest3" };
    g_unitProfileCount = 0;
    int count = clampi((int)GetPrivateProfileIntW(L"UnitProfiles", L"count", 0, g_iniPath), 0, MAX_UNIT_OVERRIDES);
    for (int i = 0; i < count; ++i) {
        wchar_t wKey[32], wName[96], wSec[128];
        swprintf(wKey, 32, L"u%d", i);
        if (GetPrivateProfileStringW(L"UnitProfiles", wKey, L"", wName, 96, g_iniPath) == 0) continue;

        char nameUtf8[64];
        WideCharToMultiByte(CP_UTF8, 0, wName, -1, nameUtf8, sizeof(nameUtf8), NULL, NULL);
        UnitProfile* up = get_or_create_unit_profile(nameUtf8, true);
        if (!up) break;

        swprintf(wSec, 128, L"Unit_%ls_Meta", wName);
        int hasV2 = (int)GetPrivateProfileIntW(wSec, L"ch_mask_v2", 0, g_iniPath);
        int rawMask = clampi((int)GetPrivateProfileIntW(wSec, L"ch_mask", (int)CH_ALL_MASK, g_iniPath), 0, (int)CH_ALL_MASK);
        if (!hasV2) rawMask |= (int)(CH_ALL_MASK & ~0x07u); /* Upgrade legacy 3-ch mask so new vest bits default enabled */
        up->chMask        = (uint8_t)rawMask;
        up->visSlotPolicy = clampi((int)GetPrivateProfileIntW(wSec, L"vis_policy", -1, g_iniPath), -1, VIS_POLICY_COUNT - 1);
        for (int c = 0; c < CH_COUNT; ++c) {
            wchar_t ck[16];
            swprintf(ck, 16, L"custom%d", c);
            up->chCustom[c] = GetPrivateProfileIntW(wSec, ck, 0, g_iniPath) != 0;
            up->chCfg[c]    = g_ch[c];
            if (up->chCustom[c]) {
                wchar_t cSec[128];
                swprintf(cSec, 128, L"Unit_%ls_%ls", wName, k_chSuffix[c]);
                load_channel_struct_ini(&up->chCfg[c], cSec);
                if (c == CH_IR) {
                    /* Seed Night NVG from unit's legacy IR section, then load all 3 env overrides */
                    StrobeLightProfile* nvg = &up->chCfg[CH_IR].envProf[STROBE_ENV_NIGHT_NVG];
                    copy_channel_to_light_profile(&up->chCfg[CH_IR], nvg);
                    nvg->enabled = (up->chCfg[CH_IR].condMode != COND_DAY_ONLY && up->chCfg[CH_IR].condMode != COND_SHELL_ONLY);
                    up->chCfg[CH_IR].envProf[STROBE_ENV_DAY].enabled =
                        (up->chCfg[CH_IR].condMode == COND_ALWAYS || up->chCfg[CH_IR].condMode == COND_DAY_ONLY);
                    up->chCfg[CH_IR].envProf[STROBE_ENV_NIGHT_NO_NVG].enabled =
                        (up->chCfg[CH_IR].condMode == COND_ALWAYS || up->chCfg[CH_IR].condMode == COND_NIGHT_ONLY);
                    for (int e = 0; e < STROBE_ENV_COUNT; ++e) {
                        wchar_t eSec[144];
                        swprintf(eSec, 144, L"Unit_%ls_IR_%ls", wName, k_envIniSuffix[e]);
                        load_light_profile_ini(&up->chCfg[CH_IR].envProf[e], eSec);
                    }
                    sync_ir_legacy_from_nvg(&up->chCfg[CH_IR]);
                }
            }
        }
    }
}

static void save_settings_ini(void) {
    if (g_iniPath[0] == L'\0') return;
    sync_ir_legacy_from_nvg(&g_ch[CH_IR]);
    const StrobeChannel* ir = &g_ch[CH_IR];

    /* Backwards-compatible IR & Shared sections */
    write_ini_int(L"General", L"enabled",             ir->enabled ? 1 : 0);
    write_ini_int(L"General", L"nvg_only",            (ir->condMode == COND_NIGHT_NVG) ? 1 : 0);
    write_ini_int(L"General", L"ir_cond_mode",        ir->condMode);
    write_ini_int(L"General", L"require_nvg_eqp",     g_optRequireNvgEqp ? 1 : 0);
    write_ini_int(L"General", L"friendly_only",       g_optFriendlyOnly ? 1 : 0);
    write_ini_int(L"General", L"require_helmet",      g_optRequireHelmet ? 1 : 0);
    write_ini_int(L"General", L"disable_on_dead",     (g_optDeadStrobeMode == 0) ? 1 : 0);
    write_ini_int(L"General", L"dead_strobe_mode",    g_optDeadStrobeMode);
    write_ini_int(L"General", L"hide_in_fow",         g_optHideInFow ? 1 : 0);
    write_ini_int(L"General", L"occlude_walls",       g_optOccludeWalls ? 1 : 0);
    write_ini_int(L"General", L"vis_start_on",        g_optVisStartOn ? 1 : 0);
    write_ini_int(L"General", L"auto_skip_builtin",   g_optAutoSkipBuiltIn ? 1 : 0);
    write_ini_int(L"General", L"vis_slot_policy",     g_optVisSlotPolicy);
    write_ini_int(L"General", L"key_global_toggle",   g_optKeyIrToggle);
    write_ini_int(L"General", L"key_vis_toggle",      g_optKeyVisToggle);
    write_ini_int(L"General", L"key_unit_toggle",     g_optKeyUnitIrToggle);
    write_ini_int(L"General", L"key_unit_vis_toggle", g_optKeyUnitVisToggle);
    write_ini_int(L"General", L"key_editor_toggle",   g_optKeyEditorToggle);

    write_ini_int(L"Strobe",  L"pattern",             ir->pattern);
    write_ini_int(L"Strobe",  L"sync_mode",           ir->syncMode);
    write_ini_int(L"Strobe",  L"shape",               ir->shape);
    write_ini_int(L"Strobe",  L"shape_aspect_x100",   (int)lroundf(ir->shapeAspect * 100.0f));
    write_ini_int(L"Strobe",  L"shape_angle_x10",     (int)lroundf(ir->shapeAngleDeg * 10.0f));
    write_ini_int(L"Strobe",  L"freq_hz_x100",        (int)lroundf(ir->freqHz * 100.0f));
    write_ini_int(L"Strobe",  L"duty_pct",            (int)lroundf(ir->dutyPct));
    write_ini_int(L"Strobe",  L"afterglow_pct",       (int)lroundf(ir->afterglowPct));

    write_ini_int(L"Offset",  L"up_cm_x10",           (int)lroundf(ir->offsetUpCm * 10.0f));
    write_ini_int(L"Offset",  L"side_cm_x10",         (int)lroundf(ir->offsetSideCm * 10.0f));
    write_ini_int(L"Offset",  L"fwd_cm_x10",          (int)lroundf(ir->offsetFwdCm * 10.0f));

    write_ini_int(L"Visuals", L"color_r",             ir->colorR);
    write_ini_int(L"Visuals", L"color_g",             ir->colorG);
    write_ini_int(L"Visuals", L"color_b",             ir->colorB);
    write_ini_int(L"Visuals", L"core_intensity_pct",  (int)lroundf(ir->coreIntensityPct));
    write_ini_int(L"Visuals", L"glow_intensity_pct",  (int)lroundf(ir->glowIntensityPct));
    write_ini_int(L"Visuals", L"flare_intensity_pct", (int)lroundf(ir->flareIntensityPct));
    write_ini_int(L"Visuals", L"core_size_x100",      (int)lroundf(ir->coreSize * 100.0f));
    write_ini_int(L"Visuals", L"glow_size_x100",      (int)lroundf(ir->glowSize * 100.0f));
    write_ini_int(L"Visuals", L"master_bright_pct",   (int)lroundf(ir->masterBrightPct));

    write_ini_int(L"Shell",   L"shell_model",         ir->shellModel);
    write_ini_int(L"Shell",   L"shell_scale_x100",    (int)lroundf(ir->shellScale * 100.0f));
    write_ini_int(L"Shell",   L"shell_len_x100",      (int)lroundf(((ir->shellLengthScale > 0.05f) ? ir->shellLengthScale : 1.0f) * 100.0f));
    write_ini_int(L"Shell",   L"shell_thick_x100",    (int)lroundf(((ir->shellThickScale  > 0.05f) ? ir->shellThickScale  : 1.0f) * 100.0f));
    write_ini_int(L"Shell",   L"shell_yaw_x10",       (int)lroundf(ir->shellYawDeg * 10.0f));
    write_ini_int(L"Shell",   L"shell_pitch_x10",     (int)lroundf(ir->shellPitchDeg * 10.0f));
    write_ini_int(L"Shell",   L"shell_roll_x10",      (int)lroundf(ir->shellRollDeg * 10.0f));
    write_ini_int(L"Shell",   L"shell_color_r",       ir->shellColorR);
    write_ini_int(L"Shell",   L"shell_color_g",       ir->shellColorG);
    write_ini_int(L"Shell",   L"shell_color_b",       ir->shellColorB);
    write_ini_int(L"Shell",   L"patch_design",        ir->patchDesign);
    write_ini_int(L"Shell",   L"patch_curve_pct",     (int)lroundf(ir->patchCurvePct));
    {
        wchar_t wPid[96];
        MultiByteToWideChar(CP_UTF8, 0, get_patch_id(ir->patchDesign), -1, wPid, 96);
        WritePrivateProfileStringW(L"Shell", L"patch_name", wPid, g_iniPath);
    }

    save_light_profile_ini(&ir->envProf[STROBE_ENV_DAY],          L"Strobe_Env_Day");
    save_light_profile_ini(&ir->envProf[STROBE_ENV_NIGHT_NO_NVG], L"Strobe_Env_NightNoNvg");
    save_light_profile_ini(&ir->envProf[STROBE_ENV_NIGHT_NVG],    L"Strobe_Env_NightNvg");

    save_channel_struct_ini(&g_ch[CH_VIS1],  L"Visible1");
    save_channel_struct_ini(&g_ch[CH_VIS2],  L"Visible2");
    save_channel_struct_ini(&g_ch[CH_VEST1], L"Vest1");
    save_channel_struct_ini(&g_ch[CH_VEST2], L"Vest2");
    save_channel_struct_ini(&g_ch[CH_VEST3], L"Vest3");

    save_model_overrides_section(CH_IR,    L"ModelOffsets");
    save_model_overrides_section(CH_VIS1,  L"ModelOffsets_Vis1");
    save_model_overrides_section(CH_VIS2,  L"ModelOffsets_Vis2");
    save_model_overrides_section(CH_VEST1, L"ModelOffsets_Vest1");
    save_model_overrides_section(CH_VEST2, L"ModelOffsets_Vest2");
    save_model_overrides_section(CH_VEST3, L"ModelOffsets_Vest3");

    save_unit_profiles_ini();
}

static void load_settings_ini(void) {
    for (int ch = 0; ch < CH_COUNT; ++ch) init_channel_defaults(ch);
    if (g_iniPath[0] == L'\0') return;

    StrobeChannel* ir = &g_ch[CH_IR];
    ir->enabled = GetPrivateProfileIntW(L"General", L"enabled", 1, g_iniPath) != 0;
    {
        int legacyNvg = (int)GetPrivateProfileIntW(L"General", L"nvg_only", 1, g_iniPath);
        int defCond   = legacyNvg ? COND_NIGHT_NVG : COND_ALWAYS;
        ir->condMode  = clampi((int)GetPrivateProfileIntW(L"General", L"ir_cond_mode", defCond, g_iniPath), 0, COND_COUNT - 1);
    }
    g_optRequireNvgEqp    = GetPrivateProfileIntW(L"General", L"require_nvg_eqp",     0, g_iniPath) != 0;
    g_optFriendlyOnly     = GetPrivateProfileIntW(L"General", L"friendly_only",       1, g_iniPath) != 0;
    g_optRequireHelmet    = GetPrivateProfileIntW(L"General", L"require_helmet",      1, g_iniPath) != 0;
    g_optDisableOnDead    = GetPrivateProfileIntW(L"General", L"disable_on_dead",     1, g_iniPath) != 0;
    {
        int defDead = g_optDisableOnDead ? 0 : 1;
        g_optDeadStrobeMode = (int)GetPrivateProfileIntW(L"General", L"dead_strobe_mode", defDead, g_iniPath);
        if (g_optDeadStrobeMode < 0 || g_optDeadStrobeMode >= DEAD_STROBE_MODE_COUNT) g_optDeadStrobeMode = 0;
        g_optDisableOnDead = (g_optDeadStrobeMode == 0);
    }
    g_optHideInFow        = GetPrivateProfileIntW(L"General", L"hide_in_fow",         1, g_iniPath) != 0;
    g_optOccludeWalls     = GetPrivateProfileIntW(L"General", L"occlude_walls",       0, g_iniPath) != 0;
    g_optVisStartOn       = GetPrivateProfileIntW(L"General", L"vis_start_on",        0, g_iniPath) != 0;
    g_optAutoSkipBuiltIn  = GetPrivateProfileIntW(L"General", L"auto_skip_builtin",   1, g_iniPath) != 0;
    g_missionVisOn        = g_optVisStartOn;
    g_optVisSlotPolicy    = clampi((int)GetPrivateProfileIntW(L"General", L"vis_slot_policy", VIS_POLICY_FORCE_2, g_iniPath), 0, VIS_POLICY_COUNT - 1);

    g_optKeyIrToggle      = clampi((int)GetPrivateProfileIntW(L"General", L"key_global_toggle",   'I', g_iniPath), 0, 254);
    g_optKeyVisToggle     = clampi((int)GetPrivateProfileIntW(L"General", L"key_vis_toggle",      'O', g_iniPath), 0, 254);
    g_optKeyUnitIrToggle  = clampi((int)GetPrivateProfileIntW(L"General", L"key_unit_toggle",      0,  g_iniPath), 0, 254);
    g_optKeyUnitVisToggle = clampi((int)GetPrivateProfileIntW(L"General", L"key_unit_vis_toggle",  0,        g_iniPath), 0, 254);
    g_optKeyEditorToggle  = clampi((int)GetPrivateProfileIntW(L"General", L"key_editor_toggle",    VK_OEM_4, g_iniPath), 0, 254);

    ir->pattern       = clampi((int)GetPrivateProfileIntW(L"Strobe", L"pattern", PATTERN_DOUBLE_PULSE, g_iniPath), 0, PATTERN_COUNT - 1);
    {
        int legacyRand = (int)GetPrivateProfileIntW(L"General", L"random_phase", 1, g_iniPath);
        int defSync    = (legacyRand == 0) ? SYNC_ALL_UNITS : SYNC_INDEPENDENT;
        ir->syncMode   = clampi((int)GetPrivateProfileIntW(L"Strobe", L"sync_mode", defSync, g_iniPath), 0, SYNC_MODE_COUNT - 1);
    }
    ir->shape         = clampi((int)GetPrivateProfileIntW(L"Strobe", L"shape", SHAPE_ROUND, g_iniPath), 0, SHAPE_COUNT - 1);
    ir->shapeAspect   = clampf((float)(int)GetPrivateProfileIntW(L"Strobe", L"shape_aspect_x100", 220, g_iniPath) / 100.0f, 1.0f, 4.5f);
    ir->shapeAngleDeg = clampf((float)(int)GetPrivateProfileIntW(L"Strobe", L"shape_angle_x10", 0, g_iniPath) / 10.0f, -90.0f, 90.0f);
    ir->freqHz        = clampf((float)(int)GetPrivateProfileIntW(L"Strobe", L"freq_hz_x100", 68, g_iniPath) / 100.0f, 0.20f, 5.00f);
    ir->dutyPct       = clampf((float)(int)GetPrivateProfileIntW(L"Strobe", L"duty_pct", 11, g_iniPath), 5.0f, 80.0f);
    ir->afterglowPct  = clampf((float)(int)GetPrivateProfileIntW(L"Strobe", L"afterglow_pct", 42, g_iniPath), 0.0f, 100.0f);

    ir->offsetUpCm    = clampf((float)(int)GetPrivateProfileIntW(L"Offset", L"up_cm_x10",   0, g_iniPath) / 10.0f, -35.0f, 35.0f);
    ir->offsetSideCm  = clampf((float)(int)GetPrivateProfileIntW(L"Offset", L"side_cm_x10", 0, g_iniPath) / 10.0f, -35.0f, 35.0f);
    ir->offsetFwdCm   = clampf((float)(int)GetPrivateProfileIntW(L"Offset", L"fwd_cm_x10",  0, g_iniPath) / 10.0f, -35.0f, 35.0f);

    ir->colorR            = clampi((int)GetPrivateProfileIntW(L"Visuals", L"color_r", 218, g_iniPath), 0, 255);
    ir->colorG            = clampi((int)GetPrivateProfileIntW(L"Visuals", L"color_g", 246, g_iniPath), 0, 255);
    ir->colorB            = clampi((int)GetPrivateProfileIntW(L"Visuals", L"color_b", 255, g_iniPath), 0, 255);
    ir->coreIntensityPct  = clampf((float)(int)GetPrivateProfileIntW(L"Visuals", L"core_intensity_pct",  175, g_iniPath), 0.0f, 300.0f);
    ir->glowIntensityPct  = clampf((float)(int)GetPrivateProfileIntW(L"Visuals", L"glow_intensity_pct",   88, g_iniPath), 0.0f, 300.0f);
    ir->flareIntensityPct = clampf((float)(int)GetPrivateProfileIntW(L"Visuals", L"flare_intensity_pct",  48, g_iniPath), 0.0f, 250.0f);
    ir->coreSize          = clampf((float)(int)GetPrivateProfileIntW(L"Visuals", L"core_size_x100",       72, g_iniPath) / 100.0f, 0.30f, 3.00f);
    ir->glowSize          = clampf((float)(int)GetPrivateProfileIntW(L"Visuals", L"glow_size_x100",       78, g_iniPath) / 100.0f, 0.30f, 3.00f);
    ir->masterBrightPct   = clampf((float)(int)GetPrivateProfileIntW(L"Visuals", L"master_bright_pct",    95, g_iniPath), 10.0f, 250.0f);

    ir->shellModel        = clampi((int)GetPrivateProfileIntW(L"Shell", L"shell_model",      ir->shellModel, g_iniPath), 0, SHELL_COUNT - 1);
    ir->shellScale        = clampf((float)(int)GetPrivateProfileIntW(L"Shell", L"shell_scale_x100", (int)lroundf(ir->shellScale * 100.0f), g_iniPath) / 100.0f, 0.40f, 2.50f);
    ir->shellLengthScale  = clampf((float)(int)GetPrivateProfileIntW(L"Shell", L"shell_len_x100",   100, g_iniPath) / 100.0f, 0.35f, 2.50f);
    ir->shellThickScale   = clampf((float)(int)GetPrivateProfileIntW(L"Shell", L"shell_thick_x100", 100, g_iniPath) / 100.0f, 0.35f, 2.50f);
    ir->shellYawDeg       = clampf((float)(int)GetPrivateProfileIntW(L"Shell", L"shell_yaw_x10",    (int)lroundf(ir->shellYawDeg * 10.0f), g_iniPath) / 10.0f, -180.0f, 180.0f);
    ir->shellPitchDeg     = clampf((float)(int)GetPrivateProfileIntW(L"Shell", L"shell_pitch_x10",  (int)lroundf(ir->shellPitchDeg * 10.0f), g_iniPath) / 10.0f, -180.0f, 180.0f);
    ir->shellRollDeg      = clampf((float)(int)GetPrivateProfileIntW(L"Shell", L"shell_roll_x10",   (int)lroundf(ir->shellRollDeg * 10.0f), g_iniPath) / 10.0f, -180.0f, 180.0f);
    ir->shellColorR       = clampi((int)GetPrivateProfileIntW(L"Shell", L"shell_color_r",    ir->shellColorR, g_iniPath), 0, 255);
    ir->shellColorG       = clampi((int)GetPrivateProfileIntW(L"Shell", L"shell_color_g",    ir->shellColorG, g_iniPath), 0, 255);
    ir->shellColorB       = clampi((int)GetPrivateProfileIntW(L"Shell", L"shell_color_b",    ir->shellColorB, g_iniPath), 0, 255);
    ir->patchDesign       = clampi((int)GetPrivateProfileIntW(L"Shell", L"patch_design",     ir->patchDesign, g_iniPath), 0, get_patch_count() - 1);
    ir->patchCurvePct     = clampf((float)(int)GetPrivateProfileIntW(L"Shell", L"patch_curve_pct", (int)lroundf(ir->patchCurvePct), g_iniPath), -50.0f, 150.0f);
    {
        wchar_t wPid[96];
        if (GetPrivateProfileStringW(L"Shell", L"patch_name", L"", wPid, 96, g_iniPath) > 0) {
            char pid[96];
            WideCharToMultiByte(CP_UTF8, 0, wPid, -1, pid, (int)sizeof(pid), NULL, NULL);
            int found = ir_patch_find_by_id(&g_patchReg, pid);
            if (found >= 0) ir->patchDesign = found;
        }
    }

    /* Seed 3-environment profiles from legacy [Strobe]/[Visuals]/ir_cond_mode, then load explicit sections */
    copy_channel_to_light_profile(ir, &ir->envProf[STROBE_ENV_NIGHT_NVG]);
    ir->envProf[STROBE_ENV_DAY].enabled          = (ir->condMode == COND_ALWAYS || ir->condMode == COND_DAY_ONLY);
    ir->envProf[STROBE_ENV_NIGHT_NO_NVG].enabled = (ir->condMode == COND_ALWAYS || ir->condMode == COND_NIGHT_ONLY);
    ir->envProf[STROBE_ENV_NIGHT_NVG].enabled    = (ir->condMode != COND_DAY_ONLY && ir->condMode != COND_SHELL_ONLY);
    load_light_profile_ini(&ir->envProf[STROBE_ENV_DAY],          L"Strobe_Env_Day");
    load_light_profile_ini(&ir->envProf[STROBE_ENV_NIGHT_NO_NVG], L"Strobe_Env_NightNoNvg");
    load_light_profile_ini(&ir->envProf[STROBE_ENV_NIGHT_NVG],    L"Strobe_Env_NightNvg");
    sync_ir_legacy_from_nvg(ir);

    load_channel_struct_ini(&g_ch[CH_VIS1],  L"Visible1");
    load_channel_struct_ini(&g_ch[CH_VIS2],  L"Visible2");
    load_channel_struct_ini(&g_ch[CH_VEST1], L"Vest1");
    load_channel_struct_ini(&g_ch[CH_VEST2], L"Vest2");
    load_channel_struct_ini(&g_ch[CH_VEST3], L"Vest3");

    seed_default_model_overrides();
    load_model_overrides_section(CH_IR,    L"ModelOffsets");
    load_model_overrides_section(CH_VIS1,  L"ModelOffsets_Vis1");
    load_model_overrides_section(CH_VIS2,  L"ModelOffsets_Vis2");
    load_model_overrides_section(CH_VEST1, L"ModelOffsets_Vest1");
    load_model_overrides_section(CH_VEST2, L"ModelOffsets_Vest2");
    load_model_overrides_section(CH_VEST3, L"ModelOffsets_Vest3");

    load_unit_profiles_ini();
}

static void reset_all_defaults(void) {
    for (int ch = 0; ch < CH_COUNT; ++ch) init_channel_defaults(ch);
    g_optRequireNvgEqp    = false;
    g_optFriendlyOnly     = true;
    g_optRequireHelmet    = true;
    g_optDisableOnDead    = true;
    g_optDeadStrobeMode   = 0;
    g_optHideInFow        = true;
    g_optOccludeWalls     = false;
    g_optVisStartOn       = false;
    g_optVisSlotPolicy    = VIS_POLICY_FORCE_2;
    g_optKeyIrToggle      = 'I';
    g_optKeyVisToggle     = 'O';
    g_optKeyUnitIrToggle  = 0;
    g_optKeyUnitVisToggle = 0;
    g_optKeyEditorToggle  = VK_OEM_4;
    g_missionIrOn         = true;
    g_missionVisOn        = false;
    g_unitProfileCount    = 0;
    seed_default_model_overrides();
    save_settings_ini();
}

/* =========================================================================
 * Live RAM .khm 3D Helmet & BV Skin Scanner (IR Crown + V-Lite 1/2 Presets)
 * ========================================================================= */

static bool name_is_explicit_accessory(const char* baseName) {
    static const char* const k_acc[] = {
        "strap", "chinstrap", "barboquejo", "nvg", "goggle", "glass", "lens", "lense",
        "eyepro", "sunglass", "gasmask", "mask", "balaclava", "beard", "hair", "gaiter",
        "headset", "comtac", "peltor", "earpro", "earpiece", "mic", "patch", "visor",
        "shroud", "mount", "g24", "l4g24", "bcgs", "watch", "scarf", "blindfold",
        "skullcrusher", "_acc", "pouches", "tabs"
    };
    for (size_t i = 0; i < sizeof(k_acc) / sizeof(k_acc[0]); ++i) {
        if (str_contains_ci(baseName, k_acc[i])) return true;
    }
    return false;
}

/* Accessories that can NEVER be a ballistic helmet shell even when prefixed with "helmet_"
 * (e.g. TF Toro helmet_headset_comtac2_esp.khm, helmet_goggle_up_felin_esp.khm, helmet_barboquejo_esp.khm). */
static bool name_is_unambiguous_accessory(const char* baseName) {
    static const char* const k_uacc[] = {
        "headset", "comtac", "peltor", "earpro", "earpiece", "goggle", "lens", "lense",
        "barboquejo", "chinstrap", "strap", "rail", "shroud", "camera", "mpls",
        "flag", "patch", "hinges", "glass"
    };
    for (size_t i = 0; i < sizeof(k_uacc) / sizeof(k_uacc[0]); ++i) {
        if (str_contains_ci(baseName, k_uacc[i])) return true;
    }
    return false;
}

static bool name_is_cover_overlay(const char* baseName) {
    return str_contains_ci(baseName, "scrim") ||
           str_contains_ci(baseName, "tape")  ||
           str_contains_ci(baseName, "cover");
}

static bool name_is_composite_excluded(const char* baseName) {
    static const char* const k_ex[] = {
        "strap", "chinstrap", "barboquejo", "nvg", "g24", "l4g24", "glow", "goggle",
        "glass", "lens", "lense", "eyepro", "sunglass", "gasmask", "mask", "balaclava",
        "beard", "hair", "gaiter", "face", "headset", "comtac", "peltor", "earpro",
        "earpiece", "mic", "visor", "shroud", "bcgs", "watch", "scarf", "blindfold",
        "skullcrusher", "beanie", "cap", "hat", "boonie", "beret", "chapiri",
        "bandana", "turban", "hijab", "hood", "shemagh", "santa"
    };
    for (size_t i = 0; i < sizeof(k_ex) / sizeof(k_ex[0]); ++i) {
        if (str_contains_ci(baseName, k_ex[i])) return true;
    }
    return false;
}

static bool name_is_soft_headgear(const char* baseName) {
    static const char* const k_soft[] = {
        "cap", "hat", "boonie", "beanie", "beret", "chapiri", "bandana", "turban",
        "hijab", "hood", "shemagh", "santa"
    };
    for (size_t i = 0; i < sizeof(k_soft) / sizeof(k_soft[0]); ++i) {
        if (str_contains_ci(baseName, k_soft[i])) return true;
    }
    return false;
}

static bool name_hints_helmet(const char* fileName) {
    static const char* const k_helm[] = {
        "helmet", "bv_helmets", "opscore", "ops_core", "fast_", "fths",
        "nghs", "airframe", "caiman", "mich", "ach_", "exfil", "mt_",
        "sf_", "xp_", "ballistic", "bump", "highcut"
    };
    for (size_t i = 0; i < sizeof(k_helm) / sizeof(k_helm[0]); ++i) {
        if (str_contains_ci(fileName, k_helm[i])) return true;
    }
    return false;
}

static bool helper_name_is_strobe(const char* hName) {
    if (!hName || !hName[0]) return false;
    return str_contains_ci(hName, "strobe") ||
           str_contains_ci(hName, "ir_light") ||
           str_contains_ci(hName, "irlight") ||
           str_contains_ci(hName, "helstar") ||
           str_contains_ci(hName, "ms2000") ||
           str_contains_ci(hName, "beacon");
}

static bool khm_ray_tri_hit(Vec3 orig, Vec3 dir, Vec3 a, Vec3 b, Vec3 c, float* outT, Vec3* outN) {
    Vec3 e1 = vec3_sub(b, a);
    Vec3 e2 = vec3_sub(c, a);
    Vec3 h  = vec3_cross(dir, e2);
    float det = vec3_dot(e1, h);
    if (fabsf(det) < 1e-8f) return false;
    float f = 1.0f / det;
    Vec3 s = vec3_sub(orig, a);
    float u = f * vec3_dot(s, h);
    if (u < -1e-4f || u > 1.0001f) return false;
    Vec3 q = vec3_cross(s, e1);
    float v = f * vec3_dot(dir, q);
    if (v < -1e-4f || u + v > 1.0001f) return false;
    float t = f * vec3_dot(e2, q);
    if (t <= 1e-4f) return false;
    Vec3 n = vec3_norm(vec3_cross(e1, e2));
    if (vec3_dot(n, dir) < 0.0f) n = vec3_scale(n, -1.0f);
    *outT = t;
    *outN = n;
    return true;
}

static void sort_floats_small(float* arr, int n) {
    for (int i = 1; i < n; ++i) {
        float key = arr[i];
        int j = i - 1;
        while (j >= 0 && arr[j] > key) {
            arr[j + 1] = arr[j];
            --j;
        }
        arr[j + 1] = key;
    }
}

typedef struct KhmMeshView {
    const Vec3*     verts;
    int32_t         numVerts;
    const uint16_t* indices;
    int32_t         numIndices;
    Vec3            bmin;
    Vec3            bmax;
} KhmMeshView;

static bool khm_raycast_outer_multi(const KhmMeshView* meshes, int meshCount,
                                    Vec3 orig, Vec3 dir, float tMin, float tMax,
                                    Vec3* outP, Vec3* outN, float* outT) {
    float bestT = -1.0f;
    Vec3  bestN = dir;
    for (int mi = 0; mi < meshCount; ++mi) {
        const KhmMeshView* m = &meshes[mi];
        if (!m->verts || !m->indices || m->numVerts <= 0 || m->numIndices < 3) continue;
        for (int32_t i = 0; i + 2 < m->numIndices; i += 3) {
            uint16_t i0 = m->indices[i];
            uint16_t i1 = m->indices[i + 1];
            uint16_t i2 = m->indices[i + 2];
            if ((int32_t)i0 >= m->numVerts || (int32_t)i1 >= m->numVerts || (int32_t)i2 >= m->numVerts) continue;
            float t; Vec3 n;
            if (khm_ray_tri_hit(orig, dir, m->verts[i0], m->verts[i1], m->verts[i2], &t, &n)) {
                if (t >= tMin && t <= tMax && t > bestT) {
                    bestT = t;
                    bestN = n;
                }
            }
        }
    }
    if (bestT < 0.0f) return false;
    *outP = vec3_add(orig, vec3_scale(dir, bestT));
    if (outN) *outN = bestN;
    *outT = bestT;
    return true;
}

typedef struct VliteCandidate {
    bool  valid;
    Vec3  pos;
    Vec3  norm;
    Vec3  tang;
    float score;
} VliteCandidate;

static VliteCandidate eval_vlite_candidate(const KhmMeshView* meshes, int meshCount,
                                           Vec3 C, float domeR, float sgn,
                                           float elevDeg, float azDeg, float diagDeg,
                                           float idealElev, float idealAz) {
    VliteCandidate r;
    memset(&r, 0, sizeof(r));
    r.score = 1e9f;

    float el = elevDeg * (PI_F / 180.0f);
    float az = azDeg   * (PI_F / 180.0f);
    float ce = cosf(el), se = sinf(el);
    Vec3 bd   = vec3_norm((Vec3){ se, sgn * ce * sinf(az), ce * cosf(az) });
    Vec3 upT  = vec3_norm((Vec3){ ce, -sgn * se * sinf(az), -se * cosf(az) });
    Vec3 fwdT = vec3_norm((Vec3){ 0.0f, sgn * cosf(az), -sinf(az) });

    /* diagDeg = tilt angle measured from UP toward flank forward (FTHS Hydra right V-Lite ~20 deg) */
    float da = diagDeg * (PI_F / 180.0f);
    Vec3 diagT = vec3_norm(vec3_add(vec3_scale(upT, cosf(da)), vec3_scale(fwdT, sinf(da))));
    Vec3 perpT = vec3_norm(vec3_cross(bd, diagT));

    float sc = 0.84f * clampf(domeR / 0.125f, 0.78f, 1.15f);
    const float uOff[5] = { -0.048f, -0.024f, 0.0f, 0.024f, 0.048f };
    Vec3  pL[5];
    float tL[5];
    float tMaxRay = domeR * 1.65f;

    for (int k = 0; k < 5; ++k) {
        Vec3 dir = vec3_norm(vec3_add(bd, vec3_scale(diagT, (uOff[k] * sc) / domeR)));
        if (!khm_raycast_outer_multi(meshes, meshCount, C, dir, 0.05f, tMaxRay, &pL[k], NULL, &tL[k])) {
            return r;
        }
    }

    Vec3  pU, pD;
    float tU = 0.0f, tD = 0.0f;
    if (!khm_raycast_outer_multi(meshes, meshCount, C, vec3_norm(vec3_add(bd, vec3_scale(perpT,  (0.011f * sc) / domeR))), 0.05f, tMaxRay, &pU, NULL, &tU)) return r;
    if (!khm_raycast_outer_multi(meshes, meshCount, C, vec3_norm(vec3_add(bd, vec3_scale(perpT, -(0.011f * sc) / domeR))), 0.05f, tMaxRay, &pD, NULL, &tD)) return r;

    float maxStep = -1e9f, minStep = 1e9f;
    for (int k = 0; k < 5; ++k) {
        float st = tL[k] - domeR;
        if (st > maxStep) maxStep = st;
        if (st < minStep) minStep = st;
    }
    float maxJump = fabsf(tU - tD);
    for (int k = 0; k < 4; ++k) {
        float jp = fabsf(tL[k + 1] - tL[k]);
        if (jp > maxJump) maxJump = jp;
    }
    float maxSpike = fabsf(tL[2] - 0.5f * (tU + tD));
    for (int k = 1; k <= 3; ++k) {
        float sp = fabsf(tL[k] - 0.5f * (tL[k - 1] + tL[k + 1]));
        if (sp > maxSpike) maxSpike = sp;
    }

    /* Fit surface tangent & normal directly to actual helmet triangles */
    Vec3 tang = vec3_norm(vec3_add(vec3_scale(vec3_sub(pL[4], pL[0]), 0.65f),
                                   vec3_scale(vec3_sub(pL[3], pL[1]), 0.35f)));
    if (vec3_dot(tang, diagT) < 0.0f) tang = vec3_scale(tang, -1.0f);
    Vec3 perp = vec3_norm(vec3_sub(pU, pD));
    if (vec3_dot(perp, perpT) < 0.0f) perp = vec3_scale(perp, -1.0f);

    Vec3 smoothN = vec3_norm(vec3_cross(tang, perp));
    if (vec3_dot(smoothN, bd) < 0.0f) smoothN = vec3_scale(smoothN, -1.0f);
    if (fabsf(tU - tD) > 0.006f) {
        smoothN = vec3_norm(vec3_add(vec3_scale(smoothN, 0.45f), vec3_scale(bd, 0.55f)));
    }
    tang = vec3_norm(vec3_sub(tang, vec3_scale(smoothN, vec3_dot(tang, smoothN))));

    /* Seat curved V-Lite underside flush against all 5 longitudinal surface stations */
    float maxDelta = -1e9f, minDelta = 1e9f;
    for (int k = 0; k < 5; ++k) {
        float curveY = vlite_curve_y(uOff[k]) * sc;
        float hSurf  = vec3_dot(vec3_sub(pL[k], pL[2]), smoothN);
        float d      = hSurf - curveY;
        if (d > maxDelta) maxDelta = d;
        if (d < minDelta) minDelta = d;
    }
    float lift = clampf(maxDelta - 0.0006f, -0.0020f, 0.0065f);
    Vec3 origin = vec3_add(pL[2], vec3_scale(smoothN, lift));

    /* Measure residual gap/penetration at all 5 centerline stations + 4 outer V-Lite body corners */
    float maxAbsErr = 0.0f;
    float maxCornerBuried = 0.0f;
    for (int k = 0; k < 5; ++k) {
        float u      = uOff[k] * sc;
        float curveY = vlite_curve_y(uOff[k]) * sc;
        Vec3  vlPt   = vec3_add(origin, vec3_add(vec3_scale(tang, u), vec3_scale(smoothN, curveY)));
        Vec3  dv     = vec3_sub(vlPt, C);
        float rVl    = vec3_len(dv);
        Vec3  hPt;
        float th     = 0.0f;
        float gap    = 0.020f;
        if (khm_raycast_outer_multi(meshes, meshCount, C, vec3_norm(dv), 0.05f, domeR * 1.65f, &hPt, NULL, &th)) {
            gap = rVl - th;
        }
        if (fabsf(gap) > maxAbsErr) maxAbsErr = fabsf(gap);
    }
    const float cU[6] = { -0.024f, -0.024f, 0.0f, 0.0f, 0.024f, 0.024f };
    const float cW[6] = { -0.014f,  0.014f, -0.014f, 0.014f, -0.014f, 0.014f };
    Vec3 sidePerp = vec3_norm(vec3_cross(smoothN, tang));
    for (int k = 0; k < 6; ++k) {
        float u      = cU[k] * sc;
        float w      = cW[k] * sc;
        float curveY = vlite_curve_y(cU[k]) * sc;
        Vec3  vlPt   = vec3_add(origin, vec3_add(vec3_scale(tang, u),
                                vec3_add(vec3_scale(sidePerp, w), vec3_scale(smoothN, curveY))));
        Vec3  dv     = vec3_sub(vlPt, C);
        float rVl    = vec3_len(dv);
        Vec3  hPt;
        float th     = 0.0f;
        if (khm_raycast_outer_multi(meshes, meshCount, C, vec3_norm(dv), 0.05f, domeR * 1.65f, &hPt, NULL, &th)) {
            float buried = th - rVl;
            if (buried > maxCornerBuried) maxCornerBuried = buried;
        }
    }

    float cost = 0.0f;
    if (maxStep > 0.012f)   cost += (maxStep - 0.012f) * 3500.0f;
    if (minStep < -0.014f)  cost += (-0.014f - minStep) * 1500.0f;
    if (maxJump  > 0.0055f) cost += (maxJump  - 0.0055f) * 3000.0f;
    if (maxSpike > 0.0030f) cost += (maxSpike - 0.0030f) * 4500.0f;
    if (maxCornerBuried > 0.0065f) cost += (maxCornerBuried - 0.0065f) * 5500.0f;
    cost += maxAbsErr * 2800.0f;
    if (maxDelta - minDelta > 0.004f) cost += (maxDelta - minDelta - 0.004f) * 2000.0f;
    cost += fabsf(elevDeg - idealElev) * 0.45f + fabsf(azDeg - idealAz) * 0.35f;
    Vec3 botPt = vec3_sub(origin, vec3_scale(tang, 0.048f * sc));
    if (botPt.x < meshes[0].bmin.x - 0.008f) cost += 140.0f;

    r.valid = true;
    r.pos   = origin;
    r.norm  = smoothN;
    r.tang  = tang;
    r.score = cost;
    return r;
}

static bool solve_helmet_surface_multi(const KhmMeshView* meshes, int meshCount, bool hasHelper,
                                       float* outDomeR, bool* outBuiltIn,
                                       Vec3* outIrPos, Vec3* outIrNorm, Vec3* outIrTang,
                                       Vec3 outVisPos[2], Vec3 outVisNorm[2], Vec3 outVisTang[2],
                                       int* outAutoVisCount, bool* outObsR, bool* outObsL) {
    if (!meshes || meshCount <= 0) return false;
    const KhmMeshView* base = &meshes[0];
    if (!base->verts || !base->indices || base->numVerts <= 20 || base->numVerts >= 200000 ||
        base->numIndices < 30 || base->numIndices >= 600000) {
        return false;
    }

    /* 1. Robust dome center & radius from primary helmet shell (immune to crown strobes, rails & earpro).
     * Support off-origin Y-shifted modular helmets (e.g. Task Force Toro Y=-5.0m meshes paired with Y=+5.0m helpers). */
    float rawMidY = 0.5f * (base->bmin.y + base->bmax.y);
    float cy      = (fabsf(rawMidY) > 0.05f) ? rawMidY : 0.0f;

    float latCrownX = -1e9f;
    for (int32_t vi = 0; vi < base->numVerts; ++vi) {
        Vec3 v = base->verts[vi];
        float ay = fabsf(v.y - cy);
        if (ay >= 0.032f && ay <= 0.068f && v.z >= -0.048f && v.z <= 0.048f) {
            if (v.x > latCrownX) latCrownX = v.x;
        }
    }
    float estTop = (latCrownX > 0.16f) ? (latCrownX + 0.008f) : base->bmax.x;
    if (estTop > base->bmax.x) estTop = base->bmax.x;

    float zF = 1e9f, zB = -1e9f, yM = 0.0f;
    for (int32_t vi = 0; vi < base->numVerts; ++vi) {
        Vec3 v = base->verts[vi];
        if (v.x >= estTop - 0.052f && v.x <= estTop - 0.018f) {
            if (fabsf(v.y - cy) <= 0.035f) {
                if (v.z < zF && v.z > -0.15f) zF = v.z;
                if (v.z > zB && v.z <  0.15f) zB = v.z;
            }
            if (fabsf(v.z) <= 0.045f) {
                float ay = fabsf(v.y - cy);
                if (ay > yM && ay < 0.135f) yM = ay;
            }
        }
    }
    float cz         = (zF < zB) ? (0.5f * (zF + zB)) : 0.0f;
    float rFromChord = (yM > 0.060f) ? ((yM * yM + 0.035f * 0.035f) / (2.0f * 0.035f)) : 0.115f;
    float rEst       = clampf(rFromChord, 0.100f, 0.135f);
    Vec3  C          = { estTop - rEst, cy, cz };

    Vec3 probeDirs[8] = {
        vec3_norm((Vec3){ 0.86f, -0.38f, -0.34f }),
        vec3_norm((Vec3){ 0.86f,  0.38f, -0.34f }),
        vec3_norm((Vec3){ 0.86f, -0.38f,  0.34f }),
        vec3_norm((Vec3){ 0.86f,  0.38f,  0.34f }),
        vec3_norm((Vec3){ 0.78f, -0.62f,  0.00f }),
        vec3_norm((Vec3){ 0.78f,  0.62f,  0.00f }),
        vec3_norm((Vec3){ 0.92f, -0.28f,  0.28f }),
        vec3_norm((Vec3){ 0.92f,  0.28f,  0.28f })
    };
    float domeR = rEst;
    int   rc    = 0;
    for (int iter = 0; iter < 2; ++iter) {
        float rads[8];
        rc = 0;
        for (int i = 0; i < 8; ++i) {
            Vec3 hp; float ht;
            if (khm_raycast_outer_multi(base, 1, C, probeDirs[i], 0.05f, 0.20f, &hp, NULL, &ht)) {
                rads[rc++] = ht;
            }
        }
        if (rc < 3) return false;
        sort_floats_small(rads, rc);
        domeR = clampf(rads[rc / 2], 0.098f, 0.136f);

        if (iter == 0) {
            Vec3 pL, pR, pF, pB;
            float tL = 0.0f, tR = 0.0f, tF = 0.0f, tB = 0.0f;
            bool okL = khm_raycast_outer_multi(base, 1, C, vec3_norm((Vec3){ 0.94f,  0.34f,  0.0f  }), 0.05f, 0.20f, &pL, NULL, &tL);
            bool okR = khm_raycast_outer_multi(base, 1, C, vec3_norm((Vec3){ 0.94f, -0.34f,  0.0f  }), 0.05f, 0.20f, &pR, NULL, &tR);
            if (okL && okR) {
                C.x = (0.5f * (pL.x + pR.x) + domeR * (1.0f - 0.94f)) - domeR;
            }
            bool okF = khm_raycast_outer_multi(base, 1, C, vec3_norm((Vec3){ 0.74f,  0.0f,  -0.67f }), 0.05f, 0.20f, &pF, NULL, &tF);
            bool okB = khm_raycast_outer_multi(base, 1, C, vec3_norm((Vec3){ 0.74f,  0.0f,   0.67f }), 0.05f, 0.20f, &pB, NULL, &tB);
            if (okF && okB && fabsf(tF - tB) < 0.035f) {
                C.z = 0.5f * (pF.z + pB.z);
            }
        }
    }
    *outDomeR = domeR;

    /* 2. Centerline rear-crown arc scan across full composite (detects baked-in & attached crown strobes) */
    float bumpVals[9]  = {0};
    Vec3  bumpDir[9];
    bool  bumpValid[9] = {false};
    float maxBump      = 0.0f;

    const float latS = sinf(22.0f * (PI_F / 180.0f));
    const float latC = cosf(22.0f * (PI_F / 180.0f));
    for (int step = 0; step < 9; ++step) {
        float rad = ((float)step * 6.0f) * (PI_F / 180.0f);
        Vec3 dC = { cosf(rad), 0.0f, sinf(rad) };
        Vec3 dL = vec3_norm((Vec3){ dC.x * latC,  latS, dC.z * latC });
        Vec3 dR = vec3_norm((Vec3){ dC.x * latC, -latS, dC.z * latC });
        Vec3 hpC, hpL, hpR;
        float htC = 0.0f, htL = 0.0f, htR = 0.0f;
        if (khm_raycast_outer_multi(meshes, meshCount, C, dC, 0.05f, domeR * 1.55f, &hpC, NULL, &htC) &&
            khm_raycast_outer_multi(meshes, meshCount, C, dL, 0.05f, domeR * 1.45f, &hpL, NULL, &htL) &&
            khm_raycast_outer_multi(meshes, meshCount, C, dR, 0.05f, domeR * 1.45f, &hpR, NULL, &htR)) {
            float bump      = htC - 0.5f * (htL + htR);
            bumpVals[step]  = bump;
            bumpDir[step]   = dC;
            bumpValid[step] = true;
            if (bump > maxBump) maxBump = bump;
        }
    }

    bool solvedIr = false;
    if (!hasHelper && maxBump >= 0.012f) {
        *outBuiltIn  = true;
        float thresh = (maxBump * 0.72f > 0.010f) ? (maxBump * 0.72f) : 0.010f;
        Vec3  sumD   = {0, 0, 0};
        float wSum   = 0.0f;
        for (int step = 0; step < 9; ++step) {
            if (bumpValid[step] && bumpVals[step] >= thresh) {
                float w = bumpVals[step];
                sumD    = vec3_add(sumD, vec3_scale(bumpDir[step], w));
                wSum   += w;
            }
        }
        Vec3 ctrDir = (wSum > 1e-5f) ? vec3_norm(sumD) : (Vec3){ 0.945f, 0.0f, 0.327f };
        Vec3 hpB; float htB = 0.0f;
        if (khm_raycast_outer_multi(meshes, meshCount, C, ctrDir, 0.05f, domeR * 1.58f, &hpB, NULL, &htB)) {
            hpB.y      = cy;
            *outIrPos  = vec3_add(hpB, vec3_scale(ctrDir, 0.0025f));
            *outIrNorm = ctrDir;
            *outIrTang = vec3_norm((Vec3){ -ctrDir.z, 0.0f, ctrDir.x });
            solvedIr   = true;
        }
    } else if (!hasHelper) {
        *outBuiltIn = false;
        Vec3 irBaseDir = vec3_norm((Vec3){ 0.945f, 0.0f, 0.327f });
        Vec3 dFront    = vec3_norm(vec3_add(irBaseDir, (Vec3){ 0.0f, 0.0f, -0.024f / domeR }));
        Vec3 dBack     = vec3_norm(vec3_add(irBaseDir, (Vec3){ 0.0f, 0.0f,  0.024f / domeR }));
        Vec3 hp0, hpF, hpB;
        float ht0 = 0.0f, htF = 0.0f, htB = 0.0f;
        bool ok0 = khm_raycast_outer_multi(meshes, meshCount, C, irBaseDir, 0.05f, domeR * 1.45f, &hp0, NULL, &ht0);
        bool okF = khm_raycast_outer_multi(meshes, meshCount, C, dFront,    0.05f, domeR * 1.45f, &hpF, NULL, &htF);
        bool okB = khm_raycast_outer_multi(meshes, meshCount, C, dBack,     0.05f, domeR * 1.45f, &hpB, NULL, &htB);
        if (ok0) {
            hp0.y        = cy;
            Vec3 tang    = vec3_norm((Vec3){ -irBaseDir.z, 0.0f, irBaseDir.x });
            Vec3 smoothN = irBaseDir;
            if (okF && okB) {
                tang   = vec3_sub(hpB, hpF);
                tang.y = 0.0f;
                tang   = vec3_norm(tang);
                smoothN = vec3_norm((Vec3){ tang.z, 0.0f, -tang.x });
                if (smoothN.x < 0.0f) smoothN = vec3_scale(smoothN, -1.0f);
                if (tang.z    < 0.0f) tang    = vec3_scale(tang,    -1.0f);
            }
            *outIrPos  = vec3_sub(hp0, vec3_scale(smoothN, 0.0012f));
            *outIrNorm = smoothN;
            *outIrTang = tang;
            solvedIr   = true;
        }
    }

    /* 3. Surface-Conforming Décalcomanie (Exact Mirror-Symmetric) Lower-Rear V-Lite Solver:
     *    Modeled after the clean lower-rear right V-Lite on FTHS Hydra (elev~16, az~30-34, diag~18).
     *    Always keeps VIS1 on Right (Y<0) and VIS2 on Left (Y>0) — never swaps sides — and enforces
     *    exact Y=0 mirror symmetry (décalcomanie) while clearing asymmetric helmet bumps/pouches! */
    const float elevs[5]  = { 12.0f, 16.0f, 20.0f, 24.0f, 28.0f };
    const float azs[7]    = { 26.0f, 28.0f, 30.0f, 32.0f, 34.0f, 36.0f, 40.0f };
    const float idealElev = 16.0f;
    const float idealAz   = 30.0f;
    const float diagDeg   = 18.0f;

    VliteCandidate grid[2][35];
    for (int s = 0; s < 2; ++s) {
        float sgn = (s == 0) ? -1.0f : 1.0f;
        int idx   = 0;
        for (int ie = 0; ie < 5; ++ie) {
            for (int ia = 0; ia < 7; ++ia) {
                grid[s][idx++] = eval_vlite_candidate(meshes, meshCount, C, domeR, sgn,
                                                      elevs[ie], azs[ia], diagDeg, idealElev, idealAz);
            }
        }
    }

    /* Select the cleanest mirror-symmetric (elev, az) pair across both flanks */
    int   bestPair      = -1;
    float bestPairScore = 1e9f;
    for (int k = 0; k < 35; ++k) {
        if (grid[0][k].valid && grid[1][k].valid) {
            float rR = vec3_len(vec3_sub(grid[0][k].pos, C));
            float rL = vec3_len(vec3_sub(grid[1][k].pos, C));
            float asymPen = fabsf(rR - rL) * 1800.0f;
            float scPair = grid[0][k].score + grid[1][k].score + asymPen;
            if (scPair < bestPairScore) {
                bestPairScore = scPair;
                bestPair      = k;
            }
        }
    }

    VliteCandidate chosen[2];
    memset(chosen, 0, sizeof(chosen));
    chosen[0].score = 1e9f;
    chosen[1].score = 1e9f;

    if (bestPair >= 0) {
        /* Enforce exact Y=0 décalcomanie mirror symmetry!
         * Prefer Right flank (grid[0]) as reference unless Left flank is substantially cleaner,
         * then mirror across Y=0 and apply identical minimal outward normal lift if either flank
         * needs clearance so neither side clips into the helmet mesh. */
        const VliteCandidate* cR = &grid[0][bestPair];
        const VliteCandidate* cL = &grid[1][bestPair];
        Vec3 refPos, refNorm, refTang;
        if (cR->score <= cL->score + 12.0f) {
            refPos  = cR->pos;
            refNorm = cR->norm;
            refTang = cR->tang;
        } else {
            refPos  = (Vec3){ cL->pos.x,  2.0f * cy - cL->pos.y,  cL->pos.z  };
            refNorm = (Vec3){ cL->norm.x, -cL->norm.y, cL->norm.z };
            refTang = (Vec3){ cL->tang.x, -cL->tang.y, cL->tang.z };
        }
        float scV = 0.84f * clampf(domeR / 0.125f, 0.78f, 1.15f);
        const float uOffV[5] = { -0.048f, -0.024f, 0.0f, 0.024f, 0.048f };
        float maxBuried = 0.0f;
        for (int side = 0; side < 2; ++side) {
            float ys = (side == 0) ? 1.0f : -1.0f;
            Vec3 pS = { refPos.x,  (side == 0) ? refPos.y : (2.0f * cy - refPos.y), refPos.z  };
            Vec3 nS = { refNorm.x, refNorm.y * ys, refNorm.z };
            Vec3 tS = { refTang.x, refTang.y * ys, refTang.z };
            for (int k = 0; k < 5; ++k) {
                float u  = uOffV[k] * scV;
                float cv = vlite_curve_y(uOffV[k]) * scV;
                Vec3 vlPt = vec3_add(pS, vec3_add(vec3_scale(tS, u), vec3_scale(nS, cv)));
                Vec3 dv   = vec3_sub(vlPt, C);
                float rVl = vec3_len(dv);
                Vec3 hPt; float th = 0.0f;
                if (khm_raycast_outer_multi(meshes, meshCount, C, vec3_norm(dv), 0.05f, domeR * 1.65f, &hPt, NULL, &th)) {
                    float buried = th - rVl;
                    if (buried > maxBuried) maxBuried = buried;
                }
            }
        }
        float symLift = clampf(maxBuried, 0.0f, 0.0045f);
        if (symLift > 0.0002f) {
            refPos = vec3_add(refPos, vec3_scale(refNorm, symLift));
        }
        chosen[0].valid = true;
        chosen[0].pos   = refPos;
        chosen[0].norm  = refNorm;
        chosen[0].tang  = refTang;
        chosen[0].score = cR->score;

        chosen[1].valid = true;
        chosen[1].pos   = (Vec3){ refPos.x,  2.0f * cy - refPos.y,  refPos.z  };
        chosen[1].norm  = (Vec3){ refNorm.x, -refNorm.y, refNorm.z };
        chosen[1].tang  = (Vec3){ refTang.x, -refTang.y, refTang.z };
        chosen[1].score = cL->score;
    } else {
        for (int s = 0; s < 2; ++s) {
            int   bi = -1;
            float bs = 1e9f;
            for (int k = 0; k < 35; ++k) {
                if (grid[s][k].valid && grid[s][k].score < bs) {
                    bs = grid[s][k].score;
                    bi = k;
                }
            }
            if (bi >= 0) chosen[s] = grid[s][bi];
        }
        if (chosen[0].valid && !chosen[1].valid) {
            chosen[1]       = chosen[0];
            chosen[1].pos.y = 2.0f * cy - chosen[0].pos.y;
            chosen[1].norm.y= -chosen[0].norm.y;
            chosen[1].tang.y= -chosen[0].tang.y;
        } else if (chosen[1].valid && !chosen[0].valid) {
            chosen[0]       = chosen[1];
            chosen[0].pos.y = 2.0f * cy - chosen[1].pos.y;
            chosen[0].norm.y= -chosen[1].norm.y;
            chosen[0].tang.y= -chosen[1].tang.y;
        }
    }

    bool obsR = (!chosen[0].valid) || (chosen[0].score > 95.0f);
    bool obsL = (!chosen[1].valid) || (chosen[1].score > 95.0f);
    if (outObsR) *outObsR = obsR;
    if (outObsL) *outObsL = obsL;

    /* ALWAYS keep VIS1 = Right (Y<0) and VIS2 = Left (Y>0) — never swap channels! */
    if (chosen[0].valid && chosen[1].valid) {
        *outAutoVisCount = (!obsR && !obsL) ? 2 : 1;
        for (int s = 0; s < 2; ++s) {
            outVisPos[s]  = chosen[s].pos;
            outVisNorm[s] = chosen[s].norm;
            outVisTang[s] = chosen[s].tang;
        }
    } else {
        Vec3 dRear = vec3_norm((Vec3){ 0.35f, 0.0f, 0.936f });
        Vec3 hpR; float htR = 0.0f;
        *outAutoVisCount = 1;
        if (khm_raycast_outer_multi(meshes, meshCount, C, dRear, 0.05f, domeR * 1.48f, &hpR, NULL, &htR)) {
            hpR.y         = cy;
            outVisPos[0]  = vec3_sub(hpR, vec3_scale(dRear, 0.0005f));
            outVisTang[0] = (Vec3){ 0.0f, 1.0f, 0.0f };
            outVisNorm[0] = dRear;
        }
    }

    return solvedIr || chosen[0].valid || chosen[1].valid;
}

/* Exact inverse of DK2's standard Bip001 Head bind-pose matGlobal
 * (verified identical across vanilla enemy_1.khm and custom rigs like Russian SSO No body.khm):
 * maps body-space skinned helmet vertices (Y-up, +Z forward, head at Y~1.68..1.95m)
 * directly into Bip001 Head local space (+X up, +Y side, -Z forward). */
static Vec3 body_bind_to_head_local(Vec3 v) {
    float dy = v.y - 1.67772f;
    float dz = v.z + 0.02237f;
    Vec3 out;
    out.x =  0.99571f * dy + 0.09252f * dz;
    out.y =  v.x;
    out.z =  0.09252f * dy - 0.99571f * dz;
    return out;
}

static bool extract_khm_mesh_view(const char* fileName, uint32_t khmModelHash,
                                  bool transformBodyToHead, KhmMeshView* outView, Vec3** outOwnedVerts) {
    memset(outView, 0, sizeof(*outView));
    if (outOwnedVerts) *outOwnedVerts = NULL;
    if (!g_fnGetModel || !fileName || !fileName[0] || khmModelHash == 0u || g_offModelMesh < 0) return false;
    DK2_HashedString hs;
    hs.m_pString = fileName;
    hs.m_hash    = khmModelHash;
    hs._pad      = 0u;
    const uint8_t* modelDef = (const uint8_t*)g_fnGetModel(&hs);
    if (!modelDef) return false;
    const uint8_t* mesh = *(const uint8_t* const*)(modelDef + g_offModelMesh);
    if (!mesh) return false;

    int32_t         numVerts   = (g_offMeshNumVerts   >= 0) ? *(const int32_t*)(mesh + g_offMeshNumVerts) : 0;
    const Vec3*     verts      = (g_offMeshVerts      >= 0) ? *(const Vec3* const*)(mesh + g_offMeshVerts) : NULL;
    int32_t         numIndices = (g_offMeshNumIndices >= 0) ? *(const int32_t*)(mesh + g_offMeshNumIndices) : 0;
    const uint16_t* indices    = (g_offMeshIndices    >= 0) ? *(const uint16_t* const*)(mesh + g_offMeshIndices) : NULL;
    if (!verts || !indices || numVerts <= 0 || numVerts >= 200000 || numIndices < 3 || numIndices >= 600000) {
        return false;
    }

    const Vec3* useVerts = verts;
    if (transformBodyToHead) {
        Vec3* tmp = (Vec3*)malloc((size_t)numVerts * sizeof(Vec3));
        if (!tmp) return false;
        for (int32_t vi = 0; vi < numVerts; ++vi) {
            tmp[vi] = body_bind_to_head_local(verts[vi]);
        }
        useVerts = tmp;
        if (outOwnedVerts) *outOwnedVerts = tmp;
    }

    Vec3 bmin = useVerts[0], bmax = useVerts[0];
    for (int32_t vi = 1; vi < numVerts; ++vi) {
        Vec3 v = useVerts[vi];
        if (v.x < bmin.x) bmin.x = v.x;
        if (v.y < bmin.y) bmin.y = v.y;
        if (v.z < bmin.z) bmin.z = v.z;
        if (v.x > bmax.x) bmax.x = v.x;
        if (v.y > bmax.y) bmax.y = v.y;
        if (v.z > bmax.z) bmax.z = v.z;
    }
    outView->verts      = useVerts;
    outView->numVerts   = numVerts;
    outView->indices    = indices;
    outView->numIndices = numIndices;
    outView->bmin       = bmin;
    outView->bmax       = bmax;
    return true;
}

/* Transform DK2 body bind-pose vertex -> Bip001 Spine1 local space (verified from enemy_1.khm matGlobal):
 *   Bip001 Spine1 origin in body space = (0.0, 1.3147, -0.0444)
 *   +X_spine1 = Up (+0.9996*dy - 0.0295*dz), +Y_spine1 = Left (+dx), +Z_spine1 = Back (-0.0295*dy - 0.9996*dz) */
static Vec3 body_bind_to_spine1_local(Vec3 bv) {
    float dx = bv.x;
    float dy = bv.y - 1.3147f;
    float dz = bv.z + 0.0444f;
    Vec3 out;
    out.x =  0.9996f * dy - 0.0295f * dz;
    out.y =  dx;
    out.z = -0.0295f * dy - 0.9996f * dz;
    return out;
}

static bool extract_vest_mesh_view(const char* fileName, uint32_t khmModelHash,
                                   bool isSkinnedBodySpace, KhmMeshView* outView, Vec3** outOwnedVerts) {
    memset(outView, 0, sizeof(*outView));
    if (outOwnedVerts) *outOwnedVerts = NULL;
    if (!g_fnGetModel || !fileName || !fileName[0] || khmModelHash == 0u || g_offModelMesh < 0) return false;
    DK2_HashedString hs;
    hs.m_pString = fileName;
    hs.m_hash    = khmModelHash;
    hs._pad      = 0u;
    const uint8_t* modelDef = (const uint8_t*)g_fnGetModel(&hs);
    if (!modelDef) return false;
    const uint8_t* mesh = *(const uint8_t* const*)(modelDef + g_offModelMesh);
    if (!mesh) return false;

    int32_t         numVerts   = (g_offMeshNumVerts   >= 0) ? *(const int32_t*)(mesh + g_offMeshNumVerts) : 0;
    const Vec3*     verts      = (g_offMeshVerts      >= 0) ? *(const Vec3* const*)(mesh + g_offMeshVerts) : NULL;
    int32_t         numIndices = (g_offMeshNumIndices >= 0) ? *(const int32_t*)(mesh + g_offMeshNumIndices) : 0;
    const uint16_t* indices    = (g_offMeshIndices    >= 0) ? *(const uint16_t* const*)(mesh + g_offMeshIndices) : NULL;
    if (!verts || !indices || numVerts <= 0 || numVerts >= 200000 || numIndices < 3 || numIndices >= 600000) {
        return false;
    }

    const Vec3* useVerts = verts;
    if (isSkinnedBodySpace) {
        Vec3* tmp = (Vec3*)malloc((size_t)numVerts * sizeof(Vec3));
        if (!tmp) return false;
        for (int32_t vi = 0; vi < numVerts; ++vi) {
            tmp[vi] = body_bind_to_spine1_local(verts[vi]);
        }
        useVerts = tmp;
        if (outOwnedVerts) *outOwnedVerts = tmp;
    }

    Vec3 bmin = useVerts[0], bmax = useVerts[0];
    for (int32_t vi = 1; vi < numVerts; ++vi) {
        Vec3 v = useVerts[vi];
        if (v.x < bmin.x) bmin.x = v.x;
        if (v.y < bmin.y) bmin.y = v.y;
        if (v.z < bmin.z) bmin.z = v.z;
        if (v.x > bmax.x) bmax.x = v.x;
        if (v.y > bmax.y) bmax.y = v.y;
        if (v.z > bmax.z) bmax.z = v.z;
    }
    outView->verts      = useVerts;
    outView->numVerts   = numVerts;
    outView->indices    = indices;
    outView->numIndices = numIndices;
    outView->bmin       = bmin;
    outView->bmax       = bmax;
    return true;
}

/* Classify whether a skinned (attachNode < 0) mesh is a plate carrier / vest / armor attachment,
 * and score base carriers higher than overlay kits/pouches for clean Vest Skin Key naming! */
static bool is_skinned_vest_filename(const char* fileName) {
    if (!fileName || !fileName[0]) return false;
    if (str_contains_ci(fileName, "helmet") || str_contains_ci(fileName, "head") ||
        str_contains_ci(fileName, "hair")   || str_contains_ci(fileName, "face") ||
        str_contains_ci(fileName, "goggle") || str_contains_ci(fileName, "nvg") ||
        str_contains_ci(fileName, "glove")  || str_contains_ci(fileName, "pant") ||
        str_contains_ci(fileName, "boot")   || str_contains_ci(fileName, "shoe") ||
        str_contains_ci(fileName, "holster")|| str_contains_ci(fileName, "belt") ||
        str_contains_ci(fileName, "shirt")  || str_contains_ci(fileName, "watch") ||
        str_contains_ci(fileName, "weapon") || str_contains_ci(fileName, "rifle") ||
        str_contains_ci(fileName, "pistol") || str_contains_ci(fileName, "gun")) {
        return false;
    }
    return str_contains_ci(fileName, "vest")    || str_contains_ci(fileName, "armor") ||
           str_contains_ci(fileName, "carrier") || str_contains_ci(fileName, "plate") ||
           str_contains_ci(fileName, "lv119")   || str_contains_ci(fileName, "fcpc") ||
           str_contains_ci(fileName, "jpc")     || str_contains_ci(fileName, "avs") ||
           str_contains_ci(fileName, "cpc")     || str_contains_ci(fileName, "mbav") ||
           str_contains_ci(fileName, "mmac")    || str_contains_ci(fileName, "6094") ||
           str_contains_ci(fileName, "tv110")   || str_contains_ci(fileName, "a18") ||
           str_contains_ci(fileName, "511")     || str_contains_ci(fileName, "spsd") ||
           str_contains_ci(fileName, "strandhogg") || str_contains_ci(fileName, "chestrig") ||
           str_contains_ci(fileName, "backpanel")  || str_contains_ci(fileName, "pouches_rear") ||
           str_contains_ci(fileName, "panel_front");
}

static float score_vest_base_name(const char* fileName) {
    if (!fileName || !fileName[0]) return 0.0f;
    float sc = 10.0f;
    if (str_contains_ci(fileName, "_kit") || str_contains_ci(fileName, "_acc") ||
        str_contains_ci(fileName, "pouch") || str_contains_ci(fileName, "panel") ||
        str_contains_ci(fileName, "strap") || str_contains_ci(fileName, "mags") ||
        str_contains_ci(fileName, "tabs")  || str_contains_ci(fileName, "patch") ||
        str_contains_ci(fileName, "wire")  || str_contains_ci(fileName, "tool") ||
        str_contains_ci(fileName, "ptt")   || str_contains_ci(fileName, "prc") ||
        str_contains_ci(fileName, "flag")  || str_contains_ci(fileName, "pack") ||
        str_contains_ci(fileName, "sideplate")) {
        sc -= 6.0f;
    }
    if (str_contains_ci(fileName, "lv119") || str_contains_ci(fileName, "fcpc") ||
        str_contains_ci(fileName, "jpc")   || str_contains_ci(fileName, "avs") ||
        str_contains_ci(fileName, "cpc")   || str_contains_ci(fileName, "mbav") ||
        str_contains_ci(fileName, "mmac")  || str_contains_ci(fileName, "vest") ||
        str_contains_ci(fileName, "armor") || str_contains_ci(fileName, "a18") ||
        str_contains_ci(fileName, "tv110") || str_contains_ci(fileName, "511")) {
        sc += 5.0f;
    }
    return sc;
}

/* Raycast outermost back (+Z) or front (-Z) plate carrier surface across all composite vest meshes */
static bool vest_raycast_z_multi(const KhmMeshView* meshes, int meshCount,
                                 float qx, float qy, bool wantBack, float* outZ) {
    Vec3 orig = { qx, qy, 0.0f };
    Vec3 dir  = { 0.0f, 0.0f, wantBack ? 1.0f : -1.0f };
    Vec3 hitP = {0, 0, 0};
    Vec3 hitN = {0, 0, 0};
    float t = 0.0f;
    if (khm_raycast_outer_multi(meshes, meshCount, orig, dir, 0.045f, 0.34f, &hitP, &hitN, &t)) {
        *outZ = hitP.z;
        return true;
    }
    return false;
}

/* Automatically solve all 3 Plate Carrier slots (Back R GP/MOLLE, Back L MOLLE, Front Chest Velcro)
 * plus Back Center & Shoulder heights directly from the operator's real 3D composite vest meshes! */
static void solve_vest_surface_multi(const KhmMeshView* meshes, int meshCount, CompositeVestCacheEntry* out) {
    /* Defaults (clean fallback if an operator has open-back chest rig or missing back plate) */
    out->vestAnchor[0]  = (Vec3){ 0.080f, -0.060f,  0.175f }; /* Back R GP Pouch / MOLLE */
    out->vestAnchor[1]  = (Vec3){ 0.075f,  0.070f,  0.175f }; /* Back L Vertical MOLLE */
    out->vestAnchor[2]  = (Vec3){ 0.185f,  0.000f, -0.185f }; /* Front Upper Chest Velcro */
    out->vestNormal[0]  = (Vec3){ 0.00f,   0.00f,   1.00f  };
    out->vestNormal[1]  = (Vec3){ 0.00f,   0.00f,   1.00f  };
    out->vestNormal[2]  = (Vec3){ 0.00f,   0.00f,  -1.00f  }; /* Outward forward on chest! */
    out->vestTangent[0] = (Vec3){ 1.00f,   0.00f,   0.00f  };
    out->vestTangent[1] = (Vec3){ 1.00f,   0.00f,   0.00f  };
    out->vestTangent[2] = (Vec3){ 1.00f,   0.00f,   0.00f  }; /* Upright +X on chest! */
    out->backCtrZ       =  0.185f;
    out->shoulderUpX    =  0.340f;
    out->chestZ         = -0.185f;

    if (!meshes || meshCount <= 0) return;

    /* 1. Back Right GP Pouch / MOLLE (Vest #1): sample 3x3 patch footprint around (Up=+8.0cm, Side=-6.0cm) */
    {
        float bestZ = 0.0f;
        int hits = 0;
        static const float k_dx[3] = { -0.020f, 0.0f, 0.020f };
        static const float k_dy[3] = { -0.030f, 0.0f, 0.030f };
        for (int ix = 0; ix < 3; ++ix) {
            for (int iy = 0; iy < 3; ++iy) {
                float z = 0.0f;
                if (vest_raycast_z_multi(meshes, meshCount, 0.080f + k_dx[ix], -0.060f + k_dy[iy], true, &z)) {
                    if (hits == 0 || z > bestZ) bestZ = z;
                    ++hits;
                }
            }
        }
        if (hits > 0) {
            out->vestAnchor[0] = (Vec3){ 0.080f, -0.060f, bestZ + 0.002f };
        }
    }

    /* 2. Back Left Vertical MOLLE / Pouch (Vest #2): sample vertical glowstick footprint around (Up=+7.5cm, Side=+7.0cm) */
    {
        float bestZ = 0.0f;
        int hits = 0;
        static const float k_dx[3] = { -0.048f, 0.0f, 0.048f };
        static const float k_dy[3] = { -0.014f, 0.0f, 0.014f };
        for (int ix = 0; ix < 3; ++ix) {
            for (int iy = 0; iy < 3; ++iy) {
                float z = 0.0f;
                if (vest_raycast_z_multi(meshes, meshCount, 0.075f + k_dx[ix], 0.070f + k_dy[iy], true, &z)) {
                    if (hits == 0 || z > bestZ) bestZ = z;
                    ++hits;
                }
            }
        }
        if (hits > 0) {
            out->vestAnchor[1] = (Vec3){ 0.075f, 0.070f, bestZ + 0.002f };
        }
    }

    /* 3. Front Upper Chest Velcro Panel (Vest #3): sample 3x3 patch footprint around (Up=+18.5cm, Side=0.0cm) */
    {
        float bestZ = 0.0f;
        int hits = 0;
        static const float k_dx[3] = { -0.018f, 0.0f, 0.018f };
        static const float k_dy[3] = { -0.032f, 0.0f, 0.032f };
        for (int ix = 0; ix < 3; ++ix) {
            for (int iy = 0; iy < 3; ++iy) {
                float z = 0.0f;
                if (vest_raycast_z_multi(meshes, meshCount, 0.185f + k_dx[ix], k_dy[iy], false, &z)) {
                    if (hits == 0 || z < bestZ) bestZ = z;
                    ++hits;
                }
            }
        }
        if (hits > 0) {
            out->vestAnchor[2] = (Vec3){ 0.185f, 0.000f, bestZ - 0.002f };
            out->chestZ        = bestZ - 0.002f;
        }
    }

    /* 4. Upper Back Center & Shoulder Straps (for dynamic Live Editor Vest Spot Presets) */
    {
        float zCtr = 0.0f;
        if (vest_raycast_z_multi(meshes, meshCount, 0.185f, 0.0f, true, &zCtr)) {
            out->backCtrZ = zCtr + 0.002f;
        } else {
            out->backCtrZ = out->vestAnchor[0].z;
        }
        float maxShX = 0.0f;
        for (int mi = 0; mi < meshCount; ++mi) {
            const KhmMeshView* mv = &meshes[mi];
            for (int32_t vi = 0; vi < mv->numVerts; ++vi) {
                Vec3 v = mv->verts[vi];
                if (fabsf(v.y) >= 0.065f && fabsf(v.y) <= 0.155f && fabsf(v.z) <= 0.075f &&
                    v.x >= 0.220f && v.x <= 0.440f) {
                    if (v.x > maxShX) maxShX = v.x;
                }
            }
        }
        if (maxShX > 0.220f) out->shoulderUpX = maxShX + 0.002f;
    }
}

/* Probe one rear-lateral helmet flank (fallback when triangle indices are unavailable) */
static bool probe_vlite_flank(const Vec3* verts, int32_t numVerts, float peakX, float cy, float sign,
                              Vec3* outAnchor, Vec3* outTangent, Vec3* outNormal, bool* outObstructed) {
    float xLo = peakX - 0.072f;
    if (xLo < 0.170f) xLo = 0.170f;
    float xHi = peakX - 0.018f;

    /* 1. Detect protruding side-rail gear (flashlights, cameras, heavy ear-pro mounts) */
    int protrudeCnt = 0;
    float maxSideY  = 0.0f;
    for (int32_t vi = 0; vi < numVerts; ++vi) {
        Vec3 v = verts[vi];
        if (v.x >= (xLo - 0.020f) && v.x <= xHi && v.z >= 0.010f && v.z <= 0.115f) {
            float sy = (v.y - cy) * sign;
            if (sy > 0.110f) {
                ++protrudeCnt;
                if (sy > maxSideY) maxSideY = sy;
            }
        }
    }
    *outObstructed = (maxSideY > 0.116f && protrudeCnt >= 8);

    /* 2. Collect clean helmet shell vertices on the upper-rear flank velcro zone */
    const float ux = 0.30f;
    const float uy = sign * 0.67f;
    const float uz = 0.68f;

    float bestDot = -1e9f;
    int   candCnt = 0;
    float zMin = 0.032f, zMax = 0.128f, yMin = 0.045f, yMax = 0.112f;

    for (int pass = 0; pass < 2; ++pass) {
        bestDot = -1e9f;
        candCnt = 0;
        for (int32_t vi = 0; vi < numVerts; ++vi) {
            Vec3 v = verts[vi];
            float sy = (v.y - cy) * sign;
            if (v.x >= xLo && v.x <= xHi && v.z >= zMin && v.z <= zMax && sy >= yMin && sy <= yMax) {
                float d = v.x * ux + (v.y - cy) * uy + v.z * uz;
                if (d > bestDot) bestDot = d;
                ++candCnt;
            }
        }
        if (candCnt >= 3) break;
        /* Relax slightly for compact/sloped shells */
        zMin = 0.020f; zMax = 0.145f; yMin = 0.040f; yMax = 0.118f;
    }

    if (candCnt < 3 || bestDot < -1e8f) {
        return false;
    }

    double sx = 0.0, sy = 0.0, sz = 0.0;
    int surfCnt = 0;
    for (int32_t vi = 0; vi < numVerts; ++vi) {
        Vec3 v = verts[vi];
        float vy = (v.y - cy) * sign;
        if (v.x >= xLo && v.x <= xHi && v.z >= zMin && v.z <= zMax && vy >= yMin && vy <= yMax) {
            float d = v.x * ux + (v.y - cy) * uy + v.z * uz;
            if (d >= bestDot - 0.007f) {
                sx += (double)v.x;
                sy += (double)v.y;
                sz += (double)v.z;
                ++surfCnt;
            }
        }
    }
    if (surfCnt <= 0) return false;

    /* Snap directly onto outer flank surface with 5mm clearance */
    outAnchor->x = (float)(sx / (double)surfCnt) + ux * 0.005f;
    outAnchor->y = (float)(sy / (double)surfCnt) + uy * 0.005f;
    outAnchor->z = (float)(sz / (double)surfCnt) + uz * 0.005f;

    /* Reference-style ~50-deg diagonal tangent climbing UP (+X) & FORWARD (-Z) along rear ARC rail */
    outTangent->x =  0.74f;
    outTangent->y =  sign * 0.34f;
    outTangent->z = -0.58f;
    *outTangent   = vec3_norm(*outTangent);
    if (outNormal) {
        *outNormal = vec3_norm((Vec3){ ux, uy, uz });
    }
    return true;
}

static const KhmCacheEntry* scan_or_get_khm(const char* fileName, uint32_t khmModelHash, bool isSkinnedCandidate) {
    if (!fileName || !fileName[0]) return NULL;
    uint32_t fnHash = fnv1a_32_ci(fileName);

    for (int i = 0; i < g_khmCacheCount; ++i) {
        if (g_khmCache[i].hash == fnHash && _stricmp(g_khmCache[i].fileName, fileName) == 0) {
            return &g_khmCache[i];
        }
    }

    if (g_khmCacheCount >= MAX_KHM_CACHE) return NULL;
    KhmCacheEntry* e = &g_khmCache[g_khmCacheCount++];
    memset(e, 0, sizeof(*e));
    snprintf(e->fileName, sizeof(e->fileName), "%s", fileName);
    extract_basename_lower(fileName, e->baseName, sizeof(e->baseName));
    e->hash             = fnHash;
    e->kind             = KHM_UNKNOWN;
    e->isCoverLayer     = name_is_cover_overlay(e->baseName);
    e->hasBuiltInStrobe = false;
    e->domeRadius       = 0.115f;
    e->autoVisCount     = 1;
    e->irAnchorLocal    = (Vec3){ 0.240f,  0.000f, 0.030f };
    e->irTangentLocal   = vec3_norm((Vec3){ -0.22f, 0.00f, 0.97f });
    e->irNormalLocal    = vec3_norm((Vec3){ 0.97f, 0.00f, 0.22f });
    e->visAnchorLocal[0]= (Vec3){ 0.170f, -0.083f, 0.068f };
    e->visAnchorLocal[1]= (Vec3){ 0.170f,  0.083f, 0.068f };
    e->visTangentLocal[0]= vec3_norm((Vec3){ 0.74f, -0.34f, -0.58f });
    e->visTangentLocal[1]= vec3_norm((Vec3){ 0.74f,  0.34f, -0.58f });
    e->visNormalLocal[0]= vec3_norm((Vec3){ 0.34f, -0.69f, 0.64f });
    e->visNormalLocal[1]= vec3_norm((Vec3){ 0.34f,  0.69f, 0.64f });

    bool explicitAcc = name_is_explicit_accessory(e->baseName);
    bool unambigAcc  = name_is_unambiguous_accessory(e->baseName);
    bool softGear    = name_is_soft_headgear(e->baseName);
    bool hintsHelm   = name_hints_helmet(e->fileName);
    bool compExcl    = name_is_composite_excluded(e->baseName);

    if ((unambigAcc || (explicitAcc && !hintsHelm)) && !e->isCoverLayer) {
        e->kind               = KHM_ACCESSORY;
        e->includeInComposite = !compExcl && !isSkinnedCandidate;
        return e;
    }
    if (softGear) {
        e->kind               = KHM_SOFT_HEADGEAR;
        e->includeInComposite = false;
        return e;
    }

    /* Query loaded KHM::sModelDefinition directly from engine RAM via CModelLibrary::GetModel */
    const uint8_t* modelDef = NULL;
    if (g_fnGetModel && khmModelHash != 0u) {
        DK2_HashedString hs;
        hs.m_pString = fileName;
        hs.m_hash    = khmModelHash;
        hs._pad      = 0u;
        modelDef = (const uint8_t*)g_fnGetModel(&hs);
    }

    if (!modelDef || g_offModelMesh < 0) {
        if (!isSkinnedCandidate && hintsHelm && !explicitAcc) {
            e->kind         = KHM_HELMET_SHELL;
            e->crownMaxX    = 0.250f;
            e->shellScore   = 10.0f;
            e->autoVisCount = 2;
        }
        return e;
    }

    /* 1. Check named helpers for an explicit strobe/IR helper node */
    if (!isSkinnedCandidate &&
        g_offModelNumHelpers >= 0 && g_offModelHelpers >= 0 && g_szObjBase > 0 &&
        g_offObjBaseName >= 0 && g_offObjBaseMatG >= 0) {
        int32_t numHelpers = *(const int32_t*)(modelDef + g_offModelNumHelpers);
        const uint8_t* helpers = *(const uint8_t* const*)(modelDef + g_offModelHelpers);
        if (helpers && numHelpers > 0 && numHelpers <= 64) {
            for (int32_t hi = 0; hi < numHelpers; ++hi) {
                const uint8_t* hObj = helpers + (size_t)hi * g_szObjBase;
                const char* hName = (const char*)(hObj + g_offObjBaseName);
                if (helper_name_is_strobe(hName)) {
                    const float* mG = (const float*)(hObj + g_offObjBaseMatG);
                    Vec3 hp = { mG[3], mG[7], mG[11] };
                    if (isfinite(hp.x) && isfinite(hp.y) && isfinite(hp.z) &&
                        hp.x > 0.12f && hp.x < 0.40f) {
                        e->hasHelper     = true;
                        e->irAnchorLocal = hp;
                        break;
                    }
                }
            }
        }
    }

    /* 2. Inspect KHM::sObjectMesh geometry bounds & vertices */
    const uint8_t* mesh = *(const uint8_t* const*)(modelDef + g_offModelMesh);
    if (!mesh) return e;

    int32_t numVerts  = (g_offMeshNumVerts >= 0) ? *(const int32_t*)(mesh + g_offMeshNumVerts) : 0;
    const Vec3* rawVerts = (g_offMeshVerts >= 0) ? *(const Vec3* const*)(mesh + g_offMeshVerts) : NULL;
    Vec3 bmin = (g_offMeshMin >= 0) ? *(const Vec3*)(mesh + g_offMeshMin) : (Vec3){0, 0, 0};
    Vec3 bmax = (g_offMeshMax >= 0) ? *(const Vec3*)(mesh + g_offMeshMax) : (Vec3){0, 0, 0};

    const Vec3* verts = rawVerts;
    Vec3* ownedHeadVerts = NULL;

    if (isSkinnedCandidate) {
        /* Fast O(1) body-space head-zone filter: reject full bodies, vests, belts, pants, boots, gloves */
        if (rawVerts && numVerts > 0 && numVerts < 200000 &&
            bmin.y == 0.0f && bmax.y == 0.0f) {
            bmin = rawVerts[0];
            bmax = rawVerts[0];
            for (int32_t vi = 1; vi < numVerts; ++vi) {
                Vec3 v = rawVerts[vi];
                if (v.x < bmin.x) bmin.x = v.x;
                if (v.y < bmin.y) bmin.y = v.y;
                if (v.z < bmin.z) bmin.z = v.z;
                if (v.x > bmax.x) bmax.x = v.x;
                if (v.y > bmax.y) bmax.y = v.y;
                if (v.z > bmax.z) bmax.z = v.z;
            }
        }
        bool inBodyHeadZone =
            (bmin.y >= 1.50f && bmax.y >= 1.78f && bmax.y <= 2.25f) &&
            ((bmax.x - bmin.x) <= 0.45f) &&
            ((bmax.z - bmin.z) <= 0.45f);
        if (!inBodyHeadZone || !rawVerts || numVerts <= 0 || numVerts >= 200000) {
            e->kind               = KHM_ACCESSORY;
            e->includeInComposite = false;
            return e;
        }
        ownedHeadVerts = (Vec3*)malloc((size_t)numVerts * sizeof(Vec3));
        if (!ownedHeadVerts) {
            e->kind               = KHM_ACCESSORY;
            e->includeInComposite = false;
            return e;
        }
        for (int32_t vi = 0; vi < numVerts; ++vi) {
            ownedHeadVerts[vi] = body_bind_to_head_local(rawVerts[vi]);
        }
        verts = ownedHeadVerts;
        e->isSkinnedBodySpace = true;
    }

    if (verts && numVerts > 0 && numVerts < 200000) {
        bmin = verts[0];
        bmax = verts[0];
        for (int32_t vi = 1; vi < numVerts; ++vi) {
            Vec3 v = verts[vi];
            if (v.x < bmin.x) bmin.x = v.x;
            if (v.y < bmin.y) bmin.y = v.y;
            if (v.z < bmin.z) bmin.z = v.z;
            if (v.x > bmax.x) bmax.x = v.x;
            if (v.y > bmax.y) bmax.y = v.y;
            if (v.z > bmax.z) bmax.z = v.z;
        }
    }

    float widthY  = bmax.y - bmin.y;
    float depthZ  = bmax.z - bmin.z;
    float heightX = bmax.x - bmin.x;
    float rawMidY = 0.5f * (bmin.y + bmax.y);
    e->meshCenterY = (fabsf(rawMidY) > 0.05f) ? rawMidY : 0.0f;

    bool geomLooksLikeHelmet =
        (bmax.x >= 0.195f && bmax.x <= 0.42f) &&
        (widthY >= 0.155f && widthY <= 0.45f) &&
        (depthZ >= 0.175f && depthZ <= 0.50f) &&
        (heightX >= 0.10f) &&
        (bmax.z >= 0.055f);

    if (!geomLooksLikeHelmet) {
        /* Detect standalone head-attached strobe meshes by name (manta_strobe, usf_helmet_strobe, mt_gwot_strobe, IR.khm)
         * OR by pure 3D crown geometry (catches unnamed BV addon meshes like bonebreaker_acc, vanderbilt_acc2) */
        bool isNamedStrobe = helper_name_is_strobe(e->baseName) ||
                             str_contains_ci(e->baseName, "manta") ||
                             _stricmp(e->baseName, "ir.khm") == 0;
        bool isNonStrobeGear = str_contains_ci(e->baseName, "nvg") || str_contains_ci(e->baseName, "g24") ||
                               str_contains_ci(e->baseName, "shroud") || str_contains_ci(e->baseName, "visor") ||
                               str_contains_ci(e->baseName, "glass") || str_contains_ci(e->baseName, "goggle");
        float midY = 0.5f * (bmin.y + bmax.y);
        float midZ = 0.5f * (bmin.z + bmax.z);
        bool geomLooksLikeCrownStrobe =
            !isNonStrobeGear &&
            (bmax.x >= 0.235f && bmax.x <= 0.360f) &&
            (fabsf(midY - e->meshCenterY) <= 0.036f) &&
            (midZ >= -0.025f && midZ <= 0.140f) &&
            (widthY >= 0.020f && widthY <= 0.095f) &&
            (depthZ >= 0.028f && depthZ <= 0.135f) &&
            (heightX >= 0.008f && heightX <= 0.068f);

        if ((isNamedStrobe || geomLooksLikeCrownStrobe) &&
            verts && numVerts > 0 && numVerts < 200000 &&
            bmax.x >= (isNamedStrobe ? 0.10f : 0.16f) && bmax.x <= 0.42f) {
            e->kind               = KHM_SEPARATE_STROBE;
            e->includeInComposite = true;
            e->hasBuiltInStrobe   = true;
            e->crownMaxX          = bmax.x;
            e->irAnchorLocal      = (Vec3){ bmax.x + 0.002f, midY, midZ };
            e->irNormalLocal      = vec3_norm((Vec3){ 0.94f, 0.0f, 0.34f });
            e->irTangentLocal     = vec3_norm((Vec3){ -0.34f, 0.0f, 0.94f });
            free(ownedHeadVerts);
            return e;
        }
        e->kind               = softGear ? KHM_SOFT_HEADGEAR : KHM_ACCESSORY;
        e->includeInComposite = (!softGear && !compExcl);
        free(ownedHeadVerts);
        return e;
    }

    if ((explicitAcc || isSkinnedCandidate) && !hintsHelm && !e->isCoverLayer) {
        if (str_contains_ci(e->baseName, "hair") ||
            str_contains_ci(e->baseName, "head") ||
            str_contains_ci(e->baseName, "face") ||
            str_contains_ci(e->baseName, "balaclava") ||
            str_contains_ci(e->baseName, "mask") ||
            str_contains_ci(e->baseName, "strap")) {
            e->kind               = KHM_ACCESSORY;
            e->includeInComposite = false;
            free(ownedHeadVerts);
            return e;
        }
    }

    if (str_contains_ci(e->baseName, "_acc")) {
        /* Multi-mesh BV/Dron accessory overlays (battery packs, rails, lights) participate
         * in composite raycasting without ever overriding the primary helmet shell! */
        e->kind               = KHM_ACCESSORY;
        e->includeInComposite = !compExcl;
        e->crownMaxX          = bmax.x;
        free(ownedHeadVerts);
        return e;
    }

    e->kind               = KHM_HELMET_SHELL;
    e->includeInComposite = true;
    e->crownMaxX          = bmax.x;
    /* Primary helmet shell beats cover/scrim overlays for identity */
    e->shellScore = (hintsHelm ? 10.0f : 0.0f) - (e->isCoverLayer ? 6.0f : 0.0f) +
                    bmax.x * 10.0f + widthY + depthZ;

    /* 3. Precision Triangle-Mesh Surface Solver (surface-conforming dome, crown strobe & V-Lite fit) */
    int32_t         numIndices = (g_offMeshNumIndices >= 0) ? *(const int32_t*)(mesh + g_offMeshNumIndices) : 0;
    const uint16_t* indices    = (g_offMeshIndices >= 0) ? *(const uint16_t* const*)(mesh + g_offMeshIndices) : NULL;
    bool solvedByTriangles     = false;

    if (verts && indices && numVerts > 20 && numVerts < 200000 && numIndices >= 30 && numIndices < 600000) {
        KhmMeshView baseView;
        baseView.verts      = verts;
        baseView.numVerts   = numVerts;
        baseView.indices    = indices;
        baseView.numIndices = numIndices;
        baseView.bmin       = bmin;
        baseView.bmax       = bmax;

        solvedByTriangles = solve_helmet_surface_multi(
            &baseView, 1, e->hasHelper,
            &e->domeRadius, &e->hasBuiltInStrobe,
            &e->irAnchorLocal, &e->irNormalLocal, &e->irTangentLocal,
            e->visAnchorLocal, e->visNormalLocal, e->visTangentLocal,
            &e->autoVisCount, &e->flankObsR, &e->flankObsL);
    }

    /* Fallback vertex-only heuristic if mesh had no triangle indices */
    float peakX = bmax.x;
    float cy = e->meshCenterY;
    if (!solvedByTriangles && verts && numVerts > 0 && numVerts < 200000) {
        float pMax = -1e9f;
        for (int32_t vi = 0; vi < numVerts; ++vi) {
            Vec3 v = verts[vi];
            if (fabsf(v.y - cy) <= 0.042f && v.z >= -0.020f && v.z <= 0.115f && v.x >= 0.18f) {
                if (v.x > pMax) pMax = v.x;
            }
        }
        if (pMax > 0.18f) {
            peakX = pMax;
            if (!e->hasHelper) {
                double sy = 0.0, sz = 0.0;
                int cnt = 0;
                for (int32_t vi = 0; vi < numVerts; ++vi) {
                    Vec3 v = verts[vi];
                    if (fabsf(v.y - cy) <= 0.042f && v.z >= -0.020f && v.z <= 0.115f && v.x >= pMax - 0.007f) {
                        sy += (double)v.y;
                        sz += (double)v.z;
                        ++cnt;
                    }
                }
                if (cnt > 0) {
                    e->irAnchorLocal.x = pMax + 0.006f;
                    e->irAnchorLocal.y = (float)(sy / (double)cnt);
                    e->irAnchorLocal.z = (float)(sz / (double)cnt);
                }
            }
        } else if (!e->hasHelper) {
            e->irAnchorLocal.x = bmax.x + 0.006f;
            e->irAnchorLocal.y = 0.5f * (bmin.y + bmax.y);
            e->irAnchorLocal.z = 0.035f;
        }

        /* 4. Auto-detect Visible V-Lite rear-side flank anchors & per-helmet 1-vs-2 count */
        Vec3 vR = {0}, tR = {0}, nR = {0}, vL = {0}, tL = {0}, nL = {0};
        bool obsR = false, obsL = false;
        bool hasR = probe_vlite_flank(verts, numVerts, peakX, cy, -1.0f, &vR, &tR, &nR, &obsR);
        bool hasL = probe_vlite_flank(verts, numVerts, peakX, cy, +1.0f, &vL, &tL, &nL, &obsL);
        e->flankObsR = obsR;
        e->flankObsL = obsL;

        /* Rear-center upper shell fallback (clamped to Z <= 0.145m to ignore rear cables/antennas) */
        Vec3 vRear = { peakX - 0.040f, cy, clampf(bmax.z + 0.005f, 0.085f, 0.145f) };
        Vec3 tRear = { 0.0f, 1.0f, 0.0f };
        Vec3 nRear = vec3_norm((Vec3){ 0.35f, 0.0f, 0.93f });
        {
            float xLo = (peakX - 0.072f > 0.170f) ? (peakX - 0.072f) : 0.170f;
            float maxZ = -1e9f;
            for (int32_t vi = 0; vi < numVerts; ++vi) {
                Vec3 v = verts[vi];
                if (v.x >= xLo && v.x <= (peakX - 0.015f) && fabsf(v.y - cy) <= 0.035f &&
                    v.z >= 0.045f && v.z <= 0.142f) {
                    if (v.z > maxZ) maxZ = v.z;
                }
            }
            if (maxZ > 0.045f) {
                double rx = 0.0, ry = 0.0;
                int rcnt = 0;
                for (int32_t vi = 0; vi < numVerts; ++vi) {
                    Vec3 v = verts[vi];
                    if (v.x >= xLo && v.x <= (peakX - 0.015f) && fabsf(v.y - cy) <= 0.035f &&
                        v.z >= maxZ - 0.007f && v.z <= 0.142f) {
                        rx += (double)v.x;
                        ry += (double)v.y;
                        ++rcnt;
                    }
                }
                if (rcnt > 0) {
                    vRear.x = (float)(rx / (double)rcnt) + 0.003f;
                    vRear.y = (float)(ry / (double)rcnt);
                    vRear.z = maxZ + 0.006f;
                }
            }
        }

        if (hasR && hasL && !obsR && !obsL && fabsf(vL.y - vR.y) >= 0.110f) {
            /* Both flanks clean & symmetric -> Dual V-Lite preset (2 lights) */
            e->autoVisCount       = 2;
            e->visAnchorLocal[0]  = vR;
            e->visTangentLocal[0] = tR;
            e->visNormalLocal[0]  = nR;
            e->visAnchorLocal[1]  = vL;
            e->visTangentLocal[1] = tL;
            e->visNormalLocal[1]  = nL;
        } else if (hasR && !obsR) {
            /* Only -Y flank clear -> Single V-Lite preset on -Y flank */
            e->autoVisCount       = 1;
            e->visAnchorLocal[0]  = vR;
            e->visTangentLocal[0] = tR;
            e->visNormalLocal[0]  = nR;
            e->visAnchorLocal[1]  = hasL ? vL : vRear;
            e->visTangentLocal[1] = hasL ? tL : tRear;
            e->visNormalLocal[1]  = hasL ? nL : nRear;
        } else if (hasL && !obsL) {
            /* Only +Y flank clear -> Single V-Lite preset on +Y flank */
            e->autoVisCount       = 1;
            e->visAnchorLocal[0]  = vL;
            e->visTangentLocal[0] = tL;
            e->visNormalLocal[0]  = nL;
            e->visAnchorLocal[1]  = hasR ? vR : vRear;
            e->visTangentLocal[1] = hasR ? tR : tRear;
            e->visNormalLocal[1]  = hasR ? nR : nRear;
        } else {
            /* Both flanks occupied by side gear -> Single V-Lite cleanly on rear-center shell */
            e->autoVisCount       = 1;
            e->visAnchorLocal[0]  = vRear;
            e->visTangentLocal[0] = tRear;
            e->visNormalLocal[0]  = nRear;
            e->visAnchorLocal[1]  = hasL ? vL : vRear;
            e->visTangentLocal[1] = hasL ? tL : tRear;
            e->visNormalLocal[1]  = hasL ? nL : nRear;
        }
    }

    free(ownedHeadVerts);
    return e;
}

/* =========================================================================
 * OpenGL 3.3 Core Analytical Multi-Shape Additive Strobe Shader
 * ========================================================================= */

static void* load_gl_proc(const char* name) {
    void* p = (void*)wglGetProcAddress(name);
    if (!p || p == (void*)0x1 || p == (void*)0x2 || p == (void*)0x3 || p == (void*)-1) {
        HMODULE ogl = GetModuleHandleA("opengl32.dll");
        if (ogl) p = (void*)GetProcAddress(ogl, name);
    }
    return p;
}

static const char* const k_strobeVertSrc =
    "#version 140\n"
    "uniform mat4 uView;\n"
    "uniform mat4 uProj;\n"
    "uniform vec3 uWorldPos;\n"
    "uniform vec3 uCamRight;\n"
    "uniform vec3 uCamUp;\n"
    "uniform float uHalfSize;\n"
    "out vec2 vUV;\n"
    "void main() {\n"
    "    const vec2 corners[6] = vec2[6](\n"
    "        vec2(-1.0, -1.0), vec2( 1.0, -1.0), vec2( 1.0,  1.0),\n"
    "        vec2(-1.0, -1.0), vec2( 1.0,  1.0), vec2(-1.0,  1.0)\n"
    "    );\n"
    "    vec2 c = corners[gl_VertexID];\n"
    "    vUV = c;\n"
    "    vec3 wp = uWorldPos + (uCamRight * c.x + uCamUp * c.y) * uHalfSize;\n"
    "    gl_Position = (vec4(wp, 1.0) * uView) * uProj;\n"
    "}\n";

static const char* const k_strobeFragSrc =
    "#version 140\n"
    "in vec2 vUV;\n"
    "uniform vec3 uColor;\n"
    "uniform vec4 uParams0;\n" /* x=pulse, y=coreInt, z=glowInt, w=flareInt */
    "uniform vec4 uParams1;\n" /* x=coreRadius, y=masterBright, z=rotAngle, w=shapeId */
    "uniform vec4 uParams2;\n" /* x=shapeAspect, y=isVisible, z=0, w=0 */
    "out vec4 outColor;\n"
    "void main() {\n"
    "    float r = length(vUV);\n"
    "    if (r >= 1.0) discard;\n"
    "    float edgeFade = smoothstep(1.0, 0.68, r);\n"
    "    float pulse    = uParams0.x;\n"
    "    float coreInt  = uParams0.y;\n"
    "    float glowInt  = uParams0.z;\n"
    "    float flareInt = uParams0.w;\n"
    "    float coreRad  = max(uParams1.x, 0.015);\n"
    "    float master   = uParams1.y;\n"
    "    float rot      = uParams1.z;\n"
    "    int   shapeId  = int(uParams1.w + 0.5);\n"
    "    float aspect   = max(uParams2.x, 1.0);\n"
    "    float isVis    = uParams2.y;\n"
    "\n"
    "    /* Rotate UV into emitter-local axes aligned with helmet tangent */\n"
    "    float ca = cos(rot);\n"
    "    float sa = sin(rot);\n"
    "    vec2 p   = vec2(vUV.x * ca + vUV.y * sa, -vUV.x * sa + vUV.y * ca);\n"
    "\n"
    "    /* Compute shape SDF distance for core & soft halo */\n"
    "    float dCore = r;\n"
    "    float dHalo = r;\n"
    "    if (shapeId == 1) {\n"
    "        /* SHAPE_VLITE_BAR: capsule LED strip along local X */\n"
    "        float halfLen = min(coreRad * (aspect - 0.45), 0.36);\n"
    "        float dx = max(abs(p.x) - halfLen, 0.0);\n"
    "        dCore = length(vec2(dx, p.y * 1.25));\n"
    "        dHalo = length(vec2(max(abs(p.x) - halfLen * 0.72, 0.0), p.y));\n"
    "    } else if (shapeId == 2) {\n"
    "        /* SHAPE_VLITE_CURVED: curved silicone V-Lite arc */\n"
    "        float halfLen = min(coreRad * (aspect - 0.40), 0.36);\n"
    "        float cx = clamp(p.x, -halfLen, halfLen);\n"
    "        float curveY = (cx * cx) * 2.1 - (halfLen * halfLen) * 0.75;\n"
    "        dCore = length(vec2(p.x - cx, (p.y - curveY) * 1.25));\n"
    "        float hx = clamp(p.x, -halfLen * 0.75, halfLen * 0.75);\n"
    "        float hCurveY = (hx * hx) * 1.8 - (halfLen * halfLen) * 0.65;\n"
    "        dHalo = length(vec2(p.x - hx, p.y - hCurveY));\n"
    "    } else if (shapeId == 3) {\n"
    "        /* SHAPE_OVAL: smooth elliptical diffuser (side-view Hel-Star glow) */\n"
    "        float ex = max(aspect * 0.72, 1.0);\n"
    "        dCore = length(vec2(p.x / ex, p.y));\n"
    "        dHalo = length(vec2(p.x / (1.0 + (ex - 1.0) * 0.45), p.y));\n"
    "    } else if (shapeId == 4) {\n"
    "        /* SHAPE_DUAL_LED: twin side-by-side diodes */\n"
    "        float sep = min(coreRad * (aspect * 0.55), 0.24);\n"
    "        float d1  = length(vec2(p.x - sep, p.y));\n"
    "        float d2  = length(vec2(p.x + sep, p.y));\n"
    "        dCore = min(d1, d2) * 1.15;\n"
    "        dHalo = length(vec2(max(abs(p.x) - sep * 0.65, 0.0), p.y));\n"
    "    }\n"
    "\n"
    "    /* Layer 1: Intense LED emitter core */\n"
    "    float nr   = dCore / coreRad;\n"
    "    float core = exp(-nr * nr * 2.85) * coreInt;\n"
    "\n"
    "    /* Layer 2: Multi-band exponential bloom halo (wider, luminous NVG tube bloom in IR mode!) */\n"
    "    float haloInner = exp(-dHalo * mix(5.4, 6.0, isVis)) * mix(0.76, 0.62, isVis);\n"
    "    float haloOuter = exp(-dHalo * mix(2.1, 2.5, isVis)) * mix(0.26, 0.19, isVis);\n"
    "    float glow      = (haloInner + haloOuter) * glowInt;\n"
    "\n"
    "    /* Layer 3: Optical diffraction starburst / lens flare spikes */\n"
    "    float spH = exp(-abs(p.y) * 32.0) * exp(-abs(p.x) * 3.2);\n"
    "    float spV = exp(-abs(p.x) * 32.0) * exp(-abs(p.y) * 3.2);\n"
    "    vec2  p2  = vec2(p.x + p.y, p.y - p.x) * 0.70710678;\n"
    "    float spD = (exp(-abs(p2.y) * 44.0) * exp(-abs(p2.x) * 5.2) +\n"
    "                 exp(-abs(p2.x) * 44.0) * exp(-abs(p2.y) * 5.2)) * 0.42;\n"
    "    float flare = (spH + spV + spD) * flareInt * 0.65;\n"
    "\n"
    "    float energy = (core + glow + flare) * pulse * master * edgeFade;\n"
    "    if (energy <= 0.0005) discard;\n"
    "\n"
    "    /* Real-world NVG white-hot IR saturation (blinding pure white core & phosphor halo in IR mode) */\n"
    "    float hotScale  = mix(0.92, 0.56, isVis);\n"
    "    float hotCap    = mix(0.99, 0.88, isVis);\n"
    "    float irHaloHot = (1.0 - isVis) * clamp(glow * pulse * 0.75, 0.0, 0.78);\n"
    "    float hotMix    = clamp(max(core * pulse * hotScale, irHaloHot), 0.0, hotCap);\n"
    "    vec3  rgb       = mix(uColor, vec3(1.0, 1.0, 1.0), hotMix) * energy;\n"
    "    outColor = vec4(rgb, clamp(energy, 0.0, 1.0));\n"
    "}\n";

static bool init_gl_resources(void) {
    if (g_gl.ready) return true;
    if (g_gl.tried) return false;
    if (!wglGetCurrentContext()) return false;
    g_gl.tried = true;

    #define LOAD_GL(field, fnName) \
        g_gl.field = (PFN_##fnName)load_gl_proc(#fnName); \
        if (!g_gl.field) { if (g_api) g_api->Log("HelmetIR: missing GL proc %s", #fnName); return false; }

    LOAD_GL(CreateShader,          glCreateShader);
    LOAD_GL(ShaderSource,          glShaderSource);
    LOAD_GL(CompileShader,         glCompileShader);
    LOAD_GL(GetShaderiv,           glGetShaderiv);
    LOAD_GL(DeleteShader,          glDeleteShader);
    LOAD_GL(CreateProgram,         glCreateProgram);
    LOAD_GL(AttachShader,          glAttachShader);
    LOAD_GL(BindAttribLocation,    glBindAttribLocation);
    LOAD_GL(LinkProgram,           glLinkProgram);
    LOAD_GL(GetProgramiv,          glGetProgramiv);
    LOAD_GL(DeleteProgram,         glDeleteProgram);
    LOAD_GL(UseProgram,            glUseProgram);
    LOAD_GL(GetUniformLocation,    glGetUniformLocation);
    LOAD_GL(Uniform1f,             glUniform1f);
    LOAD_GL(Uniform3f,             glUniform3f);
    LOAD_GL(Uniform4f,             glUniform4f);
    LOAD_GL(UniformMatrix4fv,      glUniformMatrix4fv);
    LOAD_GL(GenVertexArrays,       glGenVertexArrays);
    LOAD_GL(BindVertexArray,       glBindVertexArray);
    LOAD_GL(GenBuffers,            glGenBuffers);
    LOAD_GL(BindBuffer,            glBindBuffer);
    LOAD_GL(BufferData,            glBufferData);
    LOAD_GL(EnableVertexAttribArray, glEnableVertexAttribArray);
    LOAD_GL(VertexAttribPointer,   glVertexAttribPointer);
    LOAD_GL(BlendFuncSeparate,     glBlendFuncSeparate);
    LOAD_GL(BlendEquationSeparate, glBlendEquationSeparate);
    LOAD_GL(BindFramebuffer,       glBindFramebuffer);
    #undef LOAD_GL

    /* Optional OpenGL 3.1+ procs for live DK2 UBO scene lighting & shadow-map integration */
    #define LOAD_GL_OPT(field, sym) \
        g_gl.field = (PFN_##sym)(void*)wglGetProcAddress(#sym)
    LOAD_GL_OPT(Uniform1i,               glUniform1i);
    LOAD_GL_OPT(GetUniformiv,            glGetUniformiv);
    LOAD_GL_OPT(GetUniformBlockIndex,    glGetUniformBlockIndex);
    LOAD_GL_OPT(UniformBlockBinding,     glUniformBlockBinding);
    LOAD_GL_OPT(GetActiveUniformBlockiv, glGetActiveUniformBlockiv);
    LOAD_GL_OPT(GetIntegeri_v,           glGetIntegeri_v);
    LOAD_GL_OPT(ActiveTexture,           glActiveTexture);
    #undef LOAD_GL_OPT

    GLuint vs = g_gl.CreateShader(GL_VERTEX_SHADER);
    GLuint fs = g_gl.CreateShader(GL_FRAGMENT_SHADER);
    g_gl.ShaderSource(vs, 1, &k_strobeVertSrc, NULL);
    g_gl.CompileShader(vs);
    GLint ok = 0;
    g_gl.GetShaderiv(vs, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        g_gl.DeleteShader(vs);
        g_gl.DeleteShader(fs);
        if (g_api) g_api->Log("HelmetIR: vertex shader compile failed");
        return false;
    }

    g_gl.ShaderSource(fs, 1, &k_strobeFragSrc, NULL);
    g_gl.CompileShader(fs);
    ok = 0;
    g_gl.GetShaderiv(fs, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        g_gl.DeleteShader(vs);
        g_gl.DeleteShader(fs);
        if (g_api) g_api->Log("HelmetIR: fragment shader compile failed");
        return false;
    }

    GLuint prog = g_gl.CreateProgram();
    g_gl.AttachShader(prog, vs);
    g_gl.AttachShader(prog, fs);
    g_gl.LinkProgram(prog);
    g_gl.DeleteShader(vs);
    g_gl.DeleteShader(fs);
    ok = 0;
    g_gl.GetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        g_gl.DeleteProgram(prog);
        if (g_api) g_api->Log("HelmetIR: shader program link failed");
        return false;
    }

    g_gl.prog      = prog;
    g_gl.uView     = g_gl.GetUniformLocation(prog, "uView");
    g_gl.uProj     = g_gl.GetUniformLocation(prog, "uProj");
    g_gl.uWorldPos = g_gl.GetUniformLocation(prog, "uWorldPos");
    g_gl.uCamRight = g_gl.GetUniformLocation(prog, "uCamRight");
    g_gl.uCamUp    = g_gl.GetUniformLocation(prog, "uCamUp");
    g_gl.uHalfSize = g_gl.GetUniformLocation(prog, "uHalfSize");
    g_gl.uColor    = g_gl.GetUniformLocation(prog, "uColor");
    g_gl.uParams0  = g_gl.GetUniformLocation(prog, "uParams0");
    g_gl.uParams1  = g_gl.GetUniformLocation(prog, "uParams1");
    g_gl.uParams2  = g_gl.GetUniformLocation(prog, "uParams2");

    g_gl.GenVertexArrays(1, &g_gl.vao);

    /* Compile 3D Physical Module Shell shader & upload 1:1 procedural meshes */
    {
        GLuint svs = g_gl.CreateShader(GL_VERTEX_SHADER);
        GLuint sfs = g_gl.CreateShader(GL_FRAGMENT_SHADER);
        g_gl.ShaderSource(svs, 1, &k_shellVertSrc, NULL);
        g_gl.CompileShader(svs);
        GLint sok1 = 0, sok2 = 0, slink = 0;
        g_gl.GetShaderiv(svs, GL_COMPILE_STATUS, &sok1);
        g_gl.ShaderSource(sfs, 1, &k_shellFragSrc, NULL);
        g_gl.CompileShader(sfs);
        g_gl.GetShaderiv(sfs, GL_COMPILE_STATUS, &sok2);

        if (sok1 && sok2) {
            GLuint sp = g_gl.CreateProgram();
            g_gl.AttachShader(sp, svs);
            g_gl.AttachShader(sp, sfs);
            g_gl.BindAttribLocation(sp, 0, "inPos");
            g_gl.BindAttribLocation(sp, 1, "inNorm");
            g_gl.BindAttribLocation(sp, 2, "inMatGlowAo");
            g_gl.LinkProgram(sp);
            g_gl.GetProgramiv(sp, GL_LINK_STATUS, &slink);
            if (slink) {
                g_gl.shellProg             = sp;
                g_gl.uShellView            = g_gl.GetUniformLocation(sp, "uView");
                g_gl.uShellProj            = g_gl.GetUniformLocation(sp, "uProj");
                g_gl.uShellOrigin          = g_gl.GetUniformLocation(sp, "uOrigin");
                g_gl.uShellAxisX           = g_gl.GetUniformLocation(sp, "uAxisX");
                g_gl.uShellAxisY           = g_gl.GetUniformLocation(sp, "uAxisY");
                g_gl.uShellAxisZ           = g_gl.GetUniformLocation(sp, "uAxisZ");
                g_gl.uShellScale           = g_gl.GetUniformLocation(sp, "uScale");
                g_gl.uShellCamPos          = g_gl.GetUniformLocation(sp, "uCamPos");
                g_gl.uShellBodyCol         = g_gl.GetUniformLocation(sp, "uBodyColor");
                g_gl.uShellLightCol        = g_gl.GetUniformLocation(sp, "uLightColor");
                g_gl.uShellParams          = g_gl.GetUniformLocation(sp, "uShellParams");
                g_gl.uShellSceneFlags      = g_gl.GetUniformLocation(sp, "uSceneFlags");
                g_gl.uShellLightMetrics    = g_gl.GetUniformLocation(sp, "uLightMetrics");
                g_gl.uShellShadowMap       = g_gl.GetUniformLocation(sp, "uShadowMap");
                g_gl.uShellPatchAtlas      = g_gl.GetUniformLocation(sp, "uPatchAtlas");
                g_gl.uShellPatchInfo       = g_gl.GetUniformLocation(sp, "uPatchInfo");
                g_gl.uShellPatchCurve      = g_gl.GetUniformLocation(sp, "uPatchCurve");
                g_gl.shellUniformsBlockIdx = g_gl.GetUniformBlockIndex
                                                 ? g_gl.GetUniformBlockIndex(sp, "uniforms")
                                                 : GL_INVALID_INDEX;
                g_gl.shellBoundUboSlot     = 0u;
                if (g_gl.shellUniformsBlockIdx != GL_INVALID_INDEX && g_gl.UniformBlockBinding) {
                    g_gl.UniformBlockBinding(sp, g_gl.shellUniformsBlockIdx, 0u);
                }

                GLint prevVao = 0, prevVbo = 0;
                glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
                glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevVbo);

                for (int m = 1; m < SHELL_COUNT; ++m) {
                    ShellMeshBuf mb;
                    memset(&mb, 0, sizeof(mb));
                    if      (m == SHELL_VLITE)     build_shell_vlite(&mb);
                    else if (m == SHELL_HELSTAR6)  build_shell_helstar6(&mb);
                    else if (m == SHELL_MS2000)    build_shell_ms2000(&mb);
                    else if (m == SHELL_MANTA)     build_shell_manta(&mb);
                    else if (m == SHELL_TRILOBYTE) build_shell_trilobyte(&mb);
                    else if (m == SHELL_GLOWSTICK) build_shell_glowstick(&mb);
                    else if (m == SHELL_IR_PATCH)  build_shell_ir_patch(&mb);

                    if (mb.verts && mb.count > 0) {
                        g_gl.GenVertexArrays(1, &g_gl.shellVao[m]);
                        g_gl.GenBuffers(1, &g_gl.shellVbo[m]);
                        g_gl.BindVertexArray(g_gl.shellVao[m]);
                        g_gl.BindBuffer(GL_ARRAY_BUFFER, g_gl.shellVbo[m]);
                        g_gl.BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)mb.count * sizeof(ShellVert)),
                                        mb.verts, GL_STATIC_DRAW);
                        g_gl.EnableVertexAttribArray(0);
                        g_gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(ShellVert),
                                                 (const void*)offsetof(ShellVert, px));
                        g_gl.EnableVertexAttribArray(1);
                        g_gl.VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(ShellVert),
                                                 (const void*)offsetof(ShellVert, nx));
                        g_gl.EnableVertexAttribArray(2);
                        g_gl.VertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(ShellVert),
                                                 (const void*)offsetof(ShellVert, matId));
                        g_gl.shellVertCount[m]   = (GLsizei)mb.count;
                        g_gl.shellOpaqueCount[m] = (GLsizei)mb.opaqueCount;
                        g_gl.shellTransStart[m]  = (GLsizei)mb.opaqueCount;
                        g_gl.shellTransCount[m]  = (GLsizei)(mb.count - mb.opaqueCount);
                    }
                    free(mb.verts);
                }

                /* Build & upload dynamic RGBA8 IR Patch Atlas (26 built-in + custom/addon PNGs) */
                ir_patch_upload_atlas_gl(&g_patchReg, &g_gl.patchAtlasTex);

                g_gl.BindVertexArray((GLuint)prevVao);
                g_gl.BindBuffer(GL_ARRAY_BUFFER, (GLuint)prevVbo);
                g_gl.shellReady = true;
                if (g_api) {
                    g_api->Log("FitD: 3D module meshes ready (V-Lite=%d, HEL-STAR 6=%d, MS-2000=%d, Manta=%d, Trilobyte=%d, Glowstick=%d, IR Patch=%d verts; %d patches: %d built-in + %d custom from %d addon packs)",
                               (int)g_gl.shellVertCount[SHELL_VLITE],
                               (int)g_gl.shellVertCount[SHELL_HELSTAR6],
                               (int)g_gl.shellVertCount[SHELL_MS2000],
                               (int)g_gl.shellVertCount[SHELL_MANTA],
                               (int)g_gl.shellVertCount[SHELL_TRILOBYTE],
                               (int)g_gl.shellVertCount[SHELL_GLOWSTICK],
                               (int)g_gl.shellVertCount[SHELL_IR_PATCH],
                               g_patchReg.count,
                               IR_PATCH_COUNT,
                               g_patchReg.customCount,
                               g_patchReg.addonPackCount);
                }
            } else {
                g_gl.DeleteProgram(sp);
                if (g_api) g_api->Log("FitD: 3D shell shader link failed");
            }
        } else {
            if (g_api) g_api->Log("FitD: 3D shell shader compile failed (vs=%d fs=%d)", sok1, sok2);
        }
        g_gl.DeleteShader(svs);
        g_gl.DeleteShader(sfs);
    }

    g_gl.ready = true;
    return true;
}

/* =========================================================================
 * Per-Channel Strobe / Flicker Pattern Waveform Evaluation
 * ========================================================================= */

static float eval_pulse_window(float phase, float start, float dur, float decay) {
    float dt = phase - start;
    if (dt < 0.0f) dt += 1.0f;
    if (dt < dur) {
        float rise = dur * 0.12f;
        if (rise > 1e-4f && dt < rise) return dt / rise;
        return 1.0f;
    }
    if (decay > 1e-4f) {
        return expf(-(dt - dur) / decay);
    }
    return 0.0f;
}

static float evaluate_light_profile_intensity(const StrobeLightProfile* c, int chIdx, double timeSec,
                                              uint32_t entityId, uint32_t teamColorIdx) {
    if (c->pattern == PATTERN_STEADY) {
        return 1.0f;
    }

    float phaseOffset = 0.0f;
    float freqScale   = 1.0f;
    if (c->syncMode == SYNC_INDEPENDENT) {
        /* Per-operator & per-channel deterministic phase desync */
        uint32_t h = (entityId ^ ((uint32_t)chIdx * 0x9E3779B9u)) * 2654435761u;
        h ^= (h >> 16);
        phaseOffset = (float)(h & 0xFFFFu) / 65536.0f;
        freqScale   = 0.96f + 0.08f * ((float)((h >> 16) & 0xFFu) / 255.0f);
    } else if (c->syncMode == SYNC_BY_TEAM) {
        phaseOffset = (float)(teamColorIdx % 4u) * 0.25f;
        freqScale   = 1.0f;
    }

    double cycles = timeSec * (double)(c->freqHz * freqScale) + (double)phaseOffset;
    float  phase  = (float)(cycles - floor(cycles));
    float  duty   = clampf(c->dutyPct / 100.0f, 0.04f, 0.80f);
    float  decay  = (c->afterglowPct / 100.0f) * 0.085f;

    switch (c->pattern) {
        case PATTERN_SINGLE_BLINK:
            return eval_pulse_window(phase, 0.0f, duty, decay);

        case PATTERN_DOUBLE_PULSE: {
            float d  = clampf(duty * 0.55f, 0.03f, 0.22f);
            float p1 = eval_pulse_window(phase, 0.0f, d, decay * 0.75f);
            float p2 = eval_pulse_window(phase, d + 0.075f, d, decay);
            return (p1 > p2) ? p1 : p2;
        }

        case PATTERN_TRIPLE_PULSE: {
            float d    = clampf(duty * 0.42f, 0.025f, 0.14f);
            float step = d + 0.06f;
            float p1   = eval_pulse_window(phase, 0.0f, d, decay * 0.65f);
            float p2   = eval_pulse_window(phase, step, d, decay * 0.65f);
            float p3   = eval_pulse_window(phase, step * 2.0f, d, decay);
            float m    = (p1 > p2) ? p1 : p2;
            return (m > p3) ? m : p3;
        }

        case PATTERN_IRREGULAR: {
            float dLong  = clampf(duty * 0.75f, 0.04f, 0.28f);
            float dShort = clampf(duty * 0.35f, 0.025f, 0.12f);
            float p1 = eval_pulse_window(phase, 0.00f, dLong, decay * 0.7f);
            float p2 = eval_pulse_window(phase, dLong + 0.08f, dShort, decay * 0.7f);
            float p3 = eval_pulse_window(phase, dLong + dShort + 0.24f, dShort, decay);
            float m  = (p1 > p2) ? p1 : p2;
            return (m > p3) ? m : p3;
        }

        default:
            return 1.0f;
    }
}

/* =========================================================================
 * Human Helmet / BV Skin Resolution, World Transform & Occlusion
 * ========================================================================= */

typedef struct ResolvedStrobe {
    Vec3               worldPos;
    Vec3               worldTangent;
    StrobeLightProfile lp;
    uint32_t           entityId;
    int                chIdx;
    int                shape;       /* Coupled to 3D module (Helmet Skin or Global) */
    float              shapeAspect; /* Coupled to 3D module */
    float              pulse;
    float              rotAngle;
    bool               isVisible;
} ResolvedStrobe;

typedef struct HumanHelmetMount {
    bool                   valid;
    bool                   helmetValid;
    bool                   vestValid;
    bool                   hasBuiltInStrobe;
    float                  domeRadius;
    int                    autoVisCount;
    Vec3                   worldPos[CH_COUNT];
    Vec3                   worldTangent[CH_COUNT];
    Vec3                   worldNormal[CH_COUNT];
    ResolvedPhysicalModule phys[CH_COUNT];
} HumanHelmetMount;

typedef struct ShellWorldFrame {
    Vec3  origin;         /* Flush underside Velcro / MOLLE contact center */
    Vec3  axisX;          /* Module right */
    Vec3  axisY;          /* Module outward normal (+Y) */
    Vec3  axisZ;          /* Module longitudinal axis (+Z) */
    Vec3  lightWorldPos;  /* Internal LED emitter world coordinate */
    float effectiveScale; /* User shellScale * per-helmet dome proportional ratio (1.0 on vest) */
    Vec3  scaleVec;       /* Non-uniform (thickX, thickY, lengthZ) * effectiveScale */
} ShellWorldFrame;

static void compute_shell_frame(const HumanHelmetMount* mount, int chIdx, ShellWorldFrame* out) {
    const ResolvedPhysicalModule* phys = &mount->phys[chIdx];
    Vec3 Y = vec3_norm(mount->worldNormal[chIdx]);
    /* Gram-Schmidt orthogonalize longitudinal axis Z against outward normal Y */
    Vec3 rawZ = mount->worldTangent[chIdx];
    Vec3 Z = vec3_sub(rawZ, vec3_scale(Y, vec3_dot(rawZ, Y)));
    if (vec3_len(Z) < 1e-4f) {
        Vec3 alt = (fabsf(Y.y) < 0.9f) ? (Vec3){0.0f, 1.0f, 0.0f} : (Vec3){1.0f, 0.0f, 0.0f};
        Z = vec3_cross(Y, alt);
    }
    Z = vec3_norm(Z);
    Vec3 X = vec3_norm(vec3_cross(Y, Z));
    Z = vec3_norm(vec3_cross(X, Y));

    /* Apply skin/global Yaw (around Y), Pitch (around X), Roll (around Z) */
    const float deg2rad = PI_F / 180.0f;
    if (fabsf(phys->shellYawDeg) > 0.01f) {
        float a = phys->shellYawDeg * deg2rad;
        float c = cosf(a), s = sinf(a);
        Vec3 nx = vec3_add(vec3_scale(X, c), vec3_scale(Z, -s));
        Vec3 nz = vec3_add(vec3_scale(X, s), vec3_scale(Z,  c));
        X = vec3_norm(nx);
        Z = vec3_norm(nz);
    }
    if (fabsf(phys->shellPitchDeg) > 0.01f) {
        float a = phys->shellPitchDeg * deg2rad;
        float c = cosf(a), s = sinf(a);
        Vec3 ny = vec3_add(vec3_scale(Y, c), vec3_scale(Z, -s));
        Vec3 nz = vec3_add(vec3_scale(Y, s), vec3_scale(Z,  c));
        Y = vec3_norm(ny);
        Z = vec3_norm(nz);
    }
    if (fabsf(phys->shellRollDeg) > 0.01f) {
        float a = phys->shellRollDeg * deg2rad;
        float c = cosf(a), s = sinf(a);
        Vec3 nx = vec3_add(vec3_scale(X, c), vec3_scale(Y,  s));
        Vec3 ny = vec3_add(vec3_scale(X,-s), vec3_scale(Y,  c));
        X = vec3_norm(nx);
        Y = vec3_norm(ny);
    }

    float nudgeY = get_shell_surface_nudge(phys->shellModel, chIdx);
    Vec3 basePos = (fabsf(nudgeY) > 1e-6f)
        ? vec3_add(mount->worldPos[chIdx], vec3_scale(Y, nudgeY))
        : mount->worldPos[chIdx];

    float lx = 0.0f, ly = 0.0f, lz = 0.0f;
    get_shell_internal_light_local(phys->shellModel, &lx, &ly, &lz);
    float domeRatio = IS_VEST_CHANNEL(chIdx)
        ? 1.00f
        : clampf(((mount->domeRadius > 0.05f) ? mount->domeRadius : 0.115f) / 0.125f, 0.78f, 1.15f);
    float sc = clampf(phys->shellScale, 0.40f, 2.50f) * domeRatio;
    float lsc = clampf((phys->shellLengthScale > 0.05f) ? phys->shellLengthScale : 1.00f, 0.35f, 2.50f);
    float tsc = clampf((phys->shellThickScale  > 0.05f) ? phys->shellThickScale  : 1.00f, 0.35f, 2.50f);
    Vec3 scVec = { sc * tsc, sc * tsc, sc * lsc };
    Vec3 lightWp = vec3_add(
        basePos,
        vec3_add(vec3_scale(X, lx * scVec.x),
                 vec3_add(vec3_scale(Y, ly * scVec.y), vec3_scale(Z, lz * scVec.z))));

    out->origin         = basePos;
    out->axisX          = X;
    out->axisY          = Y;
    out->axisZ          = Z;
    out->lightWorldPos  = lightWp;
    out->effectiveScale = sc;
    out->scaleVec       = scVec;
}

static bool is_occluded_by_world(const void* gameClient, uint32_t entityId, Vec3 camPos, Vec3 strobePos) {
    if (!g_optOccludeWalls || !g_fnRaycastClosest || !gameClient || g_offGcColWorld < 0 ||
        g_szRayParams == 0 || g_szRayParams > 256 || g_szRayResult == 0 || g_szRayResult > 256 ||
        g_offRayOrigin < 0 || g_offRayDir < 0 || g_offRayDist < 0 || g_offRayResBlocking < 0) {
        return false;
    }
    const void* colWorld = *(const void* const*)((const uint8_t*)gameClient + g_offGcColWorld);
    if (!colWorld) return false;

    Vec3 delta = vec3_sub(strobePos, camPos);
    float dist = vec3_len(delta);
    if (dist <= 0.6f) return false;

    float testDist = dist - 0.35f;
    if (testDist <= 0.2f) return false;

    Vec3 dir = { delta.x / dist, delta.y / dist, delta.z / dist };

    uint8_t params[256];
    uint8_t result[256];
    memset(params, 0, sizeof(params));
    memset(result, 0, sizeof(result));

    *(Vec3*)(params + g_offRayOrigin) = camPos;
    *(Vec3*)(params + g_offRayDir)    = dir;
    *(float*)(params + g_offRayDist)  = testDist;
    if (g_offRayFlags >= 0)  *(uint32_t*)(params + g_offRayFlags)  = 8u;
    if (g_offRayIgnore >= 0) *(uint32_t*)(params + g_offRayIgnore) = entityId;

    bool hit = g_fnRaycastClosest(colWorld, params, result);
    if (!hit) return false;
    if (!*(const uint8_t*)(result + g_offRayResBlocking)) return false;
    if (g_offRayResDist >= 0) {
        float hitDist = *(const float*)(result + g_offRayResDist);
        if (hitDist > 0.05f && hitDist < testDist - 0.05f) return true;
    }
    return false;
}

static int find_head_node_index(const uint8_t* animMgr) {
    if (!animMgr || g_offAnimSkel < 0 || g_offSkelNumNodes < 0 || g_offSkelNodes < 0 ||
        g_szSkelNode == 0 || g_offSkelNodeName < 0) {
        return -1;
    }
    const uint8_t* skel = animMgr + g_offAnimSkel;
    int32_t numNodes = *(const int32_t*)(skel + g_offSkelNumNodes);
    if (numNodes <= 0 || numNodes > 64) return -1;
    const uint8_t* nodes = skel + g_offSkelNodes;
    for (int32_t i = 0; i < numNodes; ++i) {
        const char* nodeName = (const char*)(nodes + (size_t)i * g_szSkelNode + g_offSkelNodeName);
        if (str_contains_ci(nodeName, "Bip001 Head") || _stricmp(nodeName, "Head") == 0) {
            return (int)i;
        }
    }
    return -1;
}

static int find_spine_node_index(const uint8_t* animMgr) {
    if (!animMgr || g_offAnimSkel < 0 || g_offSkelNumNodes < 0 || g_offSkelNodes < 0 ||
        g_szSkelNode == 0 || g_offSkelNodeName < 0) {
        return -1;
    }
    const uint8_t* skel = animMgr + g_offAnimSkel;
    int32_t numNodes = *(const int32_t*)(skel + g_offSkelNumNodes);
    if (numNodes <= 0 || numNodes > 64) return -1;
    const uint8_t* nodes = skel + g_offSkelNodes;
    int fallbackSpine = -1;
    for (int32_t i = 0; i < numNodes; ++i) {
        const char* nodeName = (const char*)(nodes + (size_t)i * g_szSkelNode + g_offSkelNodeName);
        if (_stricmp(nodeName, "Bip001 Spine1") == 0 || str_contains_ci(nodeName, "Spine2")) {
            return (int)i;
        }
        if (fallbackSpine < 0 && (_stricmp(nodeName, "Bip001 Spine") == 0 || str_contains_ci(nodeName, "Spine"))) {
            fallbackSpine = (int)i;
        }
    }
    return fallbackSpine;
}

static bool node_is_descendant_of_head(const uint8_t* animMgr, int headNodeIdx, int32_t nodeId) {
    if (headNodeIdx < 0 || nodeId < 0) return false;
    if (nodeId == headNodeIdx) return true;
    if (!animMgr || g_offAnimSkel < 0 || g_offSkelNumNodes < 0 ||
        g_offSkelAttachments < 0 || g_szSkelNode == 0 || g_offSkelNodeParentId < 0) {
        return false;
    }
    const uint8_t* skel = animMgr + g_offAnimSkel;
    int32_t numNodes = *(const int32_t*)(skel + g_offSkelNumNodes);
    if (numNodes <= 0 || numNodes > 128 || nodeId < numNodes) return false;

    const uint8_t* attList  = skel + g_offSkelAttachments;
    const uint8_t* attData  = *(const uint8_t* const*)(attList + g_offListSkelData);
    int32_t        attCount = *(const int32_t*)(attList + g_offListSkelCount);
    if (!attData || attCount <= 0 || attCount > 512) return false;

    int32_t cur = nodeId;
    for (int step = 0; step < 32 && cur >= numNodes; ++step) {
        int32_t attIdx = cur - numNodes;
        if (attIdx < 0 || attIdx >= attCount) return false;
        const uint8_t* node = attData + (size_t)attIdx * g_szSkelNode;
        cur = *(const int32_t*)(node + g_offSkelNodeParentId);
        if (cur == headNodeIdx) return true;
    }
    return false;
}

static bool resolve_human_helmet_mounts(
    const uint8_t* renderer,
    const uint8_t* human,
    bool isSelected,
    HumanHelmetMount* outMount)
{
    memset(outMount, 0, sizeof(*outMount));
    if (!renderer || !human) return false;
    if (g_offRenObjPool < 0 || g_szRenderObj == 0 || g_offEntRenderObjs < 0) return false;

    const uint8_t* pool      = renderer + g_offRenObjPool;
    const uint8_t* poolData  = *(const uint8_t* const*)(pool + g_offListData);
    int32_t        poolCount = *(const int32_t*)(pool + g_offListCount);
    if (!poolData || poolCount <= 0) return false;

    const uint8_t*  roList  = human + g_offEntRenderObjs;
    const uint32_t* roIds   = *(const uint32_t* const*)(roList + g_offListData);
    int32_t         roCount = *(const int32_t*)(roList + g_offListCount);
    if (!roIds || roCount <= 0 || roCount > MAX_RENDER_OBJECTS_SCAN) return false;

    const uint8_t* animMgr = (g_offEntAnimMgr >= 0) ? *(const uint8_t* const*)(human + g_offEntAnimMgr) : NULL;
    int headNodeIdx  = find_head_node_index(animMgr);
    int spineNodeIdx = find_spine_node_index(animMgr);

    const KhmCacheEntry* bestHelmet = NULL;
    const uint8_t*       bestRo     = NULL;
    const char*          bestDiffTex= NULL;
    uint32_t             bestHelmKhmHash = 0u;
    const KhmCacheEntry* bestCover  = NULL; /* Layered BV scrim / tape / helmet cover */
    const KhmCacheEntry* bestStrobe = NULL; /* Standalone strobe attachment (manta_strobe, usf_helmet_strobe) */
    const KhmCacheEntry* bestSoft   = NULL;
    const uint8_t*       bestSoftRo = NULL;
    const char*          bestSoftTex= NULL;

    /* Track solid helmet-mounted overlays (covers, scrim, lights, battery packs, Dron _acc*) for composite solve */
    const KhmCacheEntry* compKcs[MAX_COMP_MESH_PARTS];
    uint32_t             compKhmHashes[MAX_COMP_MESH_PARTS];
    int                  compRawCount = 0;

    /* Track composite Plate Carrier / Vest meshes (Spine1-attached OR body-skinned!) for live vest auto-scan */
    const char*          vestFileNames[MAX_COMP_MESH_PARTS];
    uint32_t             vestKhmHashes[MAX_COMP_MESH_PARTS];
    bool                 vestIsSkinned[MAX_COMP_MESH_PARTS];
    int                  vestPartCount   = 0;
    const char*          bestVestFile    = NULL;
    const char*          bestVestDiffTex = NULL;
    float                bestVestScore   = -100.0f;
    const char*          fallbackBodyFile= NULL;
    uint32_t             fallbackBodyHash= 0u;

    for (int32_t i = 0; i < roCount; ++i) {
        uint32_t idx = roIds[i];
        if (idx >= (uint32_t)poolCount) continue;
        const uint8_t* ro = poolData + (size_t)idx * g_szRenderObj;

        const uint8_t* tmpl = (g_offRoTemplate >= 0) ? *(const uint8_t* const*)(ro + g_offRoTemplate) : NULL;
        int32_t attachNode  = (g_offRoAttachNode >= 0) ? *(const int32_t*)(ro + g_offRoAttachNode) : -1;
        const char* fileName = (tmpl && g_offRoTmplFileName >= 0) ? (const char*)(tmpl + g_offRoTmplFileName) : NULL;
        const char* diffuseTex = (tmpl && g_offRoTmplDiffuseTex >= 0) ? (const char*)(tmpl + g_offRoTmplDiffuseTex) : NULL;
        uint32_t khmHash = 0u;
        if (g_offRoGeom >= 0 && g_offGeomKhmHash >= 0) {
            const uint8_t* geom = *(const uint8_t* const*)(ro + g_offRoGeom);
            if (geom) khmHash = *(const uint32_t*)(geom + g_offGeomKhmHash);
        }

        /* Collect Plate Carrier / Vest meshes (Spine1-attached OR body-skinned armor) */
        if (fileName && fileName[0] && khmHash != 0u) {
            bool isSpineAttached = (spineNodeIdx >= 0 && attachNode == spineNodeIdx);
            if (!isSpineAttached && tmpl && g_offRoTmplAttach >= 0) {
                const char* slot = (const char*)(tmpl + g_offRoTmplAttach);
                if (slot[0] && str_contains_ci(slot, "spine")) isSpineAttached = true;
            }
            int32_t roNumBonesV = (g_offRoData >= 0 && g_offRoDataNumBones >= 0)
                                      ? *(const int32_t*)(ro + g_offRoData + g_offRoDataNumBones)
                                      : 0;
            bool isSkinnedVest = (!isSpineAttached && attachNode < 0 && roNumBonesV > 0 && is_skinned_vest_filename(fileName));
            if (isSpineAttached || isSkinnedVest) {
                if (vestPartCount < MAX_COMP_MESH_PARTS) {
                    vestFileNames[vestPartCount] = fileName;
                    vestKhmHashes[vestPartCount] = khmHash;
                    vestIsSkinned[vestPartCount] = isSkinnedVest;
                    ++vestPartCount;
                }
                float vsc = score_vest_base_name(fileName) + (isSpineAttached ? 2.0f : 0.0f);
                if (!bestVestFile || vsc > bestVestScore) {
                    bestVestScore   = vsc;
                    bestVestFile    = fileName;
                    bestVestDiffTex = diffuseTex;
                }
            } else if (!fallbackBodyFile && attachNode < 0 && roNumBonesV > 0 &&
                       (str_contains_ci(fileName, "body") || str_contains_ci(fileName, "ranger") ||
                        str_contains_ci(fileName, "swat") || str_contains_ci(fileName, "cia") ||
                        str_contains_ci(fileName, "human") || str_contains_ci(fileName, "troop"))) {
                fallbackBodyFile = fileName;
                fallbackBodyHash = khmHash;
            }
        }

        bool isHeadAttached = node_is_descendant_of_head(animMgr, headNodeIdx, attachNode);
        if (!isHeadAttached && tmpl && g_offRoTmplAttach >= 0) {
            const char* slot = (const char*)(tmpl + g_offRoTmplAttach);
            if (slot[0] && str_contains_ci(slot, "head")) isHeadAttached = true;
        }
        bool isSkinnedCandidate = false;
        if (!isHeadAttached) {
            int32_t roNumBones = (g_offRoData >= 0 && g_offRoDataNumBones >= 0)
                                     ? *(const int32_t*)(ro + g_offRoData + g_offRoDataNumBones)
                                     : 0;
            if (attachNode < 0 && roNumBones > 0) {
                isSkinnedCandidate = true;
            } else {
                continue;
            }
        }

        if (!fileName || !fileName[0]) continue;

        const KhmCacheEntry* kc = scan_or_get_khm(fileName, khmHash, isSkinnedCandidate);
        if (!kc) continue;

        if (kc->includeInComposite && compRawCount < MAX_COMP_MESH_PARTS) {
            compKcs[compRawCount]       = kc;
            compKhmHashes[compRawCount] = khmHash;
            ++compRawCount;
        }

        if (kc->kind == KHM_HELMET_SHELL) {
            if (!bestHelmet || kc->shellScore > bestHelmet->shellScore) {
                bestHelmet      = kc;
                bestRo          = ro;
                bestDiffTex     = diffuseTex;
                bestHelmKhmHash = khmHash;
            }
            if (kc->isCoverLayer && (!bestCover || kc->crownMaxX > bestCover->crownMaxX)) {
                bestCover = kc;
            }
        } else if (kc->kind == KHM_SEPARATE_STROBE) {
            if (!bestStrobe || kc->crownMaxX > bestStrobe->crownMaxX) {
                bestStrobe = kc;
            }
        } else if (kc->kind == KHM_SOFT_HEADGEAR) {
            if (!bestSoft) {
                bestSoft    = kc;
                bestSoftRo  = ro;
                bestSoftTex = diffuseTex;
            }
        }
    }

    bool helmetAllowed = (bestHelmet != NULL) || !g_optRequireHelmet;

    /* Assemble per-channel scanned anchors & tangents:
     *   0..2: Bip001 Head local space (+X=Up, +Y=Left, -Z=Forward/+Z=Back)
     *   3..5: Bip001 Spine1 local space (+X=Up, +Y=Left, -Z=Chest/+Z=Back Plate) */
    Vec3 scanned[CH_COUNT] = {
        { 0.245f,  0.000f,  0.030f }, /* CH_IR    : Helmet Crown */
        { 0.195f, -0.072f,  0.088f }, /* CH_VIS1  : Helmet Right Side */
        { 0.195f,  0.072f,  0.088f }, /* CH_VIS2  : Helmet Left Side */
        { 0.080f, -0.060f,  0.175f }, /* CH_VEST1 : Back Plate Right GP/MOLLE */
        { 0.075f,  0.070f,  0.175f }, /* CH_VEST2 : Back Plate Left MOLLE */
        { 0.185f,  0.000f, -0.185f }  /* CH_VEST3 : Front Upper Chest Velcro */
    };
    Vec3 localTang[CH_COUNT] = {
        { -0.28f,  0.00f,  0.96f },
        {  0.74f, -0.34f, -0.58f },
        {  0.74f,  0.34f, -0.58f },
        {  1.00f,  0.00f,  0.00f }, /* Vertical along spine (+Z of module = Up) */
        {  1.00f,  0.00f,  0.00f }, /* Vertical along spine */
        {  1.00f,  0.00f,  0.00f }  /* Upright along front chest (+Z = Up) */
    };
    Vec3 localNorm[CH_COUNT] = {
        {  0.96f,  0.00f,  0.28f },
        {  0.34f, -0.69f,  0.64f },
        {  0.34f,  0.69f,  0.64f },
        {  0.00f,  0.00f,  1.00f }, /* Outward from back plate (+Z) */
        {  0.00f,  0.00f,  1.00f }, /* Outward from back plate (+Z) */
        {  0.00f,  0.00f, -1.00f }  /* Outward forward from front chest (-Z) */
    };

    const char* activeBaseName = "";
    bool  usedFallback = false;
    bool  builtInStrobe = false;
    float domeRadius = 0.115f;
    int   autoVisCnt = 1;

    if (bestHelmet) {
        scanned[CH_IR]     = bestHelmet->irAnchorLocal;
        localTang[CH_IR]   = bestHelmet->irTangentLocal;
        localNorm[CH_IR]   = bestHelmet->irNormalLocal;
        scanned[CH_VIS1]   = bestHelmet->visAnchorLocal[0];
        scanned[CH_VIS2]   = bestHelmet->visAnchorLocal[1];
        localTang[CH_VIS1] = bestHelmet->visTangentLocal[0];
        localTang[CH_VIS2] = bestHelmet->visTangentLocal[1];
        localNorm[CH_VIS1] = bestHelmet->visNormalLocal[0];
        localNorm[CH_VIS2] = bestHelmet->visNormalLocal[1];
        autoVisCnt         = bestHelmet->autoVisCount;
        builtInStrobe      = bestHelmet->hasBuiltInStrobe;
        domeRadius         = bestHelmet->domeRadius;
        activeBaseName     = bestHelmet->baseName;

        /* Multi-mesh composite helmet solve (covers, scrim, Dron's Armory _acc*, side lights/packs):
         * cached once per unique loadout hash so V-Lites conform to covers & dodge attached accessories! */
        if (compRawCount > 1) {
            uint32_t sortedH[MAX_COMP_MESH_PARTS];
            int      scnt = 0;
            for (int ci = 0; ci < compRawCount; ++ci) {
                if (compKcs[ci] == bestHelmet) continue;
                if (compKcs[ci]->isSkinnedBodySpace != bestHelmet->isSkinnedBodySpace) continue;
                if (fabsf(compKcs[ci]->meshCenterY - bestHelmet->meshCenterY) > 0.5f) continue;
                sortedH[scnt++] = compKcs[ci]->hash;
            }
            /* Insertion sort hashes for order-independent composite key */
            for (int a = 1; a < scnt; ++a) {
                uint32_t key = sortedH[a];
                int b = a - 1;
                while (b >= 0 && sortedH[b] > key) { sortedH[b + 1] = sortedH[b]; --b; }
                sortedH[b + 1] = key;
            }
            uint32_t compHash = bestHelmet->hash * 16777619u ^ 2166136261u;
            for (int a = 0; a < scnt; ++a) {
                compHash = (compHash ^ sortedH[a]) * 16777619u;
            }

            const CompositeHelmetCacheEntry* ce = NULL;
            for (int ci = 0; ci < g_compCacheCount; ++ci) {
                if (g_compCache[ci].compHash == compHash &&
                    g_compCache[ci].baseHash == bestHelmet->hash &&
                    g_compCache[ci].partCount == (scnt + 1)) {
                    ce = &g_compCache[ci];
                    break;
                }
            }
            if (!ce && scnt > 0) {
                KhmMeshView views[MAX_COMP_MESH_PARTS];
                Vec3*       ownedVerts[MAX_COMP_MESH_PARTS];
                memset(ownedVerts, 0, sizeof(ownedVerts));
                int vcnt = 0;
                if (extract_khm_mesh_view(bestHelmet->fileName, bestHelmKhmHash,
                                          bestHelmet->isSkinnedBodySpace, &views[0], &ownedVerts[0])) {
                    vcnt = 1;
                    for (int ci = 0; ci < compRawCount && vcnt < MAX_COMP_MESH_PARTS; ++ci) {
                        if (compKcs[ci] == bestHelmet) continue;
                        if (compKcs[ci]->isSkinnedBodySpace != bestHelmet->isSkinnedBodySpace) continue;
                        if (fabsf(compKcs[ci]->meshCenterY - bestHelmet->meshCenterY) > 0.5f) continue;
                        if (extract_khm_mesh_view(compKcs[ci]->fileName, compKhmHashes[ci],
                                                  compKcs[ci]->isSkinnedBodySpace, &views[vcnt], &ownedVerts[vcnt])) {
                            ++vcnt;
                        }
                    }
                }
                if (vcnt > 1) {
                    int slot = (g_compCacheCount < MAX_COMP_HELMET_CACHE)
                                   ? g_compCacheCount++
                                   : (MAX_COMP_HELMET_CACHE - 1);
                    CompositeHelmetCacheEntry* ne = &g_compCache[slot];
                    memset(ne, 0, sizeof(*ne));
                    ne->compHash           = compHash;
                    ne->baseHash           = bestHelmet->hash;
                    ne->partCount          = scnt + 1;
                    ne->domeRadius         = bestHelmet->domeRadius;
                    ne->hasBuiltInStrobe   = bestHelmet->hasBuiltInStrobe;
                    ne->irAnchorLocal      = bestHelmet->irAnchorLocal;
                    ne->irTangentLocal     = bestHelmet->irTangentLocal;
                    ne->irNormalLocal      = bestHelmet->irNormalLocal;
                    ne->visAnchorLocal[0]  = bestHelmet->visAnchorLocal[0];
                    ne->visAnchorLocal[1]  = bestHelmet->visAnchorLocal[1];
                    ne->visTangentLocal[0] = bestHelmet->visTangentLocal[0];
                    ne->visTangentLocal[1] = bestHelmet->visTangentLocal[1];
                    ne->visNormalLocal[0]  = bestHelmet->visNormalLocal[0];
                    ne->visNormalLocal[1]  = bestHelmet->visNormalLocal[1];
                    ne->autoVisCount       = bestHelmet->autoVisCount;

                    solve_helmet_surface_multi(
                        views, vcnt, bestHelmet->hasHelper,
                        &ne->domeRadius, &ne->hasBuiltInStrobe,
                        &ne->irAnchorLocal, &ne->irNormalLocal, &ne->irTangentLocal,
                        ne->visAnchorLocal, ne->visNormalLocal, ne->visTangentLocal,
                        &ne->autoVisCount, NULL, NULL);
                    ce = ne;
                }
                for (int vi = 0; vi < vcnt; ++vi) {
                    free(ownedVerts[vi]);
                }
            }
            if (ce) {
                scanned[CH_IR]     = ce->irAnchorLocal;
                localTang[CH_IR]   = ce->irTangentLocal;
                localNorm[CH_IR]   = ce->irNormalLocal;
                scanned[CH_VIS1]   = ce->visAnchorLocal[0];
                scanned[CH_VIS2]   = ce->visAnchorLocal[1];
                localTang[CH_VIS1] = ce->visTangentLocal[0];
                localTang[CH_VIS2] = ce->visTangentLocal[1];
                localNorm[CH_VIS1] = ce->visNormalLocal[0];
                localNorm[CH_VIS2] = ce->visNormalLocal[1];
                autoVisCnt         = ce->autoVisCount;
                builtInStrobe      = ce->hasBuiltInStrobe;
                domeRadius         = ce->domeRadius;
            }
        }

        /* Standalone strobe attachment (e.g. HRT manta_strobe_*.khm, USF usf_helmet_strobe.khm):
         * guarantee built-in detection & IR lock even if mounted off-centerline */
        if (bestStrobe && !builtInStrobe) {
            builtInStrobe    = true;
            scanned[CH_IR]   = bestStrobe->irAnchorLocal;
            localNorm[CH_IR] = bestStrobe->irNormalLocal;
            localTang[CH_IR] = bestStrobe->irTangentLocal;
        }
    } else if (bestSoft) {
        scanned[CH_IR]   = bestSoft->irAnchorLocal;
        scanned[CH_VIS1] = bestSoft->visAnchorLocal[0];
        scanned[CH_VIS2] = bestSoft->visAnchorLocal[1];
        activeBaseName   = bestSoft->baseName;
        autoVisCnt       = 1;
        usedFallback     = true;
    } else {
        autoVisCnt       = 1;
        usedFallback     = true;
    }

    char activeSkinKey[128] = {0};
    if (bestHelmet) {
        build_helmet_skin_key(activeBaseName, bestDiffTex,
                              (bestCover && bestCover != bestHelmet) ? bestCover->baseName : NULL,
                              activeSkinKey, sizeof(activeSkinKey));
    } else if (bestSoft) {
        build_helmet_skin_key(activeBaseName, bestSoftTex, NULL, activeSkinKey, sizeof(activeSkinKey));
    }

    /* Solve Composite Plate Carrier / Vest surface in live RAM (cached per unique vest+kit loadout!) */
    char activeVestBaseName[96] = {0};
    char activeVestSkinKey[128] = {0};
    float solvedBackCtrZ    =  0.185f;
    float solvedShoulderUpX =  0.340f;
    float solvedChestZ      = -0.185f;
    {
        if (vestPartCount == 0 && fallbackBodyFile && fallbackBodyHash != 0u) {
            vestFileNames[0] = fallbackBodyFile;
            vestKhmHashes[0] = fallbackBodyHash;
            vestIsSkinned[0] = true;
            vestPartCount    = 1;
            bestVestFile     = fallbackBodyFile;
        }
        if (bestVestFile && bestVestFile[0]) {
            extract_basename_lower(bestVestFile, activeVestBaseName, sizeof(activeVestBaseName));
            build_helmet_skin_key(activeVestBaseName, bestVestDiffTex, NULL, activeVestSkinKey, sizeof(activeVestSkinKey));
        }
        if (vestPartCount > 0) {
            uint32_t sortedVH[MAX_COMP_MESH_PARTS];
            int vhCnt = vestPartCount;
            for (int vi = 0; vi < vhCnt; ++vi) sortedVH[vi] = vestKhmHashes[vi];
            for (int a = 0; a < vhCnt; ++a) {
                for (int b = a + 1; b < vhCnt; ++b) {
                    if (sortedVH[b] < sortedVH[a]) {
                        uint32_t t = sortedVH[a]; sortedVH[a] = sortedVH[b]; sortedVH[b] = t;
                    }
                }
            }
            uint32_t vCompHash = 2166136261u;
            for (int vi = 0; vi < vhCnt; ++vi) {
                vCompHash ^= sortedVH[vi];
                vCompHash *= 16777619u;
            }
            const CompositeVestCacheEntry* vce = NULL;
            for (int ci = 0; ci < g_compVestCacheCount; ++ci) {
                if (g_compVestCache[ci].compHash == vCompHash) {
                    vce = &g_compVestCache[ci];
                    break;
                }
            }
            if (!vce) {
                KhmMeshView vViews[MAX_COMP_MESH_PARTS];
                Vec3*       vOwned[MAX_COMP_MESH_PARTS];
                int         vCnt = 0;
                memset(vOwned, 0, sizeof(vOwned));
                for (int vi = 0; vi < vestPartCount && vCnt < MAX_COMP_MESH_PARTS; ++vi) {
                    if (extract_vest_mesh_view(vestFileNames[vi], vestKhmHashes[vi], vestIsSkinned[vi],
                                               &vViews[vCnt], &vOwned[vCnt])) {
                        ++vCnt;
                    }
                }
                if (vCnt > 0) {
                    int slot = (g_compVestCacheCount < MAX_COMP_HELMET_CACHE)
                                   ? g_compVestCacheCount++
                                   : (MAX_COMP_HELMET_CACHE - 1);
                    CompositeVestCacheEntry* ne = &g_compVestCache[slot];
                    memset(ne, 0, sizeof(*ne));
                    ne->compHash  = vCompHash;
                    ne->partCount = vCnt;
                    solve_vest_surface_multi(vViews, vCnt, ne);
                    vce = ne;
                }
                for (int vi = 0; vi < vCnt; ++vi) free(vOwned[vi]);
            }
            if (vce) {
                for (int k = 0; k < 3; ++k) {
                    scanned[CH_VEST1 + k]   = vce->vestAnchor[k];
                    localTang[CH_VEST1 + k] = vce->vestTangent[k];
                    localNorm[CH_VEST1 + k] = vce->vestNormal[k];
                }
                solvedBackCtrZ    = vce->backCtrZ;
                solvedShoulderUpX = vce->shoulderUpX;
                solvedChestZ      = vce->chestZ;
            }
        }
    }

    Vec3 localPos[CH_COUNT];
    for (int c = 0; c < CH_COUNT; ++c) {
        /* Helmet channels (0..2) bind to Helmet Skin; Plate Carrier channels (3..5) bind to Vest Skin! */
        const char* skKey  = IS_VEST_CHANNEL(c) ? activeVestSkinKey  : activeSkinKey;
        const char* skBase = IS_VEST_CHANNEL(c) ? activeVestBaseName : activeBaseName;
        resolve_physical_module(c, skKey, skBase, &outMount->phys[c]);
        const ModelOffsetOverride* modOv = find_model_override_ex(c, skKey, skBase);

        /* Bip001 Head / Spine1 axes: +X = Up, +Y = Side, -Z = Forward (+Z = Back) */
        localPos[c].x = scanned[c].x + outMount->phys[c].upCm   * 0.01f;
        localPos[c].y = scanned[c].y + outMount->phys[c].sideCm * 0.01f;
        localPos[c].z = scanned[c].z - outMount->phys[c].fwdCm  * 0.01f;

        if (isSelected) {
            g_selInfo.hasModelOverride[c]     = (modOv != NULL);
            g_selInfo.hasSkinShellOverride[c] = (modOv != NULL && modOv->hasShell);
            g_selInfo.skinDisabled[c]         = outMount->phys[c].skinDisabled;
            g_selInfo.scannedAnchor[c]        = scanned[c];
            g_selInfo.scannedNormal[c]        = localNorm[c];
            g_selInfo.scannedTangent[c]       = localTang[c];
            g_selInfo.finalLocal[c]           = localPos[c];
        }
    }

    if (isSelected) {
        g_selInfo.hasHelmet        = (bestHelmet != NULL);
        g_selInfo.hasVest          = (activeVestSkinKey[0] != '\0');
        g_selInfo.usedFallbackBone = usedFallback;
        g_selInfo.hasCoverOverlay  = (bestCover != NULL && bestCover != bestHelmet);
        g_selInfo.hasBuiltInStrobe = builtInStrobe;
        g_selInfo.domeRadiusMm     = domeRadius * 1000.0f;
        g_selInfo.autoVisCount     = autoVisCnt;
        g_selInfo.vestBackCtrZ     = solvedBackCtrZ;
        g_selInfo.vestShoulderUpX  = solvedShoulderUpX;
        g_selInfo.vestChestZ       = solvedChestZ;
        snprintf(g_selInfo.helmetBaseName, sizeof(g_selInfo.helmetBaseName), "%s",
                 activeBaseName[0] ? activeBaseName : "(Head Bone Fallback)");
        snprintf(g_selInfo.helmetSkinKey, sizeof(g_selInfo.helmetSkinKey), "%s",
                 activeSkinKey);
        snprintf(g_selInfo.vestBaseName, sizeof(g_selInfo.vestBaseName), "%s",
                 activeVestBaseName[0] ? activeVestBaseName : "(Spine1 Bone Fallback)");
        snprintf(g_selInfo.vestSkinKey, sizeof(g_selInfo.vestSkinKey), "%s",
                 activeVestSkinKey);

        /* Store lightweight composite mesh descriptors for 1-click Live Editor Snap & Wrap */
        int hpCnt = 0;
        if (bestHelmet && bestHelmKhmHash != 0u && bestHelmet->fileName[0]) {
            snprintf(g_selInfo.helmPartFiles[0], sizeof(g_selInfo.helmPartFiles[0]), "%s", bestHelmet->fileName);
            g_selInfo.helmPartHashes[0]  = bestHelmKhmHash;
            g_selInfo.helmPartSkinned[0] = bestHelmet->isSkinnedBodySpace;
            hpCnt = 1;
            for (int ci = 0; ci < compRawCount && hpCnt < MAX_COMP_MESH_PARTS; ++ci) {
                if (compKcs[ci] == bestHelmet) continue;
                if (compKcs[ci]->isSkinnedBodySpace != bestHelmet->isSkinnedBodySpace) continue;
                if (fabsf(compKcs[ci]->meshCenterY - bestHelmet->meshCenterY) > 0.5f) continue;
                if (!compKcs[ci]->fileName[0] || compKhmHashes[ci] == 0u) continue;
                snprintf(g_selInfo.helmPartFiles[hpCnt], sizeof(g_selInfo.helmPartFiles[hpCnt]), "%s", compKcs[ci]->fileName);
                g_selInfo.helmPartHashes[hpCnt]  = compKhmHashes[ci];
                g_selInfo.helmPartSkinned[hpCnt] = compKcs[ci]->isSkinnedBodySpace;
                ++hpCnt;
            }
        }
        g_selInfo.helmPartCount = hpCnt;

        int vpCnt = 0;
        for (int vi = 0; vi < vestPartCount && vpCnt < MAX_COMP_MESH_PARTS; ++vi) {
            if (!vestFileNames[vi] || !vestFileNames[vi][0] || vestKhmHashes[vi] == 0u) continue;
            snprintf(g_selInfo.vestPartFiles[vpCnt], sizeof(g_selInfo.vestPartFiles[vpCnt]), "%s", vestFileNames[vi]);
            g_selInfo.vestPartHashes[vpCnt]  = vestKhmHashes[vi];
            g_selInfo.vestPartSkinned[vpCnt] = vestIsSkinned[vi];
            ++vpCnt;
        }
        g_selInfo.vestPartCount = vpCnt;
    }

    /* Transform local positions & tangents -> World Space:
     *   - Helmet channels (CH_IR, CH_VIS1, CH_VIS2): Helmet RO transform or Body RO * Bip001 Head
     *   - Plate Carrier channels (CH_VEST1..3): Body RO * Bip001 Spine1 (stays glued to vest even when turning head!) */
    const uint8_t* chosenRo = bestRo ? bestRo : bestSoftRo;
    Vec3 entOrigin = (g_offEntOrigin >= 0) ? *(const Vec3*)(human + g_offEntOrigin) : (Vec3){0, 0, 0};

    /* Find the operator's root body sRenderObject (attachNode < 0) once for both Head fallback & Spine1 vest mounts */
    const Mat3x4* bodyTrFound = NULL;
    if (g_offRoData >= 0 && g_offRoDataTr >= 0) {
        for (int32_t i = 0; i < roCount; ++i) {
            uint32_t idx = roIds[i];
            if (idx >= (uint32_t)poolCount) continue;
            const uint8_t* ro = poolData + (size_t)idx * g_szRenderObj;
            int32_t attachNode = (g_offRoAttachNode >= 0) ? *(const int32_t*)(ro + g_offRoAttachNode) : -1;
            if (attachNode >= 0) continue;
            const Mat3x4* btr = (const Mat3x4*)(ro + g_offRoData + g_offRoDataTr);
            if (mat3x4_is_valid(btr)) {
                bodyTrFound = btr;
                break;
            }
        }
    }

    /* 1. Solve Helmet channels (0..2) if helmet is allowed */
    if (helmetAllowed) {
        if (chosenRo && g_offRoData >= 0 && g_offRoDataTr >= 0) {
            const uint8_t* data = chosenRo + g_offRoData;
            int32_t numBones = (g_offRoDataNumBones >= 0) ? *(const int32_t*)(data + g_offRoDataNumBones) : 0;
            const Mat3x4* tr = (const Mat3x4*)(data + g_offRoDataTr);
            bool chosenIsSkinned = (bestHelmet && bestHelmet->isSkinnedBodySpace);
            if (numBones == 0 && !chosenIsSkinned && mat3x4_is_valid(tr)) {
                Vec3 wp0 = mat3x4_mul_point(tr, localPos[CH_IR]);
                if (vec3_len(vec3_sub(wp0, entOrigin)) < 3.5f) {
                    outMount->helmetValid      = true;
                    outMount->hasBuiltInStrobe = builtInStrobe;
                    outMount->domeRadius       = domeRadius;
                    outMount->autoVisCount     = autoVisCnt;
                    for (int c = 0; c < CH_VEST1; ++c) {
                        outMount->worldPos[c]     = mat3x4_mul_point(tr, localPos[c]);
                        outMount->worldTangent[c] = vec3_norm(mat3x4_mul_dir(tr, localTang[c]));
                        outMount->worldNormal[c]  = vec3_norm(mat3x4_mul_dir(tr, localNorm[c]));
                    }
                }
            }
        }
        if (!outMount->helmetValid && bodyTrFound && animMgr && headNodeIdx >= 0 && g_offSkelNodeMatG >= 0) {
            const uint8_t* skel = animMgr + g_offAnimSkel;
            const uint8_t* node = skel + g_offSkelNodes + (size_t)headNodeIdx * g_szSkelNode;
            const Mat3x4* headMat = (const Mat3x4*)(node + g_offSkelNodeMatG);
            if (mat3x4_is_valid(headMat)) {
                Vec3 wp0 = mat3x4_mul_point(bodyTrFound, mat3x4_mul_point(headMat, localPos[CH_IR]));
                if (vec3_len(vec3_sub(wp0, entOrigin)) < 3.5f) {
                    outMount->helmetValid      = true;
                    outMount->hasBuiltInStrobe = builtInStrobe;
                    outMount->domeRadius       = domeRadius;
                    outMount->autoVisCount     = autoVisCnt;
                    for (int c = 0; c < CH_VEST1; ++c) {
                        outMount->worldPos[c]     = mat3x4_mul_point(bodyTrFound, mat3x4_mul_point(headMat, localPos[c]));
                        outMount->worldTangent[c] = vec3_norm(mat3x4_mul_dir(bodyTrFound, mat3x4_mul_dir(headMat, localTang[c])));
                        outMount->worldNormal[c]  = vec3_norm(mat3x4_mul_dir(bodyTrFound, mat3x4_mul_dir(headMat, localNorm[c])));
                    }
                }
            }
        }
    }

    /* 2. Solve Plate Carrier / Torso channels (CH_VEST1..3) via Bip001 Spine1 (works even without helmet!) */
    if (bodyTrFound && animMgr && g_offSkelNodeMatG >= 0) {
        int spineIdx = find_spine_node_index(animMgr);
        if (spineIdx >= 0) {
            const uint8_t* skel = animMgr + g_offAnimSkel;
            const uint8_t* node = skel + g_offSkelNodes + (size_t)spineIdx * g_szSkelNode;
            const Mat3x4* spineMat = (const Mat3x4*)(node + g_offSkelNodeMatG);
            if (mat3x4_is_valid(spineMat)) {
                Vec3 wpV = mat3x4_mul_point(bodyTrFound, mat3x4_mul_point(spineMat, localPos[CH_VEST1]));
                if (vec3_len(vec3_sub(wpV, entOrigin)) < 3.5f) {
                    outMount->vestValid = true;
                    for (int c = CH_VEST1; c < CH_COUNT; ++c) {
                        outMount->worldPos[c]     = mat3x4_mul_point(bodyTrFound, mat3x4_mul_point(spineMat, localPos[c]));
                        outMount->worldTangent[c] = vec3_norm(mat3x4_mul_dir(bodyTrFound, mat3x4_mul_dir(spineMat, localTang[c])));
                        outMount->worldNormal[c]  = vec3_norm(mat3x4_mul_dir(bodyTrFound, mat3x4_mul_dir(spineMat, localNorm[c])));
                    }
                }
            }
        }
    }

    outMount->valid = outMount->helmetValid || outMount->vestValid;
    return outMount->valid;
}

/* =========================================================================
 * Collect Active Strobes (All 3 Channels) & Render in Single GL Pass
 * ========================================================================= */

static bool is_channel_cond_met(int condMode, bool nightMission, bool nvgRenderOn, bool anyFriendlyHasNvg) {
    switch (condMode) {
        case COND_ALWAYS:
            return true;
        case COND_NIGHT_NVG:
            if (!nightMission || !nvgRenderOn) return false;
            if (g_optRequireNvgEqp && !anyFriendlyHasNvg) return false;
            return true;
        case COND_DAY_ONLY:
            return !nightMission;
        case COND_NIGHT_ONLY:
            return nightMission;
        case COND_SHELL_ONLY:
            return false;
        default:
            return true;
    }
}

static int get_active_strobe_env(bool nightMission, bool nvgRenderOn) {
    if (!nightMission) return STROBE_ENV_DAY;
    return nvgRenderOn ? STROBE_ENV_NIGHT_NVG : STROBE_ENV_NIGHT_NO_NVG;
}

static bool resolve_channel_light_profile(const StrobeChannel* cfg, int chIdx,
                                          bool nightMission, bool nvgRenderOn, bool anyFriendlyHasNvg,
                                          StrobeLightProfile* outLp, bool* outIsVisible) {
    if (!cfg || !cfg->enabled) return false;
    if (chIdx == CH_IR) {
        int env = get_active_strobe_env(nightMission, nvgRenderOn);
        const StrobeLightProfile* ep = &cfg->envProf[env];
        if (!ep->enabled) return false;
        if (env == STROBE_ENV_NIGHT_NVG && g_optRequireNvgEqp && !anyFriendlyHasNvg) return false;
        *outLp        = *ep;
        *outIsVisible = (env != STROBE_ENV_NIGHT_NVG);
        return true;
    } else {
        if (!is_channel_cond_met(cfg->condMode, nightMission, nvgRenderOn, anyFriendlyHasNvg)) return false;
        copy_channel_to_light_profile(cfg, outLp);
        *outIsVisible = (cfg->condMode != COND_NIGHT_NVG);
        return true;
    }
}

static double get_strobe_clock_sec(const uint8_t* gameClient) {
    if (gameClient && g_offGcGameTime >= 0) {
        int32_t ms = *(const int32_t*)(gameClient + g_offGcGameTime);
        if (ms > 0) return (double)ms * 0.001;
    }
    return (double)(GetTickCount64() - g_startTickMs) * 0.001;
}

static int32_t fitd_get_game_time_ms(void) {
    if (g_ppGameClient && *g_ppGameClient && g_offGcGameTime >= 0) {
        return *(const int32_t*)((const uint8_t*)(*g_ppGameClient) + g_offGcGameTime);
    }
    return 0;
}

static bool fitd_is_replaying(void) {
    return (g_api && g_api->IsReplaying && g_api->IsReplaying() != 0);
}

static bool fitd_is_multiplayer(void) {
    if (!g_ppGameClient || !*g_ppGameClient || g_offGcIsMulti < 0) return false;
    return (*(const uint8_t*)((const uint8_t*)(*g_ppGameClient) + g_offGcIsMulti)) != 0;
}

static void fitd_record_event(uint32_t entityId, uint8_t unitMask) {
    if (fitd_is_replaying() || g_fitdRecCount >= FITD_REPLAY_MAX_EV) return;
    FitdReplayEvent* ev = &g_fitdRecEvents[g_fitdRecCount++];
    ev->timeMs    = fitd_get_game_time_ms();
    ev->entityId  = entityId;
    ev->irMaster  = g_missionIrOn ? 1u : 0u;
    ev->visMaster = g_missionVisOn ? 1u : 0u;
    ev->unitMask  = unitMask;
    ev->flags     = (entityId == 0u) ? 0x01u : 0x02u;
}

static void fitd_coop_broadcast(uint32_t entityId, uint8_t unitMask) {
    if (g_fitdCoopInRecv || fitd_is_replaying() || !fitd_is_multiplayer()) return;
    if (!g_fnNetSendChat || !g_ppGameClient || !*g_ppGameClient) return;
    char pkt[64];
    snprintf(pkt, sizeof(pkt), "\x01FI%u,%d,%d,%u",
             (unsigned)entityId, g_missionIrOn ? 1 : 0, g_missionVisOn ? 1 : 0, (unsigned)unitMask);
    g_fnNetSendChat(*g_ppGameClient, pkt);
}

static void fitd_replay_eval_state(int32_t nowMs, uint32_t entityId, uint8_t defaultMask,
                                   bool* outIr, bool* outVis, uint8_t* outMask) {
    bool ir  = g_fitdPlayHasData ? (g_fitdPlayHeader.initIrMaster != 0) : g_missionIrOn;
    bool vis = g_fitdPlayHasData ? (g_fitdPlayHeader.initVisMaster != 0) : g_missionVisOn;
    uint8_t m = defaultMask;
    if (g_fitdPlayHasData) {
        for (uint32_t i = 0; i < g_fitdPlayCount; ++i) {
            const FitdReplayEvent* ev = &g_fitdPlayEvents[i];
            if (ev->timeMs > nowMs) break;
            if (ev->entityId == 0u) {
                ir  = (ev->irMaster != 0);
                vis = (ev->visMaster != 0);
            } else if (ev->entityId == entityId) {
                m = ev->unitMask;
            }
        }
    }
    if (outIr)   *outIr   = ir;
    if (outVis)  *outVis  = vis;
    if (outMask) *outMask = m;
}

static void fitd_on_replay_save(DK2ML_ReplayWriter* out, void* user) {
    (void)user;
    if (!g_api || !g_api->ReplayWrite) return;
    FitdReplayHeader hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic         = FITD_REPLAY_MAGIC;
    hdr.version       = FITD_REPLAY_VERSION;
    hdr.initIrMaster  = g_fitdRecInitIr ? 1u : 0u;
    hdr.initVisMaster = g_fitdRecInitVis ? 1u : 0u;
    hdr.eventCount    = g_fitdRecCount;
    g_api->ReplayWrite(out, &hdr, sizeof(hdr));
    if (g_fitdRecCount > 0) {
        g_api->ReplayWrite(out, g_fitdRecEvents, (size_t)g_fitdRecCount * sizeof(FitdReplayEvent));
    }
}

static void fitd_on_replay_load(const void* data, size_t size, void* user) {
    (void)user;
    g_fitdPlayHasData = false;
    g_fitdPlayCount   = 0;
    if (!data || size < sizeof(FitdReplayHeader)) return;
    FitdReplayHeader hdr;
    memcpy(&hdr, data, sizeof(hdr));
    if (hdr.magic != FITD_REPLAY_MAGIC || hdr.version != FITD_REPLAY_VERSION) return;
    uint32_t maxFit = (uint32_t)((size - sizeof(FitdReplayHeader)) / sizeof(FitdReplayEvent));
    uint32_t cnt = hdr.eventCount;
    if (cnt > maxFit) cnt = maxFit;
    if (cnt > FITD_REPLAY_MAX_EV) cnt = FITD_REPLAY_MAX_EV;
    g_fitdPlayHeader = hdr;
    if (cnt > 0) {
        memcpy(g_fitdPlayEvents, (const uint8_t*)data + sizeof(FitdReplayHeader), (size_t)cnt * sizeof(FitdReplayEvent));
    }
    g_fitdPlayCount   = cnt;
    g_fitdPlayHasData = true;
}

static void fitd_handle_coop_packet(const char* pkt) {
    if (!pkt || pkt[0] != '\x01' || pkt[1] != 'F' || pkt[2] != 'I') return;
    unsigned int eid = 0, mask = 7;
    int ir = 1, vis = 0;
    if (sscanf(pkt + 3, "%u,%d,%d,%u", &eid, &ir, &vis, &mask) < 4) return;
    g_fitdCoopInRecv = true;
    if (eid == 0u) {
        g_missionIrOn  = (ir != 0);
        g_missionVisOn = (vis != 0);
        fitd_record_event(0u, 0x07u);
    } else if (g_pHumanClientList && g_offListHead >= 0 && g_offListNext >= 0 &&
               g_offListOwner >= 0 && g_offEntId >= 0) {
        const uint8_t* list = (const uint8_t*)g_pHumanClientList;
        const uint8_t* end  = *(const uint8_t* const*)(list + g_offListHead);
        const uint8_t* it   = *(const uint8_t* const*)(list + g_offListNext);
        for (int guard = 0; it && it != end && guard < 512; ++guard) {
            const uint8_t* h = *(const uint8_t* const*)(it + g_offListOwner);
            it = *(const uint8_t* const*)(it + g_offListNext);
            if (!h) continue;
            if (*(const uint32_t*)(h + g_offEntId) == (uint32_t)eid) {
                char uk[64];
                bool pers = extract_human_unit_key(h, (uint32_t)eid, uk, sizeof(uk));
                UnitProfile* up = get_or_create_unit_profile(uk, pers);
                if (up) up->chMask = (uint8_t)(mask & 0x07u);
                fitd_record_event((uint32_t)eid, (uint8_t)(mask & 0x07u));
                break;
            }
        }
    }
    g_fitdCoopInRecv = false;
}

static int hook_fitd_net_proc_pre(DK2ML_Regs* regs, void* user) {
    (void)user;
    void* gc = (void*)(uintptr_t)regs->rcx;
    regs->scratch[0] = (uintptr_t)gc;
    if (gc && g_offGcNumChat >= 0) {
        regs->scratch[1] = (uint64_t)(*(const int32_t*)((const uint8_t*)gc + g_offGcNumChat));
    } else {
        regs->scratch[1] = 0;
    }
    return DK2ML_CALL_ORIGINAL;
}

static void hook_fitd_net_proc_post(DK2ML_Regs* regs, void* user) {
    (void)user;
    void* gc = (void*)(uintptr_t)regs->scratch[0];
    if (!gc || g_offGcChatMsgs < 0 || g_offGcNumChat < 0 || g_offChatMsgTxt < 0 || g_szChatMsg == 0) return;
    int32_t prevNum = (int32_t)regs->scratch[1];
    int32_t* pNum = (int32_t*)((uint8_t*)gc + g_offGcNumChat);
    int32_t curNum = *pNum;
    if (curNum <= 0 || curNum > 32 || curNum < prevNum) return;
    uint8_t* msgs = (uint8_t*)gc + g_offGcChatMsgs;
    const char* txt = (const char*)(msgs + (size_t)(curNum - 1) * g_szChatMsg + g_offChatMsgTxt);
    if (txt && txt[0]) {
        const char* p = strstr(txt, "\x01FI");
        if (p) {
            fitd_handle_coop_packet(p);
            *pNum = curNum - 1;
        }
    }
}

/* Evaluate dead/downed channel suppression & optional slow casualty IR beacon */
static bool fitd_channel_allowed_for_hp(float hp, int chIdx, bool* outSlowBeacon) {
    if (outSlowBeacon) *outSlowBeacon = false;
    if (hp > 0.0f) return true;
    switch (g_optDeadStrobeMode) {
        case 0:  return false; /* Turn Off All */
        case 1:  return true;  /* Keep On */
        case 2:  return (chIdx == CH_IR); /* Visible Off, Keep IR */
        case 3:  if (chIdx == CH_IR) { if (outSlowBeacon) *outSlowBeacon = true; return true; }
                 return false;
        default: return false;
    }
}

static void render_helmet_strobes(const uint8_t* renderer) {
    if (!g_cameraReady || !renderer) return;
    if (!g_ppGameClient || !*g_ppGameClient || !g_pHumanClientList) return;
    if (g_api && g_api->GetGameState() != g_stateRunning) return;
    if (g_offListHead < 0 || g_offListNext < 0 || g_offListOwner < 0) return;

    bool isReplaying = fitd_is_replaying();
    int32_t nowMs    = fitd_get_game_time_ms();
    bool effIrMaster  = g_missionIrOn;
    bool effVisMaster = g_missionVisOn;
    if (isReplaying && g_fitdPlayHasData) {
        fitd_replay_eval_state(nowMs, 0u, 0x07u, &effIrMaster, &effVisMaster, NULL);
    }
    bool anyMasterOn = effIrMaster || effVisMaster;
    if (!anyMasterOn && !g_uiOpen) return;

    const uint8_t* gameClient = (const uint8_t*)(*g_ppGameClient);
    const void* selectedHuman = (g_ppGameInput && *g_ppGameInput && g_fnGetSelectedHuman)
                                    ? g_fnGetSelectedHuman(*g_ppGameInput)
                                    : NULL;

    /* Pass 1: Walk Human_Client::typeList to gather candidates & check NVG presence */
    const uint8_t* list = (const uint8_t*)g_pHumanClientList;
    const uint8_t* end  = *(const uint8_t* const*)(list + g_offListHead);
    const uint8_t* it   = *(const uint8_t* const*)(list + g_offListNext);

    const uint8_t* humans[MAX_RENDER_HUMANS];
    int humanCount = 0;
    bool anyFriendlyHasNvg = false;

    for (int guard = 0; it && it != end && guard < 512; ++guard) {
        const uint8_t* h = *(const uint8_t* const*)(it + g_offListOwner);
        it = *(const uint8_t* const*)(it + g_offListNext);
        if (!h) continue;

        int32_t hType = (int32_t)g_humanGoodGuy;
        if (g_offEntTemplate >= 0 && g_offHumanTmplType >= 0) {
            const uint8_t* tmpl = *(const uint8_t* const*)(h + g_offEntTemplate);
            if (tmpl) hType = *(const int32_t*)(tmpl + g_offHumanTmplType);
        }

        float hp = (g_offEntHealth >= 0) ? *(const float*)(h + g_offEntHealth) : 100.0f;
        bool isFriendly = (hType == (int32_t)g_humanGoodGuy);

        if (isFriendly && hp > 0.0f) {
            bool hasNvg = false;
            if (g_offHumanHasNvg >= 0 && *(const uint8_t*)(h + g_offHumanHasNvg)) hasNvg = true;
            if (g_offHumanHasPermNvg >= 0 && *(const uint8_t*)(h + g_offHumanHasPermNvg)) hasNvg = true;
            if (g_offHumanHasScopeNvg >= 0 && *(const uint8_t*)(h + g_offHumanHasScopeNvg)) hasNvg = true;
            if (hasNvg) anyFriendlyHasNvg = true;
        }

        if (selectedHuman && (const void*)h == selectedHuman) {
            uint32_t eid = (g_offEntId >= 0) ? *(const uint32_t*)(h + g_offEntId) : 0u;
            if (eid != 0u && eid != g_lastGameSelEntId) {
                g_lastGameSelEntId = eid;
                g_uiPinnedEntId    = eid;
            }
        }

        if (g_optFriendlyOnly && !isFriendly) continue;
        /* Physical 3D modules stay attached to dead/downed helmets; only their light turns off below! */
        if (g_optHideInFow && g_offEntHiddenFow >= 0 && *(const uint8_t*)(h + g_offEntHiddenFow)) continue;

        if (humanCount < MAX_RENDER_HUMANS) {
            humans[humanCount++] = h;
        }
    }

    /* Check map night state & NVG render state once per frame */
    bool nightMission = false;
    if (renderer && g_offRenMap >= 0 && g_offRenMapNight >= 0) {
        nightMission = (*(const uint8_t*)(renderer + g_offRenMap + g_offRenMapNight)) != 0;
    }
    if (!nightMission && gameClient && g_offGcIsNight >= 0) {
        nightMission = (*(const uint8_t*)(gameClient + g_offGcIsNight)) != 0;
    }
    bool nvgRenderOn = true;
    if (renderer && g_offRenOpts >= 0 && g_offRenOptsNvg >= 0) {
        nvgRenderOn = (*(const uint8_t*)(renderer + g_offRenOpts + g_offRenOptsNvg)) != 0;
    }
    g_liveStrobeEnv = get_active_strobe_env(nightMission, nvgRenderOn);

    /* Extract camera basis vectors once for tangent -> screen-angle projection */
    Vec3 camRight = vec3_norm((Vec3){ g_sceneView.m[0], g_sceneView.m[1], g_sceneView.m[2] });
    Vec3 camUp    = vec3_norm((Vec3){ g_sceneView.m[4], g_sceneView.m[5], g_sceneView.m[6] });

    double timeSec = get_strobe_clock_sec(gameClient);
    ResolvedStrobe strobes[MAX_RENDER_STROBES];
    int strobeCount = 0;

    for (int i = 0; i < humanCount; ++i) {
        const uint8_t* h = humans[i];
        uint32_t entId = (g_offEntId >= 0) ? *(const uint32_t*)(h + g_offEntId) : (uint32_t)(i + 1);
        bool isSel = (g_uiPinnedEntId != 0u && entId == g_uiPinnedEntId);

        char unitKey[64];
        extract_human_unit_key(h, entId, unitKey, sizeof(unitKey));
        const UnitProfile* up = find_unit_profile(unitKey);

        HumanHelmetMount mount;
        if (!resolve_human_helmet_mounts(renderer, h, isSel, &mount) || !mount.valid) {
            continue;
        }

        uint32_t teamCol  = (g_offHumanColorIdx >= 0) ? *(const uint32_t*)(h + g_offHumanColorIdx) : 0u;
        float    hp       = (g_offEntHealth >= 0) ? *(const float*)(h + g_offEntHealth) : 100.0f;
        uint8_t  unitMask = up ? up->chMask : CH_ALL_MASK;
        bool     irMasterUnit  = effIrMaster;
        bool     visMasterUnit = effVisMaster;
        if (isReplaying && g_fitdPlayHasData) {
            fitd_replay_eval_state(nowMs, entId, unitMask, &irMasterUnit, &visMasterUnit, &unitMask);
        }
        int      visPol   = (up && up->visSlotPolicy >= 0) ? up->visSlotPolicy : g_optVisSlotPolicy;

        for (int c = 0; c < CH_COUNT; ++c) {
            if (IS_VEST_CHANNEL(c) ? !mount.vestValid : !mount.helmetValid) continue;
            if ((unitMask & (1u << c)) == 0u) continue;
            if (mount.phys[c].skinDisabled) continue;
            bool slowBeacon = false;
            if (!fitd_channel_allowed_for_hp(hp, c, &slowBeacon)) continue;

            /* Light behavior, pattern, color & intensity bind to Unit (or Global). */
            const StrobeChannel* cfg = (up && up->chCustom[c]) ? &up->chCfg[c] : &g_ch[c];
            bool usesIrMaster = (c == CH_IR) || (IS_VEST_CHANNEL(c) && cfg->condMode == COND_NIGHT_NVG);
            bool missionMaster = usesIrMaster ? irMasterUnit : visMasterUnit;
            if (!missionMaster) continue;
            StrobeLightProfile lp;
            bool isVisMode = false;
            if (!resolve_channel_light_profile(cfg, c, nightMission, nvgRenderOn, anyFriendlyHasNvg, &lp, &isVisMode)) {
                continue;
            }
            if (slowBeacon) {
                lp.pattern = PATTERN_SINGLE_BLINK;
                lp.freqHz  = 0.50f;
            }

            if (c == CH_VIS2) {
                if (visPol == VIS_POLICY_FORCE_1) continue;
                if (visPol == VIS_POLICY_AUTO && mount.autoVisCount < 2) continue;
            }

            float pulse = evaluate_light_profile_intensity(&lp, c, timeSec, entId, teamCol);
            if (pulse <= 0.002f) continue;

            /* Pass 2 (post-NVG RenderSceneUI):
             *   - Visible mode 3D modules stay 100% inside Pass 1A/1B/1C/1D (1:1 3D-bound light).
             *   - IR mode (Night+NVG) 3D modules ALSO emit authentic post-NVG white-hot phosphor
             *     overexposure + tube halo + diffraction starburst anchored 1:1 to their 3D LED die
             *     (`sf.lightWorldPos`) with smooth 3D facing attenuation (`faceVis`), just like real NVGs!
             *   - Light-Only (SHELL_NONE) & built-in strobes emit via Pass 2 as before. */
            const ResolvedPhysicalModule* phys = &mount.phys[c];
            if (phys->shellModel == SHELL_IR_PATCH) continue; /* Passive laser-cut IR patch renders crisply in Pass 1A only */
            bool skipIrShell = (c == CH_IR && mount.hasBuiltInStrobe && g_optAutoSkipBuiltIn && !phys->skinHasShell);
            bool hasPhysical3DShell = (!skipIrShell && phys->shellModel > SHELL_NONE && phys->shellModel < SHELL_COUNT);
            if (hasPhysical3DShell && isVisMode) continue;

            ShellWorldFrame sf;
            compute_shell_frame(&mount, c, &sf);
            Vec3 wp = hasPhysical3DShell
                ? vec3_add(sf.lightWorldPos, vec3_scale(sf.axisY, 0.002f))
                : vec3_add(mount.worldPos[c], vec3_scale(sf.axisY, 0.004f));
            Vec3 tangDir = sf.axisZ;
            if (is_occluded_by_world(gameClient, entId, g_sceneCamPos, wp)) continue;

            float effPulse    = pulse;
            int   shapeOut    = SHAPE_ROUND;
            float aspectOut   = 1.0f;
            float rotAngle    = ((float)((entId * 131u + (uint32_t)c * 47u) % 360u) * (PI_F / 180.0f)) * 0.25f +
                                phys->shapeAngleDeg * (PI_F / 180.0f);

            if (hasPhysical3DShell) {
                /* 3D module in IR mode: attenuate cleanly when module faces away behind helmet dome */
                Vec3 toCam = vec3_sub(g_sceneCamPos, wp);
                float dist = vec3_len(toCam);
                float ndv  = (dist > 1e-4f) ? vec3_dot(sf.axisY, vec3_scale(toCam, 1.0f / dist)) : 1.0f;
                float faceVis = (phys->shellModel == SHELL_VLITE)
                    ? clampf((ndv + 0.10f) / 0.35f, 0.0f, 1.0f)
                    : clampf((ndv + 0.35f) / 0.45f, 0.0f, 1.0f);
                if (faceVis <= 0.01f) continue;

                /* Subtle real-world NVG tube scintillation / IR flash shimmer */
                float shimmer = 0.94f + 0.06f * sinf((float)(timeSec * 47.0 + (double)(entId & 31u) * 1.37)) *
                                                cosf((float)(timeSec * 71.0 + (double)c * 2.19));
                effPulse = pulse * faceVis * shimmer;

                if (phys->shellModel == SHELL_VLITE || phys->shellModel == SHELL_GLOWSTICK) {
                    /* Align IR V-Lite / IR Glowstick NVG bloom strictly to its 3D tube screen projection */
                    float px   = vec3_dot(sf.axisZ, camRight);
                    float py   = vec3_dot(sf.axisZ, camUp);
                    float pLen = sqrtf(px * px + py * py);
                    rotAngle   = (pLen > 1e-4f) ? atan2f(py, px) : 0.0f;
                    shapeOut   = SHAPE_VLITE_BAR;
                    float baseAsp = (phys->shellModel == SHELL_GLOWSTICK)
                        ? clampf(3.20f * (sf.scaleVec.z / fmaxf(sf.scaleVec.x, 0.10f)), 1.4f, 4.5f)
                        : clampf(phys->shapeAspect, 1.2f, 3.0f);
                    aspectOut  = 1.0f + (baseAsp - 1.0f) * clampf(pLen, 0.0f, 1.0f);
                }
            }

            if (strobeCount >= MAX_RENDER_STROBES) break;

            strobes[strobeCount].worldPos     = wp;
            strobes[strobeCount].worldTangent = tangDir;
            strobes[strobeCount].lp           = lp;
            strobes[strobeCount].entityId     = entId;
            strobes[strobeCount].chIdx        = c;
            strobes[strobeCount].shape        = shapeOut;
            strobes[strobeCount].shapeAspect  = aspectOut;
            strobes[strobeCount].pulse        = effPulse;
            strobes[strobeCount].rotAngle     = rotAngle;
            strobes[strobeCount].isVisible    = isVisMode;
            ++strobeCount;
        }
    }

    if (strobeCount <= 0) return;
    if (!init_gl_resources()) return;

    /* Save OpenGL state completely */
    GLint     prevProg    = 0;
    GLint     prevVao     = 0;
    GLboolean prevBlend   = glIsEnabled(GL_BLEND);
    GLboolean prevDepth   = glIsEnabled(GL_DEPTH_TEST);
    GLboolean prevCull    = glIsEnabled(GL_CULL_FACE);
    GLboolean prevDMask   = GL_TRUE;
    GLint     prevSrcRGB  = GL_ONE, prevDstRGB = GL_ZERO;
    GLint     prevSrcA    = GL_ONE, prevDstA   = GL_ZERO;
    GLint     prevEqRGB   = GL_FUNC_ADD, prevEqA = GL_FUNC_ADD;

    glGetIntegerv(GL_CURRENT_PROGRAM,      &prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
    glGetBooleanv(GL_DEPTH_WRITEMASK,      &prevDMask);
    glGetIntegerv(GL_BLEND_SRC_RGB,        &prevSrcRGB);
    glGetIntegerv(GL_BLEND_DST_RGB,        &prevDstRGB);
    glGetIntegerv(GL_BLEND_SRC_ALPHA,      &prevSrcA);
    glGetIntegerv(GL_BLEND_DST_ALPHA,      &prevDstA);
    glGetIntegerv(GL_BLEND_EQUATION_RGB,   &prevEqRGB);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &prevEqA);

    glEnable(GL_BLEND);
    g_gl.BlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    g_gl.BlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);

    g_gl.UseProgram(g_gl.prog);
    g_gl.BindVertexArray(g_gl.vao);

    g_gl.UniformMatrix4fv(g_gl.uView, 1, GL_FALSE, g_sceneView.m);
    g_gl.UniformMatrix4fv(g_gl.uProj, 1, GL_FALSE, g_sceneProj.m);
    g_gl.Uniform3f(g_gl.uCamRight, camRight.x, camRight.y, camRight.z);
    g_gl.Uniform3f(g_gl.uCamUp,    camUp.x,    camUp.y,    camUp.z);

    for (int i = 0; i < strobeCount; ++i) {
        const ResolvedStrobe*     s = &strobes[i];
        const StrobeLightProfile* c = &s->lp;

        float dist      = vec3_len(vec3_sub(s->worldPos, g_sceneCamPos));
        float baseHalf  = 0.28f * c->glowSize;
        float minZoomH  = dist * 0.0115f * c->glowSize;
        float halfSize  = (minZoomH > baseHalf) ? minZoomH : baseHalf;
        float coreRadN  = clampf(0.082f * (c->coreSize / (c->glowSize > 0.25f ? c->glowSize : 0.25f)), 0.02f, 0.45f);

        g_gl.Uniform3f(g_gl.uWorldPos, s->worldPos.x, s->worldPos.y, s->worldPos.z);
        g_gl.Uniform1f(g_gl.uHalfSize, halfSize);
        g_gl.Uniform3f(g_gl.uColor,
                       (float)c->colorR / 255.0f,
                       (float)c->colorG / 255.0f,
                       (float)c->colorB / 255.0f);
        g_gl.Uniform4f(g_gl.uParams0,
                       s->pulse,
                       c->coreIntensityPct  * 0.01f,
                       c->glowIntensityPct  * 0.01f,
                       c->flareIntensityPct * 0.01f);
        g_gl.Uniform4f(g_gl.uParams1,
                       coreRadN,
                       c->masterBrightPct * 0.01f,
                       s->rotAngle,
                       (float)s->shape);
        g_gl.Uniform4f(g_gl.uParams2,
                       s->shapeAspect,
                       s->isVisible ? 1.0f : 0.0f,
                       0.0f, 0.0f);

        glDrawArrays(GL_TRIANGLES, 0, 6);
    }

    /* Restore OpenGL state */
    g_gl.BindVertexArray((GLuint)prevVao);
    g_gl.UseProgram((GLuint)prevProg);
    g_gl.BlendEquationSeparate((GLenum)prevEqRGB, (GLenum)prevEqA);
    g_gl.BlendFuncSeparate((GLenum)prevSrcRGB, (GLenum)prevDstRGB, (GLenum)prevSrcA, (GLenum)prevDstA);
    if (!prevBlend) glDisable(GL_BLEND); else glEnable(GL_BLEND);
    if (prevDepth)  glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    glDepthMask(prevDMask);
    if (prevCull)   glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
}

/* =========================================================================
 * Pass 1: Depth-Tested 1:1 3D Physical Module Shells (RenderSceneSolid Post)
 *
 * Draws physical V-Lite / HEL-STAR 6 / MS-2000(M) meshes directly into DK2's
 * live scene color+depth FBO right after RenderSceneSolid so they:
 *   1. Occlude naturally via hardware Z-buffer against helmets, walls & roofs
 *   2. Receive authentic DK2 NVG LUT, film grain, color grading & FXAA
 *   3. Stay mounted even when lights are switched OFF or set to Shell Only
 *   4. Illuminate internally in exact sync with the channel's pulse & RGB
 * ========================================================================= */

typedef struct ResolvedShell {
    ShellWorldFrame        frame;
    ResolvedPhysicalModule phys; /* Helmet-Skin (or Global) 3D model, body color & transform */
    StrobeLightProfile     lp;   /* Resolved active environment light color & behavior */
    int                    chIdx;
    float                  pulse;
    float                  domeRadius;
    bool                   isVisible;
} ResolvedShell;

static void render_helmet_shells(const uint8_t* renderer) {
    if (!g_cameraReady || !renderer) return;
    if (!g_ppGameClient || !*g_ppGameClient || !g_pHumanClientList) return;
    if (g_api && g_api->GetGameState() != g_stateRunning) return;
    if (g_offListHead < 0 || g_offListNext < 0 || g_offListOwner < 0) return;

    const uint8_t* gameClient = (const uint8_t*)(*g_ppGameClient);
    const void* selectedHuman = (g_ppGameInput && *g_ppGameInput && g_fnGetSelectedHuman)
                                    ? g_fnGetSelectedHuman(*g_ppGameInput)
                                    : NULL;

    /* Walk Human_Client::typeList */
    const uint8_t* list = (const uint8_t*)g_pHumanClientList;
    const uint8_t* end  = *(const uint8_t* const*)(list + g_offListHead);
    const uint8_t* it   = *(const uint8_t* const*)(list + g_offListNext);

    const uint8_t* humans[MAX_RENDER_HUMANS];
    int  humanCount        = 0;
    bool anyFriendlyHasNvg = false;
    g_uiSquadCount = 0;

    for (int guard = 0; it && it != end && guard < 512; ++guard) {
        const uint8_t* h = *(const uint8_t* const*)(it + g_offListOwner);
        it = *(const uint8_t* const*)(it + g_offListNext);
        if (!h) continue;

        int32_t hType = (int32_t)g_humanGoodGuy;
        if (g_offEntTemplate >= 0 && g_offHumanTmplType >= 0) {
            const uint8_t* tmpl = *(const uint8_t* const*)(h + g_offEntTemplate);
            if (tmpl) hType = *(const int32_t*)(tmpl + g_offHumanTmplType);
        }

        float hp = (g_offEntHealth >= 0) ? *(const float*)(h + g_offEntHealth) : 100.0f;
        bool isFriendly = (hType == (int32_t)g_humanGoodGuy);
        uint32_t hEntId = (g_offEntId >= 0) ? *(const uint32_t*)(h + g_offEntId) : 0u;

        if (isFriendly && hp > 0.0f) {
            bool hasNvg = false;
            if (g_offHumanHasNvg >= 0 && *(const uint8_t*)(h + g_offHumanHasNvg)) hasNvg = true;
            if (g_offHumanHasPermNvg >= 0 && *(const uint8_t*)(h + g_offHumanHasPermNvg)) hasNvg = true;
            if (g_offHumanHasScopeNvg >= 0 && *(const uint8_t*)(h + g_offHumanHasScopeNvg)) hasNvg = true;
            if (hasNvg) anyFriendlyHasNvg = true;
        }
        if (isFriendly && hEntId != 0u && g_uiSquadCount < 16) {
            g_uiSquadEntIds[g_uiSquadCount++] = hEntId;
        }

        if (selectedHuman && (const void*)h == selectedHuman && hEntId != 0u) {
            if (hEntId != g_lastGameSelEntId) {
                g_lastGameSelEntId = hEntId;
                g_uiPinnedEntId    = hEntId;
            }
        }

        if (g_optFriendlyOnly && !isFriendly) continue;
        /* Physical 3D modules stay attached to dead/downed helmets; only their light turns off below! */
        if (g_optHideInFow && g_offEntHiddenFow >= 0 && *(const uint8_t*)(h + g_offEntHiddenFow)) continue;

        if (humanCount < MAX_RENDER_HUMANS) {
            humans[humanCount++] = h;
        }
    }

    /* Keep Live Editor target pinned to a valid friendly operator even in Planning Mode! */
    bool pinnedValid = false;
    for (int si = 0; si < g_uiSquadCount; ++si) {
        if (g_uiSquadEntIds[si] == g_uiPinnedEntId) { pinnedValid = true; break; }
    }
    if (!pinnedValid) {
        g_uiPinnedEntId = (g_uiSquadCount > 0) ? g_uiSquadEntIds[0] : 0u;
    }
    bool selFound = false;
    for (int i = 0; i < humanCount; ++i) {
        const uint8_t* h = humans[i];
        uint32_t eid = (g_offEntId >= 0) ? *(const uint32_t*)(h + g_offEntId) : (uint32_t)(i + 1);
        if (g_uiPinnedEntId != 0u && eid == g_uiPinnedEntId) {
            selFound                   = true;
            g_selInfo.hasSelected      = true;
            g_selInfo.entityId         = eid;
            g_selInfo.unitIsPersistent = extract_human_unit_key(h, eid, g_selInfo.unitKey, sizeof(g_selInfo.unitKey));
            g_selInfo.unitChMask       = get_unit_ch_mask_by_key(g_selInfo.unitKey);
            break;
        }
    }
    if (!selFound) g_selInfo.hasSelected = false;

    bool nightMission = false;
    if (renderer && g_offRenMap >= 0 && g_offRenMapNight >= 0) {
        nightMission = (*(const uint8_t*)(renderer + g_offRenMap + g_offRenMapNight)) != 0;
    }
    if (!nightMission && gameClient && g_offGcIsNight >= 0) {
        nightMission = (*(const uint8_t*)(gameClient + g_offGcIsNight)) != 0;
    }
    bool nvgRenderOn = true;
    if (renderer && g_offRenOpts >= 0 && g_offRenOptsNvg >= 0) {
        nvgRenderOn = (*(const uint8_t*)(renderer + g_offRenOpts + g_offRenOptsNvg)) != 0;
    }
    g_liveStrobeEnv = get_active_strobe_env(nightMission, nvgRenderOn);

    double timeSec = get_strobe_clock_sec(gameClient);
    ResolvedShell shells[MAX_RENDER_STROBES];
    int shellCount = 0;

    for (int i = 0; i < humanCount; ++i) {
        const uint8_t* h = humans[i];
        uint32_t entId = (g_offEntId >= 0) ? *(const uint32_t*)(h + g_offEntId) : (uint32_t)(i + 1);
        bool isSel = (g_uiPinnedEntId != 0u && entId == g_uiPinnedEntId);

        char unitKey[64];
        extract_human_unit_key(h, entId, unitKey, sizeof(unitKey));
        const UnitProfile* up = find_unit_profile(unitKey);

        HumanHelmetMount mount;
        if (!resolve_human_helmet_mounts(renderer, h, isSel, &mount) || !mount.valid) {
            continue;
        }

        uint32_t teamCol  = (g_offHumanColorIdx >= 0) ? *(const uint32_t*)(h + g_offHumanColorIdx) : 0u;
        float    hp       = (g_offEntHealth >= 0) ? *(const float*)(h + g_offEntHealth) : 100.0f;
        uint8_t  unitMask = up ? up->chMask : CH_ALL_MASK;
        bool     irMasterUnit  = g_missionIrOn;
        bool     visMasterUnit = g_missionVisOn;
        if (fitd_is_replaying() && g_fitdPlayHasData) {
            fitd_replay_eval_state(fitd_get_game_time_ms(), entId, unitMask, &irMasterUnit, &visMasterUnit, &unitMask);
        }
        int      visPol   = (up && up->visSlotPolicy >= 0) ? up->visSlotPolicy : g_optVisSlotPolicy;

        for (int c = 0; c < CH_COUNT; ++c) {
            if (IS_VEST_CHANNEL(c) ? !mount.vestValid : !mount.helmetValid) continue;
            if ((unitMask & (1u << c)) == 0u) continue;
            const StrobeChannel* cfg = (up && up->chCustom[c]) ? &up->chCfg[c] : &g_ch[c];
            if (!cfg->enabled) continue;
            const ResolvedPhysicalModule* phys = &mount.phys[c];
            if (phys->skinDisabled) continue;
            if (phys->shellModel <= SHELL_NONE || phys->shellModel >= SHELL_COUNT) continue;
            if (c == CH_IR && mount.hasBuiltInStrobe && g_optAutoSkipBuiltIn && !phys->skinHasShell) continue;

            if (c == CH_VIS2) {
                if (visPol == VIS_POLICY_FORCE_1) continue;
                if (visPol == VIS_POLICY_AUTO && mount.autoVisCount < 2) continue;
            }

            if (shellCount >= MAX_RENDER_STROBES) break;

            bool usesIrMaster = (c == CH_IR) || (cfg->condMode == COND_NIGHT_NVG);
            bool missionMaster = usesIrMaster ? irMasterUnit : visMasterUnit;
            bool slowBeacon = false;
            bool allowEmit = fitd_channel_allowed_for_hp(hp, c, &slowBeacon);
            StrobeLightProfile lp;
            bool isVisMode = false;
            float pulse = 0.0f;
            if (phys->shellModel == SHELL_IR_PATCH) {
                /* Passive laser-cut SOLAS IR Velcro patch: subdued warm-silver vinyl in daylight,
                 * steady crisp retro-reflective IR blaze whenever viewed through NVGs (no battery toggle needed!). */
                if (c == CH_IR) {
                    int env = get_active_strobe_env(nightMission, nvgRenderOn);
                    lp        = cfg->envProf[env];
                    isVisMode = (env != STROBE_ENV_NIGHT_NVG);
                    if (env == STROBE_ENV_NIGHT_NVG && !(g_optRequireNvgEqp && !anyFriendlyHasNvg)) {
                        pulse = 1.0f;
                    } else if (lp.enabled && allowEmit && missionMaster) {
                        pulse = evaluate_light_profile_intensity(&lp, c, timeSec, entId, teamCol);
                    }
                } else {
                    copy_channel_to_light_profile(cfg, &lp);
                    isVisMode = (cfg->condMode != COND_NIGHT_NVG);
                    if (cfg->condMode == COND_NIGHT_NVG) {
                        if (is_channel_cond_met(COND_NIGHT_NVG, nightMission, nvgRenderOn, anyFriendlyHasNvg)) {
                            pulse = 1.0f;
                        }
                    } else if (allowEmit && missionMaster &&
                               is_channel_cond_met(cfg->condMode, nightMission, nvgRenderOn, anyFriendlyHasNvg)) {
                        pulse = evaluate_light_profile_intensity(&lp, c, timeSec, entId, teamCol);
                    }
                }
            } else if (c == CH_IR) {
                int env = get_active_strobe_env(nightMission, nvgRenderOn);
                lp        = cfg->envProf[env];
                isVisMode = (env != STROBE_ENV_NIGHT_NVG);
                if (slowBeacon) {
                    lp.pattern = PATTERN_SINGLE_BLINK;
                    lp.freqHz  = 0.50f;
                }
                if (allowEmit && missionMaster && lp.enabled &&
                    !(env == STROBE_ENV_NIGHT_NVG && g_optRequireNvgEqp && !anyFriendlyHasNvg)) {
                    pulse = evaluate_light_profile_intensity(&lp, c, timeSec, entId, teamCol);
                }
            } else {
                copy_channel_to_light_profile(cfg, &lp);
                isVisMode = (cfg->condMode != COND_NIGHT_NVG);
                if (allowEmit && missionMaster && is_channel_cond_met(cfg->condMode, nightMission, nvgRenderOn, anyFriendlyHasNvg)) {
                    pulse = evaluate_light_profile_intensity(&lp, c, timeSec, entId, teamCol);
                }
            }

            compute_shell_frame(&mount, c, &shells[shellCount].frame);
            shells[shellCount].phys      = *phys;
            shells[shellCount].lp        = lp;
            shells[shellCount].chIdx      = c;
            shells[shellCount].pulse      = pulse;
            shells[shellCount].domeRadius = (mount.domeRadius > 0.05f) ? mount.domeRadius : 0.115f;
            shells[shellCount].isVisible  = isVisMode;
            ++shellCount;
        }
    }

    if (shellCount <= 0) return;
    if (!init_gl_resources() || !g_gl.shellReady) return;

    /* Save OpenGL state completely */
    GLint     prevProg      = 0;
    GLint     prevVao       = 0;
    GLint     prevVbo       = 0;
    GLint     prevDFunc     = GL_LESS;
    GLint     prevCullMode  = GL_BACK;
    GLint     prevFrontFace = GL_CCW;
    GLint     prevSrcRgb    = GL_ONE;
    GLint     prevDstRgb    = GL_ZERO;
    GLint     prevSrcAlpha  = GL_ONE;
    GLint     prevDstAlpha  = GL_ZERO;
    GLint     prevEqRgb     = GL_FUNC_ADD;
    GLint     prevEqAlpha   = GL_FUNC_ADD;
    GLint     prevActiveTex = GL_TEXTURE0;
    GLboolean prevBlend     = glIsEnabled(GL_BLEND);
    GLboolean prevDepth     = glIsEnabled(GL_DEPTH_TEST);
    GLboolean prevCull      = glIsEnabled(GL_CULL_FACE);
    GLboolean prevDMask     = GL_TRUE;
    GLboolean prevCMask[4]  = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };

    glGetIntegerv(GL_CURRENT_PROGRAM,      &prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevVbo);
    glGetIntegerv(GL_DEPTH_FUNC,           &prevDFunc);
    glGetIntegerv(GL_CULL_FACE_MODE,       &prevCullMode);
    glGetIntegerv(GL_FRONT_FACE,           &prevFrontFace);
    glGetIntegerv(GL_BLEND_SRC_RGB,        &prevSrcRgb);
    glGetIntegerv(GL_BLEND_DST_RGB,        &prevDstRgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA,      &prevSrcAlpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA,      &prevDstAlpha);
    glGetIntegerv(GL_BLEND_EQUATION_RGB,   &prevEqRgb);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &prevEqAlpha);
    glGetIntegerv(GL_ACTIVE_TEXTURE,       &prevActiveTex);
    glGetBooleanv(GL_DEPTH_WRITEMASK,      &prevDMask);
    glGetBooleanv(GL_COLOR_WRITEMASK,      prevCMask);

    /* Dynamically discover DK2's live `uniforms` UBO slot & `inTex7` shadow map unit
     * from the scene program just executed in RenderSceneSolid! */
    float hasSceneUbo  = 0.0f;
    float hasShadowMap = 0.0f;
    GLint shadowTexUnit = 7;
    if (g_gl.shellUniformsBlockIdx != GL_INVALID_INDEX && g_gl.GetIntegeri_v) {
        GLuint uboSlot = g_gl.shellBoundUboSlot;
        if (prevProg > 0 && g_gl.GetUniformBlockIndex && g_gl.GetActiveUniformBlockiv) {
            GLuint prevBlock = g_gl.GetUniformBlockIndex((GLuint)prevProg, "uniforms");
            if (prevBlock != GL_INVALID_INDEX) {
                GLint binding = 0;
                g_gl.GetActiveUniformBlockiv((GLuint)prevProg, prevBlock, GL_UNIFORM_BLOCK_BINDING, &binding);
                if (binding >= 0 && binding < 16) {
                    uboSlot = (GLuint)binding;
                }
            }
        }
        if (uboSlot != g_gl.shellBoundUboSlot && g_gl.UniformBlockBinding) {
            g_gl.UniformBlockBinding(g_gl.shellProg, g_gl.shellUniformsBlockIdx, uboSlot);
            g_gl.shellBoundUboSlot = uboSlot;
        }
        GLint boundUbo = 0;
        g_gl.GetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, uboSlot, &boundUbo);
        if (boundUbo > 0) {
            hasSceneUbo = 1.0f;
        }
    }
    if (hasSceneUbo > 0.5f && g_gl.ActiveTexture && g_gl.Uniform1i && g_gl.uShellShadowMap >= 0) {
        if (prevProg > 0 && g_gl.GetUniformiv) {
            GLint sLoc = g_gl.GetUniformLocation((GLuint)prevProg, "inTex7");
            if (sLoc >= 0) {
                GLint unit = 7;
                g_gl.GetUniformiv((GLuint)prevProg, sLoc, &unit);
                if (unit >= 0 && unit < 16) shadowTexUnit = unit;
            }
        }
        g_gl.ActiveTexture((GLenum)(GL_TEXTURE0 + shadowTexUnit));
        GLint boundShadowTex = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &boundShadowTex);
        if (boundShadowTex > 0) {
            GLint cmpMode = 0;
            glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, &cmpMode);
            if (cmpMode == GL_COMPARE_REF_TO_TEXTURE) {
                hasShadowMap = 1.0f;
            }
        }
        g_gl.ActiveTexture((GLenum)prevActiveTex);
    }

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    g_gl.UseProgram(g_gl.shellProg);
    g_gl.UniformMatrix4fv(g_gl.uShellView, 1, GL_FALSE, g_sceneView.m);
    g_gl.UniformMatrix4fv(g_gl.uShellProj, 1, GL_FALSE, g_sceneProj.m);
    g_gl.Uniform3f(g_gl.uShellCamPos, g_sceneCamPos.x, g_sceneCamPos.y, g_sceneCamPos.z);
    if (g_gl.Uniform1i && g_gl.uShellShadowMap >= 0) {
        g_gl.Uniform1i(g_gl.uShellShadowMap, shadowTexUnit);
    }

    if (g_patchAtlasDirty) {
        ir_patch_scan_all(&g_patchReg);
        ir_patch_upload_atlas_gl(&g_patchReg, &g_gl.patchAtlasTex);
        g_patchAtlasDirty = false;
        if (g_api) {
            g_api->Log("FitD: Hot-reloaded IR patches (%d total: %d built-in + %d custom from %d addon packs)",
                       g_patchReg.count, IR_PATCH_COUNT, g_patchReg.customCount, g_patchReg.addonPackCount);
        }
    }

    GLint patchTexUnit = (shadowTexUnit == 6) ? 5 : 6;
    GLint prevPatchTex = 0;
    bool  patchTexBound = false;
    if (g_gl.patchAtlasTex && g_gl.ActiveTexture && g_gl.Uniform1i && g_gl.uShellPatchAtlas >= 0) {
        g_gl.ActiveTexture((GLenum)(GL_TEXTURE0 + patchTexUnit));
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevPatchTex);
        glBindTexture(GL_TEXTURE_2D, g_gl.patchAtlasTex);
        g_gl.Uniform1i(g_gl.uShellPatchAtlas, patchTexUnit);
        patchTexBound = true;
    }

    float nightFactor = nightMission ? 1.0f : 0.0f;

    /* Pass 1A: Opaque polymer housings, hardware, PCBs, batteries, reflectors & internal LED dies */
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glDisable(GL_CULL_FACE);
    if (g_gl.uShellSceneFlags >= 0) {
        g_gl.Uniform4f(g_gl.uShellSceneFlags, hasSceneUbo, hasShadowMap, 0.0f, 0.0f);
    }

    int boundModel = -1;
    for (int i = 0; i < shellCount; ++i) {
        const ResolvedShell*          s = &shells[i];
        const StrobeLightProfile*     c = &s->lp;
        const ResolvedPhysicalModule* p = &s->phys;
        int m = p->shellModel;
        if (m <= SHELL_NONE || m >= SHELL_COUNT || g_gl.shellOpaqueCount[m] <= 0) continue;

        if (m != boundModel) {
            g_gl.BindVertexArray(g_gl.shellVao[m]);
            boundModel = m;
        }

        g_gl.Uniform3f(g_gl.uShellOrigin, s->frame.origin.x, s->frame.origin.y, s->frame.origin.z);
        g_gl.Uniform3f(g_gl.uShellAxisX,  s->frame.axisX.x,  s->frame.axisX.y,  s->frame.axisX.z);
        g_gl.Uniform3f(g_gl.uShellAxisY,  s->frame.axisY.x,  s->frame.axisY.y,  s->frame.axisY.z);
        g_gl.Uniform3f(g_gl.uShellAxisZ,  s->frame.axisZ.x,  s->frame.axisZ.y,  s->frame.axisZ.z);
        g_gl.Uniform3f(g_gl.uShellScale,  s->frame.scaleVec.x, s->frame.scaleVec.y, s->frame.scaleVec.z);
        g_gl.Uniform3f(g_gl.uShellBodyCol,
                       (float)p->shellColorR / 255.0f,
                       (float)p->shellColorG / 255.0f,
                       (float)p->shellColorB / 255.0f);
        g_gl.Uniform3f(g_gl.uShellLightCol,
                       (float)c->colorR / 255.0f,
                       (float)c->colorG / 255.0f,
                       (float)c->colorB / 255.0f);
        g_gl.Uniform4f(g_gl.uShellParams,
                       s->pulse,
                       nightFactor,
                       s->isVisible ? 1.0f : 0.0f,
                       (float)m);
        if (g_gl.uShellLightMetrics >= 0) {
            float master = clampf(c->masterBrightPct * 0.01f, 0.0f, 3.0f);
            g_gl.Uniform4f(g_gl.uShellLightMetrics,
                           c->coreIntensityPct * 0.01f * master,
                           c->glowIntensityPct * 0.01f * master,
                           0.0f,
                           c->coreSize);
        }
        if (g_gl.uShellPatchInfo >= 0) {
            g_gl.Uniform4f(g_gl.uShellPatchInfo,
                           (float)p->patchDesign,
                           (float)IR_PATCH_ATLAS_COLS,
                           (float)g_patchReg.atlasRows,
                           (float)get_patch_count());
        }
        if (g_gl.uShellPatchCurve >= 0) {
            if (m == SHELL_IR_PATCH && fabsf(p->patchCurvePct) > 0.5f) {
                float cf = clampf(p->patchCurvePct * 0.01f, -0.50f, 1.50f);
                if (IS_VEST_CHANNEL(s->chIdx)) {
                    float invR = 1.0f / 0.130f; /* Smooth cylindrical wrap for curved vests/pouches/shoulders */
                    g_gl.Uniform4f(g_gl.uShellPatchCurve, cf * invR, cf * invR * 0.35f, 1.0f, 0.0f);
                } else {
                    float invR = 1.0f / clampf(s->domeRadius, 0.085f, 0.160f); /* Exact spherical wrap matching helmet dome! */
                    g_gl.Uniform4f(g_gl.uShellPatchCurve, cf * invR, cf * invR, 1.0f, 0.0f);
                }
            } else {
                g_gl.Uniform4f(g_gl.uShellPatchCurve, 0.0f, 0.0f, 0.0f, 0.0f);
            }
        }

        glDrawArrays(GL_TRIANGLES, 0, g_gl.shellOpaqueCount[m]);
    }

    if (g_gl.uShellPatchCurve >= 0) {
        g_gl.Uniform4f(g_gl.uShellPatchCurve, 0.0f, 0.0f, 0.0f, 0.0f);
    }

    /* Pass 1B: Semi-translucent frosted silicone / smoked & clear polycarbonate optical domes
     * blended cleanly over the solid internal electronics rendered in Pass 1A! */
    glEnable(GL_BLEND);
    g_gl.BlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    g_gl.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    if (g_gl.uShellSceneFlags >= 0) {
        g_gl.Uniform4f(g_gl.uShellSceneFlags, hasSceneUbo, hasShadowMap, 1.0f, 0.0f);
    }

    boundModel = -1;
    for (int i = 0; i < shellCount; ++i) {
        const ResolvedShell*          s = &shells[i];
        const StrobeLightProfile*     c = &s->lp;
        const ResolvedPhysicalModule* p = &s->phys;
        int m = p->shellModel;
        if (m <= SHELL_NONE || m >= SHELL_COUNT || g_gl.shellTransCount[m] <= 0) continue;

        if (m != boundModel) {
            g_gl.BindVertexArray(g_gl.shellVao[m]);
            boundModel = m;
        }

        g_gl.Uniform3f(g_gl.uShellOrigin, s->frame.origin.x, s->frame.origin.y, s->frame.origin.z);
        g_gl.Uniform3f(g_gl.uShellAxisX,  s->frame.axisX.x,  s->frame.axisX.y,  s->frame.axisX.z);
        g_gl.Uniform3f(g_gl.uShellAxisY,  s->frame.axisY.x,  s->frame.axisY.y,  s->frame.axisY.z);
        g_gl.Uniform3f(g_gl.uShellAxisZ,  s->frame.axisZ.x,  s->frame.axisZ.y,  s->frame.axisZ.z);
        g_gl.Uniform3f(g_gl.uShellScale,  s->frame.scaleVec.x, s->frame.scaleVec.y, s->frame.scaleVec.z);
        g_gl.Uniform3f(g_gl.uShellBodyCol,
                       (float)p->shellColorR / 255.0f,
                       (float)p->shellColorG / 255.0f,
                       (float)p->shellColorB / 255.0f);
        g_gl.Uniform3f(g_gl.uShellLightCol,
                       (float)c->colorR / 255.0f,
                       (float)c->colorG / 255.0f,
                       (float)c->colorB / 255.0f);
        g_gl.Uniform4f(g_gl.uShellParams,
                       s->pulse,
                       nightFactor,
                       s->isVisible ? 1.0f : 0.0f,
                       (float)m);
        if (g_gl.uShellLightMetrics >= 0) {
            float master = clampf(c->masterBrightPct * 0.01f, 0.0f, 3.0f);
            g_gl.Uniform4f(g_gl.uShellLightMetrics,
                           c->coreIntensityPct * 0.01f * master,
                           c->glowIntensityPct * 0.01f * master,
                           0.0f,
                           c->coreSize);
        }

        glDrawArrays(GL_TRIANGLES, g_gl.shellTransStart[m], g_gl.shellTransCount[m]);
    }

    /* Pass 1C: 1:1 3D-Conforming Volumetric Bloom Shells (additive, hardware depth-tested!)
     * Expands ONLY the module's real 3D light-emitting surfaces (SMAT_TRANSLUCENT) along
     * their outward 3D normals so glow wraps tightly around curved V-Lites and optical domes
     * with ZERO angle detachment and full helmet/wall Z-buffer occlusion! */
    static const float k_bloomExpandBase[3] = { 0.0022f, 0.0075f, 0.0175f };
    static const float k_bloomLayerW[3]     = { 0.58f,   0.28f,   0.13f   };
    g_gl.BlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    g_gl.BlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
    glDepthMask(GL_FALSE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);

    boundModel = -1;
    for (int i = 0; i < shellCount; ++i) {
        const ResolvedShell*          s = &shells[i];
        const StrobeLightProfile*     c = &s->lp;
        const ResolvedPhysicalModule* p = &s->phys;
        int m = p->shellModel;
        if (m <= SHELL_NONE || m >= SHELL_COUNT || g_gl.shellTransCount[m] <= 0) continue;
        if (s->pulse <= 0.002f || c->glowIntensityPct <= 0.5f || c->masterBrightPct <= 0.5f) continue;

        if (m != boundModel) {
            g_gl.BindVertexArray(g_gl.shellVao[m]);
            boundModel = m;
        }

        float dist      = vec3_len(vec3_sub(s->frame.lightWorldPos, g_sceneCamPos));
        float distBoost = clampf(dist / 9.0f, 1.0f, 2.5f);
        float glowScale = clampf(c->glowSize, 0.20f, 2.50f) * distBoost;
        float master    = clampf(c->masterBrightPct * 0.01f, 0.0f, 3.0f);
        float coreMag   = c->coreIntensityPct * 0.01f * master;
        float glowMag   = c->glowIntensityPct * 0.01f * master;

        g_gl.Uniform3f(g_gl.uShellOrigin, s->frame.origin.x, s->frame.origin.y, s->frame.origin.z);
        g_gl.Uniform3f(g_gl.uShellAxisX,  s->frame.axisX.x,  s->frame.axisX.y,  s->frame.axisX.z);
        g_gl.Uniform3f(g_gl.uShellAxisY,  s->frame.axisY.x,  s->frame.axisY.y,  s->frame.axisY.z);
        g_gl.Uniform3f(g_gl.uShellAxisZ,  s->frame.axisZ.x,  s->frame.axisZ.y,  s->frame.axisZ.z);
        g_gl.Uniform3f(g_gl.uShellScale,  s->frame.scaleVec.x, s->frame.scaleVec.y, s->frame.scaleVec.z);
        g_gl.Uniform3f(g_gl.uShellLightCol,
                       (float)c->colorR / 255.0f,
                       (float)c->colorG / 255.0f,
                       (float)c->colorB / 255.0f);
        g_gl.Uniform4f(g_gl.uShellParams,
                       s->pulse,
                       nightFactor,
                       s->isVisible ? 1.0f : 0.0f,
                       (float)m);

        for (int ly = 0; ly < 3; ++ly) {
            if (g_gl.uShellSceneFlags >= 0) {
                g_gl.Uniform4f(g_gl.uShellSceneFlags, hasSceneUbo, hasShadowMap, 2.0f,
                               k_bloomExpandBase[ly] * glowScale);
            }
            if (g_gl.uShellLightMetrics >= 0) {
                g_gl.Uniform4f(g_gl.uShellLightMetrics, coreMag, glowMag, k_bloomLayerW[ly], c->coreSize);
            }
            glDrawArrays(GL_TRIANGLES, g_gl.shellTransStart[m], g_gl.shellTransCount[m]);
        }
    }

    /* Pass 1D: Depth-Tested Optical Starburst Flare (Flare-Only, ZERO 2D core/bar!)
     * Keeps realistic NVG diffraction spikes strictly locked to visible 3D LED dies
     * and smoothly occluded whenever the helmet dome faces away from the camera! */
    if (g_gl.ready && g_gl.prog && g_gl.vao) {
        Vec3 camRight = vec3_norm((Vec3){ g_sceneView.m[0], g_sceneView.m[1], g_sceneView.m[2] });
        Vec3 camUp    = vec3_norm((Vec3){ g_sceneView.m[4], g_sceneView.m[5], g_sceneView.m[6] });
        bool flareBound = false;

        for (int i = 0; i < shellCount; ++i) {
            const ResolvedShell*      s = &shells[i];
            const StrobeLightProfile* c = &s->lp;
            /* IR mode (!s->isVisible) renders its full post-NVG white-hot bloom + starburst flare in Pass 2;
             * Visible mode keeps depth-tested Pass 1D starburst flare inside RenderSceneSolid! */
            if (!s->isVisible) continue;
            if (s->pulse <= 0.002f || c->flareIntensityPct <= 1.0f || c->masterBrightPct <= 0.5f) continue;

            Vec3 toCam = vec3_sub(g_sceneCamPos, s->frame.lightWorldPos);
            float dist = vec3_len(toCam);
            if (dist < 1e-4f) continue;
            Vec3 viewDir = vec3_scale(toCam, 1.0f / dist);
            float ndv = vec3_dot(s->frame.axisY, viewDir);
            float faceVis = clampf((ndv + 0.12f) / 0.42f, 0.0f, 1.0f);
            if (faceVis <= 0.01f) continue;

            if (!flareBound) {
                glDisable(GL_CULL_FACE);
                glEnable(GL_DEPTH_TEST);
                glDepthMask(GL_FALSE);
                g_gl.UseProgram(g_gl.prog);
                g_gl.BindVertexArray(g_gl.vao);
                g_gl.UniformMatrix4fv(g_gl.uView, 1, GL_FALSE, g_sceneView.m);
                g_gl.UniformMatrix4fv(g_gl.uProj, 1, GL_FALSE, g_sceneProj.m);
                g_gl.Uniform3f(g_gl.uCamRight, camRight.x, camRight.y, camRight.z);
                g_gl.Uniform3f(g_gl.uCamUp,    camUp.x,    camUp.y,    camUp.z);
                flareBound = true;
            }

            /* Anchor flare 3mm above the 3D LED die along outward normal so Z-buffer clips cleanly */
            Vec3 fp = vec3_add(s->frame.lightWorldPos, vec3_scale(s->frame.axisY, 0.003f));
            float baseHalf = 0.24f * clampf(c->glowSize, 0.25f, 2.5f);
            float minZoomH = dist * 0.0105f * clampf(c->glowSize, 0.25f, 2.5f);
            float halfSize = (minZoomH > baseHalf) ? minZoomH : baseHalf;

            /* Linear color space inside RenderSceneSolid post! */
            float lr = powf(clampf((float)c->colorR / 255.0f, 0.0f, 1.0f), 2.2f);
            float lg = powf(clampf((float)c->colorG / 255.0f, 0.0f, 1.0f), 2.2f);
            float lb = powf(clampf((float)c->colorB / 255.0f, 0.0f, 1.0f), 2.2f);

            g_gl.Uniform3f(g_gl.uWorldPos, fp.x, fp.y, fp.z);
            g_gl.Uniform1f(g_gl.uHalfSize, halfSize);
            g_gl.Uniform3f(g_gl.uColor, lr, lg, lb);
            g_gl.Uniform4f(g_gl.uParams0,
                           s->pulse,
                           0.0f, /* NO detached 2D core */
                           0.0f, /* NO detached 2D glow */
                           c->flareIntensityPct * 0.01f * faceVis);
            g_gl.Uniform4f(g_gl.uParams1,
                           0.08f,
                           c->masterBrightPct * 0.01f,
                           0.0f,
                           (float)SHAPE_ROUND);
            g_gl.Uniform4f(g_gl.uParams2,
                           1.0f,
                           s->isVisible ? 1.0f : 0.0f,
                           0.0f, 0.0f);

            glDrawArrays(GL_TRIANGLES, 0, 6);
        }
    }

    /* Restore OpenGL state */
    g_gl.BindVertexArray((GLuint)prevVao);
    g_gl.BindBuffer(GL_ARRAY_BUFFER, (GLuint)prevVbo);
    g_gl.UseProgram((GLuint)prevProg);
    g_gl.BlendEquationSeparate((GLenum)prevEqRgb, (GLenum)prevEqAlpha);
    g_gl.BlendFuncSeparate((GLenum)prevSrcRgb, (GLenum)prevDstRgb, (GLenum)prevSrcAlpha, (GLenum)prevDstAlpha);
    glColorMask(prevCMask[0], prevCMask[1], prevCMask[2], prevCMask[3]);
    glDepthFunc((GLenum)prevDFunc);
    glDepthMask(prevDMask);
    glCullFace((GLenum)prevCullMode);
    glFrontFace((GLenum)prevFrontFace);
    if (patchTexBound && g_gl.ActiveTexture) {
        g_gl.ActiveTexture((GLenum)(GL_TEXTURE0 + patchTexUnit));
        glBindTexture(GL_TEXTURE_2D, (GLuint)prevPatchTex);
    }
    if (g_gl.ActiveTexture) g_gl.ActiveTexture((GLenum)prevActiveTex);
    if (prevDepth)  glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (prevBlend)  glEnable(GL_BLEND);      else glDisable(GL_BLEND);
    if (prevCull)   glEnable(GL_CULL_FACE);  else glDisable(GL_CULL_FACE);
}

/* =========================================================================
 * Safe Hooks (RenderSceneSolid, RenderSceneUI, RenderGame)
 * ========================================================================= */

static int hook_render_scene_solid_pre(DK2ML_Regs* regs, void* user) {
    (void)user;
    regs->scratch[0] = 0;
    const uint8_t* renderer = (const uint8_t*)DK2ML_Arg(regs, 0);
    if (renderer && g_ppRenderer && renderer == (const uint8_t*)(*g_ppRenderer) &&
        g_offRenCamera >= 0 && g_offCamMatView >= 0 && g_offCamMatProj >= 0) {
        const uint8_t* cam = renderer + g_offRenCamera;
        g_sceneView = *(const Mat4*)(cam + g_offCamMatView);
        g_sceneProj = *(const Mat4*)(cam + g_offCamMatProj);
        if (g_offCamPos >= 0) g_sceneCamPos = *(const Vec3*)(cam + g_offCamPos);
        g_cameraReady = true;
        regs->scratch[0] = (uint64_t)(uintptr_t)renderer;
    }
    return DK2ML_CALL_ORIGINAL;
}

static void hook_render_scene_solid_post(DK2ML_Regs* regs, void* user) {
    (void)user;
    if (!regs->scratch[0]) return;
    if (!wglGetCurrentContext()) return;
    render_helmet_shells((const uint8_t*)(uintptr_t)regs->scratch[0]);
}

static int hook_render_scene_ui_pre(DK2ML_Regs* regs, void* user) {
    (void)user;
    if (g_deferredReplayDraw) return DK2ML_CALL_ORIGINAL;
    const uint8_t* renderer = (const uint8_t*)DK2ML_Arg(regs, 0);
    if (renderer && g_ppRenderer && renderer == (const uint8_t*)(*g_ppRenderer)) {
        render_helmet_strobes(renderer);
    }
    return DK2ML_CALL_ORIGINAL;
}

static int hook_render_game_pre(DK2ML_Regs* regs, void* user) {
    (void)user;
    regs->scratch[0] = 0;
    if (g_deferredReplayDraw || !g_api || !g_api->IsReplaying || !g_api->IsReplaying()) {
        return DK2ML_CALL_ORIGINAL;
    }
    const uint8_t* renderer = (const uint8_t*)DK2ML_Arg(regs, 0);
    const int32_t* vp       = (const int32_t*)DK2ML_Arg(regs, 1);
    const uint8_t* cam      = (const uint8_t*)DK2ML_Arg(regs, 2);
    if (!renderer || !vp || !cam || !g_ppRenderer || renderer != (const uint8_t*)(*g_ppRenderer)) {
        return DK2ML_CALL_ORIGINAL;
    }
    if (vp[2] <= 0 || vp[3] <= 0 || !wglGetCurrentContext()) return DK2ML_CALL_ORIGINAL;

    GLint destFb = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &destFb);
    regs->scratch[0] = (uint64_t)(uintptr_t)renderer;
    regs->scratch[1] = (uint64_t)(uint32_t)destFb;
    regs->scratch[2] = ((uint64_t)(uint32_t)vp[0]) | (((uint64_t)(uint32_t)vp[1]) << 32);
    regs->scratch[3] = ((uint64_t)(uint32_t)vp[2]) | (((uint64_t)(uint32_t)vp[3]) << 32);

    if (g_offCamMatView >= 0 && g_offCamMatProj >= 0) {
        g_sceneView = *(const Mat4*)(cam + g_offCamMatView);
        g_sceneProj = *(const Mat4*)(cam + g_offCamMatProj);
        if (g_offCamPos >= 0) g_sceneCamPos = *(const Vec3*)(cam + g_offCamPos);
        g_cameraReady = true;
    }
    g_deferredReplayDraw = true;
    return DK2ML_CALL_ORIGINAL;
}

static void hook_render_game_post(DK2ML_Regs* regs, void* user) {
    (void)user;
    if (!regs->scratch[0]) return;
    if (wglGetCurrentContext() && init_gl_resources()) {
        GLint prevVp[4] = {0}, prevFb = 0;
        glGetIntegerv(GL_VIEWPORT, prevVp);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevFb);

        GLint outX = (GLint)(uint32_t)(regs->scratch[2] & 0xFFFFFFFFull);
        GLint outY = (GLint)(uint32_t)(regs->scratch[2] >> 32);
        GLint outW = (GLint)(uint32_t)(regs->scratch[3] & 0xFFFFFFFFull);
        GLint outH = (GLint)(uint32_t)(regs->scratch[3] >> 32);

        g_gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)regs->scratch[1]);
        glViewport(outX, outY, outW, outH);
        render_helmet_strobes((const uint8_t*)(uintptr_t)regs->scratch[0]);

        g_gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevFb);
        glViewport(prevVp[0], prevVp[1], prevVp[2], prevVp[3]);
    }
    g_deferredReplayDraw = false;
}

/* =========================================================================
 * Live In-Mission 3-Channel ImGui Editor Window (Tactical Emerald-Slate)
 * ========================================================================= */

#define IM_COL32(r,g,b,a) (((uint32_t)(a)<<24)|((uint32_t)(b)<<16)|((uint32_t)(g)<<8)|((uint32_t)(r)))

static Vec2 get_display_size(void) {
    Vec2 sz = { 1920.0f, 1080.0f };
    if (g_ppImGuiContext && *g_ppImGuiContext && g_offImGuiIo >= 0 && g_offImGuiDispSize >= 0) {
        const uint8_t* ctx = (const uint8_t*)(*g_ppImGuiContext);
        Vec2 d = *(const Vec2*)(ctx + g_offImGuiIo + g_offImGuiDispSize);
        if (d.x > 100.0f && d.y > 100.0f) return d;
    }
    return sz;
}

static bool get_mouse_pos_client(Vec2* outPos) {
    if (!g_api || !outPos) return false;
    HWND hwnd = (HWND)g_api->GetGameWindow();
    if (!hwnd) return false;
    POINT pt;
    if (!GetCursorPos(&pt)) return false;
    if (!ScreenToClient(hwnd, &pt)) return false;
    outPos->x = (float)pt.x;
    outPos->y = (float)pt.y;
    return true;
}

static bool pt_in_rect(Vec2 p, float x0, float y0, float x1, float y1) {
    return (p.x >= x0 && p.x <= x1 && p.y >= y0 && p.y <= y1);
}

static void ui_rect_filled(void* dl, float x0, float y0, float x1, float y1, uint32_t col, float rnd) {
    if (!g_fnAddRectFilled) return;
    Vec2 a = { x0, y0 }, b = { x1, y1 };
    g_fnAddRectFilled(dl, &a, &b, col, rnd, 0);
}

static void ui_rect(void* dl, float x0, float y0, float x1, float y1, uint32_t col, float rnd, float thick) {
    if (!g_fnAddRect) return;
    Vec2 a = { x0, y0 }, b = { x1, y1 };
    g_fnAddRect(dl, &a, &b, col, rnd, 0, thick);
}

static void ui_text(void* dl, float x, float y, uint32_t col, const char* txt) {
    if (!g_fnAddText4 || !txt) return;
    Vec2 p = { x, y };
    g_fnAddText4(dl, &p, col, txt, NULL);
}

static bool ui_button(void* dl, Vec2 mp, bool clicked, float x, float y, float w, float h,
                      const char* label, uint32_t bgNorm, uint32_t bgHov) {
    bool hov = pt_in_rect(mp, x, y, x + w, y + h);
    ui_rect_filled(dl, x, y, x + w, y + h, hov ? bgHov : bgNorm, 3.0f);
    ui_rect(dl, x, y, x + w, y + h, IM_COL32(115, 130, 145, 180), 3.0f, 1.0f);
    ui_text(dl, x + 8.0f, y + (h - 14.0f) * 0.5f, IM_COL32(238, 244, 248, 255), label);
    return (hov && clicked);
}

static bool ui_checkbox(void* dl, Vec2 mp, bool clicked, float x, float y, float w,
                        const char* label, bool* val) {
    float box = 15.0f;
    bool hov = pt_in_rect(mp, x, y, x + w, y + 20.0f);
    ui_rect_filled(dl, x, y + 2.0f, x + box, y + 2.0f + box,
                   *val ? IM_COL32(65, 195, 125, 255) : IM_COL32(42, 48, 56, 255), 3.0f);
    ui_rect(dl, x, y + 2.0f, x + box, y + 2.0f + box,
            hov ? IM_COL32(220, 245, 230, 255) : IM_COL32(120, 132, 145, 220), 3.0f, 1.0f);
    if (*val) {
        ui_rect_filled(dl, x + 3.5f, y + 5.5f, x + box - 3.5f, y + 2.0f + box - 3.5f,
                       IM_COL32(240, 255, 245, 255), 1.5f);
    }
    ui_text(dl, x + box + 8.0f, y + 2.0f,
            hov ? IM_COL32(255, 255, 255, 255) : IM_COL32(220, 228, 236, 255), label);
    if (hov && clicked) {
        *val = !(*val);
        save_settings_ini();
        return true;
    }
    return false;
}

static bool ui_slider_float(void* dl, Vec2 mp, bool lmbDown, bool lmbClicked, int id,
                            float x, float y, float w, const char* label, const char* valStr,
                            float* val, float vmin, float vmax) {
    ui_text(dl, x, y, IM_COL32(215, 224, 232, 255), label);
    ui_text(dl, x + w - 68.0f, y, IM_COL32(160, 240, 195, 255), valStr);

    float sy = y + 16.0f;
    float sh = 11.0f;
    bool hov = pt_in_rect(mp, x - 3.0f, sy - 3.0f, x + w + 3.0f, sy + sh + 3.0f);
    if (hov && lmbClicked) g_uiActiveSlider = id;

    bool changed = false;
    if (g_uiActiveSlider == id && lmbDown) {
        float t = clampf((mp.x - x) / w, 0.0f, 1.0f);
        float nv = vmin + t * (vmax - vmin);
        if (fabsf(nv - *val) > 1e-4f) {
            *val = nv;
            changed = true;
        }
    }

    float t = clampf((*val - vmin) / (vmax - vmin), 0.0f, 1.0f);
    ui_rect_filled(dl, x, sy + 2.0f, x + w, sy + sh - 2.0f, IM_COL32(36, 42, 50, 255), 3.0f);
    ui_rect_filled(dl, x, sy + 2.0f, x + w * t, sy + sh - 2.0f, IM_COL32(72, 198, 132, 255), 3.0f);
    float kx = x + w * t;
    ui_rect_filled(dl, kx - 5.0f, sy, kx + 5.0f, sy + sh,
                   (g_uiActiveSlider == id || hov) ? IM_COL32(245, 255, 248, 255) : IM_COL32(195, 215, 225, 255), 2.0f);
    return changed;
}

/* =========================================================================
 * Live 5-Point Surface Scanner: Snap & Auto-Wrap at Current Offset Position
 * ========================================================================= */

static bool snap_and_wrap_module_to_surface(int chIdx, ResolvedPhysicalModule* phys,
                                            char* outStatus, size_t statusCap) {
    if (!phys || chIdx < 0 || chIdx >= CH_COUNT || !g_selInfo.hasSelected) {
        if (outStatus && statusCap > 0) snprintf(outStatus, statusCap, "Select an operator in mission first.");
        return false;
    }

    bool isVest = IS_VEST_CHANNEL(chIdx);
    KhmMeshView views[MAX_COMP_MESH_PARTS];
    Vec3*       owned[MAX_COMP_MESH_PARTS];
    memset(owned, 0, sizeof(owned));
    int vCnt = 0;

    if (isVest) {
        for (int i = 0; i < g_selInfo.vestPartCount && vCnt < MAX_COMP_MESH_PARTS; ++i) {
            if (extract_vest_mesh_view(g_selInfo.vestPartFiles[i], g_selInfo.vestPartHashes[i],
                                       g_selInfo.vestPartSkinned[i], &views[vCnt], &owned[vCnt])) {
                ++vCnt;
            }
        }
    } else {
        for (int i = 0; i < g_selInfo.helmPartCount && vCnt < MAX_COMP_MESH_PARTS; ++i) {
            if (extract_khm_mesh_view(g_selInfo.helmPartFiles[i], g_selInfo.helmPartHashes[i],
                                      g_selInfo.helmPartSkinned[i], &views[vCnt], &owned[vCnt])) {
                ++vCnt;
            }
        }
    }

    if (vCnt <= 0) {
        if (outStatus && statusCap > 0) {
            snprintf(outStatus, statusCap, isVest ? "No 3D vest mesh found for this unit."
                                                  : "No 3D helmet mesh found for this unit.");
        }
        return false;
    }

    /* 1. Build base orthonormal frame (X0, Y0, Z0) identically to compute_shell_frame */
    Vec3 Y0 = vec3_norm(g_selInfo.scannedNormal[chIdx]);
    Vec3 rawZ0 = g_selInfo.scannedTangent[chIdx];
    Vec3 Z0 = vec3_sub(rawZ0, vec3_scale(Y0, vec3_dot(rawZ0, Y0)));
    if (vec3_len(Z0) < 1e-4f) {
        Vec3 alt = (fabsf(Y0.y) < 0.9f) ? (Vec3){ 0.0f, 1.0f, 0.0f } : (Vec3){ 1.0f, 0.0f, 0.0f };
        Z0 = vec3_cross(Y0, alt);
    }
    Z0 = vec3_norm(Z0);
    Vec3 X0 = vec3_norm(vec3_cross(Y0, Z0));
    Z0 = vec3_norm(vec3_cross(X0, Y0));

    /* Compute current module orientation (X_cur, Y_cur, Z_cur) so we preserve user's spin */
    Vec3 X_cur = X0, Y_cur = Y0, Z_cur = Z0;
    const float deg2rad = PI_F / 180.0f;
    if (fabsf(phys->shellYawDeg) > 0.01f) {
        float a = phys->shellYawDeg * deg2rad, c = cosf(a), s = sinf(a);
        Vec3 nx = vec3_add(vec3_scale(X_cur, c), vec3_scale(Z_cur, -s));
        Vec3 nz = vec3_add(vec3_scale(X_cur, s), vec3_scale(Z_cur,  c));
        X_cur = vec3_norm(nx); Z_cur = vec3_norm(nz);
    }
    if (fabsf(phys->shellPitchDeg) > 0.01f) {
        float a = phys->shellPitchDeg * deg2rad, c = cosf(a), s = sinf(a);
        Vec3 ny = vec3_add(vec3_scale(Y_cur, c), vec3_scale(Z_cur, -s));
        Vec3 nz = vec3_add(vec3_scale(Y_cur, s), vec3_scale(Z_cur,  c));
        Y_cur = vec3_norm(ny); Z_cur = vec3_norm(nz);
    }
    if (fabsf(phys->shellRollDeg) > 0.01f) {
        float a = phys->shellRollDeg * deg2rad, c = cosf(a), s = sinf(a);
        Vec3 nx = vec3_add(vec3_scale(X_cur, c), vec3_scale(Y_cur,  s));
        Vec3 ny = vec3_add(vec3_scale(X_cur,-s), vec3_scale(Y_cur,  c));
        X_cur = vec3_norm(nx); Y_cur = vec3_norm(ny);
    }

    /* 2. Current local position in Head / Spine1 bone space */
    Vec3 P_cur = {
        g_selInfo.scannedAnchor[chIdx].x + phys->upCm   * 0.01f,
        g_selInfo.scannedAnchor[chIdx].y + phys->sideCm * 0.01f,
        g_selInfo.scannedAnchor[chIdx].z - phys->fwdCm  * 0.01f
    };

    float domeR = clampf(g_selInfo.domeRadiusMm * 0.001f, 0.085f, 0.160f);
    Vec3 C_core;
    if (isVest) {
        C_core.x = clampf(P_cur.x, -0.04f, 0.22f);
        C_core.y = clampf(P_cur.y * 0.35f, -0.06f, 0.06f);
        C_core.z = 0.0f;
    } else {
        float cy = 0.5f * (views[0].bmin.y + views[0].bmax.y);
        if (fabsf(cy) < 0.03f) cy = 0.0f;
        float cz = 0.5f * (views[0].bmin.z + views[0].bmax.z);
        C_core.x = views[0].bmax.x - domeR;
        C_core.y = cy;
        C_core.z = cz;
    }

    Vec3 delta  = vec3_sub(P_cur, C_core);
    Vec3 rayDir = (vec3_len(delta) > 0.020f) ? vec3_norm(delta) : Y_cur;

    /* 3. Center surface raycast (with straight-normal fallback if radial skimmed edge) */
    Vec3  hitC = P_cur, hitNC = rayDir;
    float tC   = 0.0f;
    bool  hitOk = khm_raycast_outer_multi(views, vCnt, C_core, rayDir,
                                          isVest ? 0.025f : 0.035f,
                                          isVest ? 0.44f  : 0.35f,
                                          &hitC, &hitNC, &tC);
    if (!hitOk) {
        Vec3 fbOrig = vec3_sub(P_cur, vec3_scale(Y_cur, 0.15f));
        hitOk = khm_raycast_outer_multi(views, vCnt, fbOrig, Y_cur, 0.01f, 0.32f, &hitC, &hitNC, &tC);
        if (hitOk) {
            rayDir = Y_cur;
            C_core = fbOrig;
        }
    }

    if (!hitOk) {
        for (int i = 0; i < vCnt; ++i) free(owned[i]);
        if (outStatus && statusCap > 0) snprintf(outStatus, statusCap, "No surface hit here - move closer over gear.");
        return false;
    }

    if (vec3_dot(hitNC, rayDir) < 0.0f) hitNC = vec3_scale(hitNC, -1.0f);
    hitNC = vec3_norm(hitNC);

    /* 4. 4-point neighborhood probe around hitC for smooth normal & local curvature */
    Vec3 tanZ = vec3_sub(Z_cur, vec3_scale(rayDir, vec3_dot(Z_cur, rayDir)));
    if (vec3_len(tanZ) < 0.15f) {
        Vec3 prefUp = { 1.0f, 0.0f, 0.0f };
        tanZ = vec3_sub(prefUp, vec3_scale(rayDir, vec3_dot(prefUp, rayDir)));
        if (vec3_len(tanZ) < 0.15f) {
            Vec3 prefFwd = { 0.0f, 0.0f, -1.0f };
            tanZ = vec3_sub(prefFwd, vec3_scale(rayDir, vec3_dot(prefFwd, rayDir)));
        }
    }
    tanZ = vec3_norm(tanZ);
    Vec3 tanX = vec3_norm(vec3_cross(rayDir, tanZ));

    float domeRatio = isVest ? 1.00f : clampf(domeR / 0.125f, 0.78f, 1.15f);
    float sc  = clampf(phys->shellScale, 0.40f, 2.50f) * domeRatio;
    float lsc = clampf((phys->shellLengthScale > 0.05f) ? phys->shellLengthScale : 1.00f, 0.35f, 2.50f);
    float tsc = clampf((phys->shellThickScale  > 0.05f) ? phys->shellThickScale  : 1.00f, 0.35f, 2.50f);

    float dx = (phys->shellModel == SHELL_IR_PATCH) ? clampf(0.036f * sc * tsc, 0.014f, 0.050f) : 0.018f;
    float dz = (phys->shellModel == SHELL_IR_PATCH) ? clampf(0.021f * sc * lsc, 0.010f, 0.036f) : 0.018f;

    Vec3 pPX = hitC, pNX = hitC, pPZ = hitC, pNZ = hitC;
    float tTmp = 0.0f;
    bool okPX = false, okNX = false, okPZ = false, okNZ = false;
    const float maxStepCliff = 0.026f;

    if (!isVest) {
        Vec3 dPX = vec3_norm(vec3_sub(vec3_add(hitC, vec3_scale(tanX,  dx)), C_core));
        Vec3 dNX = vec3_norm(vec3_sub(vec3_add(hitC, vec3_scale(tanX, -dx)), C_core));
        Vec3 dPZ = vec3_norm(vec3_sub(vec3_add(hitC, vec3_scale(tanZ,  dz)), C_core));
        Vec3 dNZ = vec3_norm(vec3_sub(vec3_add(hitC, vec3_scale(tanZ, -dz)), C_core));
        okPX = khm_raycast_outer_multi(views, vCnt, C_core, dPX, 0.035f, 0.35f, &pPX, NULL, &tTmp) && (fabsf(tTmp - tC) < maxStepCliff);
        okNX = khm_raycast_outer_multi(views, vCnt, C_core, dNX, 0.035f, 0.35f, &pNX, NULL, &tTmp) && (fabsf(tTmp - tC) < maxStepCliff);
        okPZ = khm_raycast_outer_multi(views, vCnt, C_core, dPZ, 0.035f, 0.35f, &pPZ, NULL, &tTmp) && (fabsf(tTmp - tC) < maxStepCliff);
        okNZ = khm_raycast_outer_multi(views, vCnt, C_core, dNZ, 0.035f, 0.35f, &pNZ, NULL, &tTmp) && (fabsf(tTmp - tC) < maxStepCliff);
    } else {
        float backPull = clampf(tC, 0.08f, 0.24f);
        Vec3 oPX = vec3_sub(vec3_add(hitC, vec3_scale(tanX,  dx)), vec3_scale(rayDir, backPull));
        Vec3 oNX = vec3_sub(vec3_add(hitC, vec3_scale(tanX, -dx)), vec3_scale(rayDir, backPull));
        Vec3 oPZ = vec3_sub(vec3_add(hitC, vec3_scale(tanZ,  dz)), vec3_scale(rayDir, backPull));
        Vec3 oNZ = vec3_sub(vec3_add(hitC, vec3_scale(tanZ, -dz)), vec3_scale(rayDir, backPull));
        okPX = khm_raycast_outer_multi(views, vCnt, oPX, rayDir, 0.015f, backPull + 0.12f, &pPX, NULL, &tTmp) && (fabsf(tTmp - backPull) < maxStepCliff);
        okNX = khm_raycast_outer_multi(views, vCnt, oNX, rayDir, 0.015f, backPull + 0.12f, &pNX, NULL, &tTmp) && (fabsf(tTmp - backPull) < maxStepCliff);
        okPZ = khm_raycast_outer_multi(views, vCnt, oPZ, rayDir, 0.015f, backPull + 0.12f, &pPZ, NULL, &tTmp) && (fabsf(tTmp - backPull) < maxStepCliff);
        okNZ = khm_raycast_outer_multi(views, vCnt, oNZ, rayDir, 0.015f, backPull + 0.12f, &pNZ, NULL, &tTmp) && (fabsf(tTmp - backPull) < maxStepCliff);
    }

    for (int i = 0; i < vCnt; ++i) free(owned[i]);

    /* Smooth outward surface normal from chord cross product (eliminates faceted triangle jitter) */
    Vec3 N_surf = hitNC;
    if ((okPX || okNX) && (okPZ || okNZ)) {
        Vec3 cX = (okPX && okNX) ? vec3_norm(vec3_sub(pPX, pNX))
                                 : (okPX ? vec3_norm(vec3_sub(pPX, hitC)) : vec3_norm(vec3_sub(hitC, pNX)));
        Vec3 cZ = (okPZ && okNZ) ? vec3_norm(vec3_sub(pPZ, pNZ))
                                 : (okPZ ? vec3_norm(vec3_sub(pPZ, hitC)) : vec3_norm(vec3_sub(hitC, pNZ)));
        Vec3 cn = vec3_cross(cZ, cX);
        if (vec3_len(cn) > 1e-4f) {
            cn = vec3_norm(cn);
            if (vec3_dot(cn, rayDir) < 0.0f) cn = vec3_scale(cn, -1.0f);
            N_surf = cn;
        }
    }

    /* 5. Measure local sagittal curvature -> exact Patch Curve (Bend %) */
    bool curveComputed = false;
    if (phys->shellModel == SHELL_IR_PATCH) {
        float kappaX = 0.0f, kappaZ = 0.0f;
        bool  haveKX = false, haveKZ = false;
        if (okPX && okNX) {
            Vec3  midX  = vec3_scale(vec3_add(pPX, pNX), 0.5f);
            float sagX  = vec3_dot(vec3_sub(hitC, midX), N_surf);
            float spanX = 0.5f * vec3_len(vec3_sub(pPX, pNX));
            if (spanX > 0.008f && fabsf(sagX) < spanX * 0.45f) {
                kappaX = (2.0f * sagX) / (spanX * spanX);
                haveKX = true;
            }
        }
        if (okPZ && okNZ) {
            Vec3  midZ  = vec3_scale(vec3_add(pPZ, pNZ), 0.5f);
            float sagZ  = vec3_dot(vec3_sub(hitC, midZ), N_surf);
            float spanZ = 0.5f * vec3_len(vec3_sub(pPZ, pNZ));
            if (spanZ > 0.008f && fabsf(sagZ) < spanZ * 0.45f) {
                kappaZ = (2.0f * sagZ) / (spanZ * spanZ);
                haveKZ = true;
            }
        }
        if (haveKX || haveKZ) {
            float refInvR = isVest ? (1.0f / 0.130f) : (1.0f / domeR);
            float estK = (haveKX && haveKZ)
                             ? (isVest ? (0.78f * kappaX + 0.22f * kappaZ) : (0.55f * kappaX + 0.45f * kappaZ))
                             : (haveKX ? kappaX : kappaZ);
            float pct = clampf((estK / refInvR) * 100.0f, -50.0f, 150.0f);
            phys->patchCurvePct = floorf(pct + 0.5f);
            curveComputed = true;
        }
    }

    /* 6. Build aligned target frame (X_new, Y_new, Z_new) preserving user's spin around normal */
    Vec3 Y_new  = vec3_norm(N_surf);
    Vec3 Z_proj = vec3_sub(Z_cur, vec3_scale(Y_new, vec3_dot(Z_cur, Y_new)));
    if (vec3_len(Z_proj) < 0.15f) {
        Vec3 prefUp = { 1.0f, 0.0f, 0.0f };
        Z_proj = vec3_sub(prefUp, vec3_scale(Y_new, vec3_dot(prefUp, Y_new)));
        if (vec3_len(Z_proj) < 0.15f) {
            Vec3 prefFwd = { 0.0f, 0.0f, -1.0f };
            Z_proj = vec3_sub(prefFwd, vec3_scale(Y_new, vec3_dot(prefFwd, Y_new)));
        }
    }
    Vec3 Z_new = vec3_norm(Z_proj);
    Vec3 X_new = vec3_norm(vec3_cross(Y_new, Z_new));
    Z_new      = vec3_norm(vec3_cross(X_new, Y_new));

    /* Exact inverse Euler decomposition matching compute_shell_frame (Yaw Y -> Pitch X -> Roll Z) */
    float z3x = vec3_dot(Z_new, X0);
    float z3y = vec3_dot(Z_new, Y0);
    float z3z = vec3_dot(Z_new, Z0);
    float x3y = vec3_dot(X_new, Y0);
    float y3y = vec3_dot(Y_new, Y0);

    const float rad2deg = 180.0f / PI_F;
    float pitchRad = asinf(clampf(z3y, -1.0f, 1.0f));
    float cp = cosf(pitchRad);
    float yawRad = 0.0f, rollRad = 0.0f;
    if (cp > 1e-3f) {
        yawRad  = atan2f(z3x, z3z);
        rollRad = atan2f(x3y, y3y);
    } else {
        float x3x = vec3_dot(X_new, X0);
        float x3z = vec3_dot(X_new, Z0);
        yawRad  = 0.0f;
        rollRad = (z3y > 0.0f) ? atan2f(-x3z, x3x) : atan2f(x3z, x3x);
    }

    float offMax = isVest ? 45.0f : 35.0f;
    phys->upCm          = clampf((hitC.x - g_selInfo.scannedAnchor[chIdx].x) * 100.0f, -offMax, offMax);
    phys->sideCm        = clampf((hitC.y - g_selInfo.scannedAnchor[chIdx].y) * 100.0f, -offMax, offMax);
    phys->fwdCm         = clampf((g_selInfo.scannedAnchor[chIdx].z - hitC.z) * 100.0f, -offMax, offMax);
    phys->shellYawDeg   = clampf(yawRad   * rad2deg, -180.0f, 180.0f);
    phys->shellPitchDeg = clampf(pitchRad * rad2deg, -180.0f, 180.0f);
    phys->shellRollDeg  = clampf(rollRad  * rad2deg, -180.0f, 180.0f);

    if (outStatus && statusCap > 0) {
        if (phys->shellModel == SHELL_IR_PATCH && curveComputed) {
            snprintf(outStatus, statusCap, "Snapped flush & wrapped! Curve auto-set to %.0f%%.", phys->patchCurvePct);
        } else {
            snprintf(outStatus, statusCap, "Snapped flush & aligned to 3D surface!");
        }
    }
    return true;
}

#include "fitd_live_editor.h"

/* =========================================================================
 * Events: Frame Input Polling, Map Load Reset, Esc Menu Button
 * ========================================================================= */

static void toggle_live_editor_window(void) {
    g_uiOpen = !g_uiOpen;
    if (g_uiOpen) {
        const void* sel = (g_ppGameInput && *g_ppGameInput && g_fnGetSelectedHuman)
                              ? g_fnGetSelectedHuman(*g_ppGameInput)
                              : NULL;
        bool hasSel  = (sel != NULL) || g_selInfo.hasSelected;
        g_uiEditUnit = hasSel;
        g_uiEditSkin = hasSel;
        g_uiStrobeEnv = g_liveStrobeEnv;
    }
}

static bool is_game_menu_open(void) {
    if (!g_ppGameGUI || !*g_ppGameGUI || !g_fnIsAnyMenuOpened) return false;
    return g_fnIsAnyMenuOpened(*g_ppGameGUI);
}

static void on_frame(const DK2ML_Event* ev, void* user) {
    (void)user;
    if (!ev || !g_api) return;

    bool running = (ev->newState == g_stateRunning);
    if (!running) {
        g_uiOpen = false;
        g_uiCaptureKeyTarget = 0;
        if (g_uiCapturing && g_api->CaptureGameInput) {
            g_api->CaptureGameInput(0);
            g_uiCapturing = false;
        }
        return;
    }

    if (g_api->IsGameFocused() && g_uiCaptureKeyTarget == 0) {
        bool menuOpen = is_game_menu_open();
        /* dk2ml R27: ignore plain-key hotkeys while Ctrl or Alt is held (other mods / game combos) */
        bool ctrlOrAlt = ((GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_MENU)) & 0x8000) != 0;

        /* Dedicated IR global On/Off */
        if (g_optKeyIrToggle > 0 && !menuOpen) {
            bool down = (GetAsyncKeyState(g_optKeyIrToggle) & 0x8000) != 0;
            bool chord = ctrlOrAlt && g_optKeyIrToggle != VK_CONTROL && g_optKeyIrToggle != VK_MENU;
            if (down && !g_prevKeyIr && !chord) {
                g_missionIrOn = !g_missionIrOn;
                fitd_record_event(0u, CH_ALL_MASK);
                fitd_coop_broadcast(0u, CH_ALL_MASK);
                g_api->Log("FitD: IR strobes toggled %s", g_missionIrOn ? "ON" : "OFF");
            }
            g_prevKeyIr = down;
        } else {
            g_prevKeyIr = false;
        }

        /* Dedicated Visible global On/Off */
        if (g_optKeyVisToggle > 0 && !menuOpen) {
            bool down = (GetAsyncKeyState(g_optKeyVisToggle) & 0x8000) != 0;
            bool chord = ctrlOrAlt && g_optKeyVisToggle != VK_CONTROL && g_optKeyVisToggle != VK_MENU;
            if (down && !g_prevKeyVis && !chord) {
                g_missionVisOn = !g_missionVisOn;
                fitd_record_event(0u, CH_ALL_MASK);
                fitd_coop_broadcast(0u, CH_ALL_MASK);
                g_api->Log("FitD: Visible strobes toggled %s", g_missionVisOn ? "ON" : "OFF");
            }
            g_prevKeyVis = down;
        } else {
            g_prevKeyVis = false;
        }

        /* Selected operator IR toggle */
        if (g_optKeyUnitIrToggle > 0 && !menuOpen) {
            bool down = (GetAsyncKeyState(g_optKeyUnitIrToggle) & 0x8000) != 0;
            bool chord = ctrlOrAlt && g_optKeyUnitIrToggle != VK_CONTROL && g_optKeyUnitIrToggle != VK_MENU;
            if (down && !g_prevKeyUnitIr && !chord && g_ppGameInput && *g_ppGameInput && g_fnGetSelectedHuman) {
                const uint8_t* sel = (const uint8_t*)g_fnGetSelectedHuman(*g_ppGameInput);
                if (sel && g_offEntId >= 0) {
                    uint32_t eid = *(const uint32_t*)(sel + g_offEntId);
                    char uk[64];
                    bool pers = extract_human_unit_key(sel, eid, uk, sizeof(uk));
                    toggle_unit_channel_by_key(uk, pers, CH_IR);
                    uint8_t newMask = get_unit_ch_mask_by_key(uk);
                    fitd_record_event(eid, newMask);
                    fitd_coop_broadcast(eid, newMask);
                    if (pers) save_settings_ini();
                }
            }
            g_prevKeyUnitIr = down;
        } else {
            g_prevKeyUnitIr = false;
        }

        /* Selected operator Visible toggle */
        if (g_optKeyUnitVisToggle > 0 && !menuOpen) {
            bool down = (GetAsyncKeyState(g_optKeyUnitVisToggle) & 0x8000) != 0;
            bool chord = ctrlOrAlt && g_optKeyUnitVisToggle != VK_CONTROL && g_optKeyUnitVisToggle != VK_MENU;
            if (down && !g_prevKeyUnitVis && !chord && g_ppGameInput && *g_ppGameInput && g_fnGetSelectedHuman) {
                const uint8_t* sel = (const uint8_t*)g_fnGetSelectedHuman(*g_ppGameInput);
                if (sel && g_offEntId >= 0) {
                    uint32_t eid = *(const uint32_t*)(sel + g_offEntId);
                    char uk[64];
                    bool pers = extract_human_unit_key(sel, eid, uk, sizeof(uk));
                    toggle_unit_visible_both_by_key(uk, pers);
                    uint8_t newMask = get_unit_ch_mask_by_key(uk);
                    fitd_record_event(eid, newMask);
                    fitd_coop_broadcast(eid, newMask);
                    if (pers) save_settings_ini();
                }
            }
            g_prevKeyUnitVis = down;
        } else {
            g_prevKeyUnitVis = false;
        }

        /* Live Editor Window hotkey */
        if (g_optKeyEditorToggle > 0) {
            bool down = (GetAsyncKeyState(g_optKeyEditorToggle) & 0x8000) != 0;
            bool chord = ctrlOrAlt && g_optKeyEditorToggle != VK_CONTROL && g_optKeyEditorToggle != VK_MENU;
            if (down && !g_prevKeyEditor && !chord) toggle_live_editor_window();
            g_prevKeyEditor = down;
        } else {
            g_prevKeyEditor = false;
        }
    }

    if (g_uiOpen && g_api->IsGameFocused()) {
        Vec2 mp = { -1.0f, -1.0f };
        bool hasMp = get_mouse_pos_client(&mp);
        bool wantCap = (g_uiCaptureKeyTarget != 0) || g_uiDragging || (g_uiActiveSlider >= 0) ||
                       (hasMp && pt_in_rect(mp, g_uiPos.x, g_uiPos.y, g_uiPos.x + k_uiWinW, g_uiPos.y + k_uiWinH));
        if (wantCap != g_uiCapturing && g_api->CaptureGameInput) {
            g_api->CaptureGameInput(wantCap ? 1 : 0);
            g_uiCapturing = wantCap;
        }
        draw_live_editor_window();
    } else if (g_uiOpen) {
        if (g_uiCapturing && g_api->CaptureGameInput) {
            g_api->CaptureGameInput(0);
            g_uiCapturing = false;
        }
        g_uiCaptureKeyTarget = 0;
        draw_live_editor_window();
    } else if (g_uiCapturing && g_api->CaptureGameInput) {
        g_api->CaptureGameInput(0);
        g_uiCapturing = false;
    }
}

static void on_map_loaded(const DK2ML_Event* ev, void* user) {
    (void)ev; (void)user;
    g_missionIrOn        = true;
    g_missionVisOn       = g_optVisStartOn;
    g_cameraReady        = false;
    g_deferredReplayDraw = false;
    if (!fitd_is_replaying()) {
        g_fitdRecCount   = 0;
        g_fitdRecInitIr  = g_missionIrOn;
        g_fitdRecInitVis = g_missionVisOn;
        g_fitdPlayHasData = false;
        g_fitdPlayCount   = 0;
    }
    /* Prune ephemeral entity-ID profiles; keep persistent named trooper profiles */
    int dst = 0;
    for (int i = 0; i < g_unitProfileCount; ++i) {
        if (g_unitProfiles[i].isPersistent) {
            if (dst != i) g_unitProfiles[dst] = g_unitProfiles[i];
            ++dst;
        }
    }
    g_unitProfileCount = dst;
}

static void on_esc_menu_button(void* item, float x, float y, void* user) {
    (void)item; (void)x; (void)y; (void)user;
    toggle_live_editor_window();
}

/* =========================================================================
 * dk2ml Modloader Options Registration
 * ========================================================================= */

static void on_opt_changed(const DK2ML_Option* opt, void* user) {
    (void)opt; (void)user;
    save_settings_ini();
}

static const char* const k_colorPresetNames[] = {
    "Custom (Use RGB Sliders)",
    "IR White",
    "Tactical Green",
    "Tactical Blue",
    "Tactical Red",
    "Amber / Yellow",
    "Cyan",
    "Magenta"
};
#define COLOR_PRESET_COUNT 8

static const int k_colorPresetRgb[COLOR_PRESET_COUNT][3] = {
    { -1,  -1,  -1  }, /* Custom */
    { 255, 255, 255 }, /* IR White */
    {  80, 255, 140 }, /* Tactical Green */
    {  60, 165, 255 }, /* Tactical Blue */
    { 255,  55,  55 }, /* Tactical Red */
    { 255, 190,  45 }, /* Amber / Yellow */
    {  55, 235, 255 }, /* Cyan */
    { 255,  75, 215 }  /* Magenta */
};

static int g_optColorPreset[CH_COUNT] = { 0 };

static int detect_color_preset(int r, int g, int b) {
    for (int i = 1; i < COLOR_PRESET_COUNT; ++i) {
        if (abs(r - k_colorPresetRgb[i][0]) <= 12 &&
            abs(g - k_colorPresetRgb[i][1]) <= 12 &&
            abs(b - k_colorPresetRgb[i][2]) <= 12) {
            return i;
        }
    }
    return 0;
}

static void sync_color_preset_choices(void) {
    g_optColorPreset[CH_IR] = detect_color_preset(
        g_ch[CH_IR].envProf[STROBE_ENV_NIGHT_NVG].colorR,
        g_ch[CH_IR].envProf[STROBE_ENV_NIGHT_NVG].colorG,
        g_ch[CH_IR].envProf[STROBE_ENV_NIGHT_NVG].colorB);
    for (int c = 1; c < CH_COUNT; ++c) {
        g_optColorPreset[c] = detect_color_preset(g_ch[c].colorR, g_ch[c].colorG, g_ch[c].colorB);
    }
}

static void on_opt_color_preset_changed(const DK2ML_Option* opt, void* user) {
    (void)opt;
    int chIdx = (int)(intptr_t)user;
    if (chIdx < 0 || chIdx >= CH_COUNT) return;
    int preset = g_optColorPreset[chIdx];
    if (preset > 0 && preset < COLOR_PRESET_COUNT) {
        int r = k_colorPresetRgb[preset][0];
        int g = k_colorPresetRgb[preset][1];
        int b = k_colorPresetRgb[preset][2];
        if (chIdx == CH_IR) {
            g_ch[CH_IR].envProf[STROBE_ENV_NIGHT_NVG].colorR = r;
            g_ch[CH_IR].envProf[STROBE_ENV_NIGHT_NVG].colorG = g;
            g_ch[CH_IR].envProf[STROBE_ENV_NIGHT_NVG].colorB = b;
        } else {
            g_ch[chIdx].colorR = r;
            g_ch[chIdx].colorG = g;
            g_ch[chIdx].colorB = b;
        }
    }
    save_settings_ini();
}

static void on_opt_rgb_changed(const DK2ML_Option* opt, void* user) {
    (void)opt; (void)user;
    sync_color_preset_choices();
    save_settings_ini();
}

static void on_opt_reset_clicked(const DK2ML_Option* opt, void* user) {
    (void)opt; (void)user;
    reset_all_defaults();
    sync_color_preset_choices();
}

static void register_options(void) {
    sync_color_preset_choices();

    DK2ML_Option opts[] = {
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_HEADER, .label = "[ 1 ] General & Light Channels  (Tip: Press [ or Esc button in-game for Live Editor)" },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Enable Top Helmet Strobe (IR / Visible)",
          .tooltip = "Turn the main top-rear helmet strobe on or off.",
          .value = &g_ch[CH_IR].enabled, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Enable Side Light #1 (Right Flank)",
          .tooltip = "Turn the first visible side helmet light on or off (default: green V-Lite).",
          .value = &g_ch[CH_VIS1].enabled, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Enable Side Light #2 (Left Flank)",
          .tooltip = "Turn the second visible side helmet light on or off (default: blue V-Lite).",
          .value = &g_ch[CH_VIS2].enabled, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Start Missions with Side Lights ON",
          .tooltip = "When OFF, side lights start off until you press your Side Light toggle key.",
          .value = &g_optVisStartOn, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Side Light Slot Rule",
          .tooltip = "Auto mounts 1 or 2 lights based on each helmet's shape. Force 1 or 2 overrides it.",
          .value = &g_optVisSlotPolicy, .choices = k_visPolicyNames, .choiceCount = VIS_POLICY_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Show IR Only Through NVGs",
          .tooltip = "Hide infrared strobes unless night vision is active on friendly units.",
          .value = &g_optRequireNvgEqp, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Friendly Units Only",
          .tooltip = "Show helmet strobes only on friendly operators, never on enemies.",
          .value = &g_optFriendlyOnly, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Only on Units Wearing Helmets",
          .tooltip = "Skip units wearing caps, beanies, or bare heads without a tactical helmet.",
          .value = &g_optRequireHelmet, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "When Operator is Downed / KIA",
          .tooltip = "Choose whether downed operators turn lights off, keep them on, or switch to a slow IR beacon.",
          .value = &g_optDeadStrobeMode, .choices = k_deadStrobeModeNames, .choiceCount = DEAD_STROBE_MODE_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Hide in Fog of War",
          .tooltip = "Hide strobes on units hidden in unexplored or unlit fog of war.",
          .value = &g_optHideInFow, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Block Behind Walls & Roofs",
          .tooltip = "Hide strobes when a solid wall or roof blocks the camera's view.",
          .value = &g_optOccludeWalls, .onChange = on_opt_changed },

        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_HEADER, .label = "[ 2 ] Hotkeys" },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_KEY,    .label = "Toggle All Top Strobes",
          .tooltip = "Turn the top helmet strobe on or off for the whole squad (default: I).",
          .value = &g_optKeyIrToggle, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_KEY,    .label = "Toggle All Side Lights",
          .tooltip = "Turn both visible side lights on or off for the whole squad (default: O).",
          .value = &g_optKeyVisToggle, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_KEY,    .label = "Toggle Selected Unit Top Strobe",
          .tooltip = "Turn the top helmet strobe on or off for the currently selected operator.",
          .value = &g_optKeyUnitIrToggle, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_KEY,    .label = "Toggle Selected Unit Side Lights",
          .tooltip = "Turn side helmet lights on or off for the currently selected operator.",
          .value = &g_optKeyUnitVisToggle, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_KEY,    .label = "Open / Close Live Editor",
          .tooltip = "Open the in-game customization window for live 3D previews and per-unit edits (default: [).",
          .value = &g_optKeyEditorToggle, .onChange = on_opt_changed },

        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_HEADER, .label = "[ 3 ] Top Helmet Strobe (Crown)" },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "3D Strobe Model",
          .tooltip = "Pick which physical strobe unit is mounted on top of the helmet.",
          .value = &g_ch[CH_IR].shellModel, .choices = k_shellNames, .choiceCount = SHELL_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Active in Daylight",
          .tooltip = "Allow the top strobe to glow during daytime missions.",
          .value = &g_ch[CH_IR].envProf[STROBE_ENV_DAY].enabled, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Active at Night (NVG Off)",
          .tooltip = "Allow the top strobe to glow on night maps when NVG view is off.",
          .value = &g_ch[CH_IR].envProf[STROBE_ENV_NIGHT_NO_NVG].enabled, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Active at Night (NVG On)",
          .tooltip = "Allow the top strobe to glow on night maps while viewing through NVGs.",
          .value = &g_ch[CH_IR].envProf[STROBE_ENV_NIGHT_NVG].enabled, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Light Glow Shape",
          .tooltip = "Choose the shape of the glowing light emitter.",
          .value = &g_ch[CH_IR].shape, .choices = k_shapeNames, .choiceCount = SHAPE_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Flash Pattern",
          .tooltip = "Choose steady glow, single blink, double blink, or tactical strobe pattern.",
          .value = &g_ch[CH_IR].envProf[STROBE_ENV_NIGHT_NVG].pattern, .choices = k_patternNames, .choiceCount = PATTERN_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Squad Blink Sync",
          .tooltip = "Blink all squadmates together, stagger them randomly, or group by squad color.",
          .value = &g_ch[CH_IR].envProf[STROBE_ENV_NIGHT_NVG].syncMode, .choices = k_syncModeNames, .choiceCount = SYNC_MODE_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "Blink Speed",
          .tooltip = "How fast the top strobe flashes (higher = faster blinking).",
          .value = &g_ch[CH_IR].envProf[STROBE_ENV_NIGHT_NVG].freqHz, .min = 0.20f, .max = 5.00f, .format = "%.2f Hz", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Color Preset",
          .tooltip = "Quick color preset for the top strobe. You can fine-tune with the RGB sliders below.",
          .value = &g_optColorPreset[CH_IR], .choices = k_colorPresetNames, .choiceCount = COLOR_PRESET_COUNT, .onChange = on_opt_color_preset_changed, .user = (void*)(intptr_t)CH_IR },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_INT,    .label = "  Red (R)",
          .tooltip = "Fine-tune the red tint of the top strobe light.",
          .value = &g_ch[CH_IR].envProf[STROBE_ENV_NIGHT_NVG].colorR, .min = 0.0f, .max = 255.0f, .format = "%d", .onChange = on_opt_rgb_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_INT,    .label = "  Green (G)",
          .tooltip = "Fine-tune the green tint of the top strobe light.",
          .value = &g_ch[CH_IR].envProf[STROBE_ENV_NIGHT_NVG].colorG, .min = 0.0f, .max = 255.0f, .format = "%d", .onChange = on_opt_rgb_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_INT,    .label = "  Blue (B)",
          .tooltip = "Fine-tune the blue tint of the top strobe light.",
          .value = &g_ch[CH_IR].envProf[STROBE_ENV_NIGHT_NVG].colorB, .min = 0.0f, .max = 255.0f, .format = "%d", .onChange = on_opt_rgb_changed },

        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_HEADER, .label = "[ 4 ] Side Light #1 (Right Flank)" },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "3D Light Model",
          .tooltip = "Pick which physical light unit is mounted on the right side of the helmet.",
          .value = &g_ch[CH_VIS1].shellModel, .choices = k_shellNames, .choiceCount = SHELL_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "When Visible",
          .tooltip = "Choose whether Side Light #1 glows always, only at night, or only under NVGs.",
          .value = &g_ch[CH_VIS1].condMode, .choices = k_condNames, .choiceCount = COND_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Light Glow Shape",
          .tooltip = "Choose the shape of Side Light #1's glowing emitter.",
          .value = &g_ch[CH_VIS1].shape, .choices = k_shapeNames, .choiceCount = SHAPE_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Flash Pattern",
          .tooltip = "Choose steady glow, single blink, double blink, or tactical strobe pattern.",
          .value = &g_ch[CH_VIS1].pattern, .choices = k_patternNames, .choiceCount = PATTERN_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Squad Blink Sync",
          .tooltip = "Blink all squadmates together, stagger them randomly, or group by squad color.",
          .value = &g_ch[CH_VIS1].syncMode, .choices = k_syncModeNames, .choiceCount = SYNC_MODE_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "Blink Speed",
          .tooltip = "How fast Side Light #1 flashes (higher = faster blinking).",
          .value = &g_ch[CH_VIS1].freqHz, .min = 0.20f, .max = 5.00f, .format = "%.2f Hz", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Color Preset",
          .tooltip = "Quick color preset for Side Light #1. You can fine-tune with the RGB sliders below.",
          .value = &g_optColorPreset[CH_VIS1], .choices = k_colorPresetNames, .choiceCount = COLOR_PRESET_COUNT, .onChange = on_opt_color_preset_changed, .user = (void*)(intptr_t)CH_VIS1 },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_INT,    .label = "  Red (R)",
          .tooltip = "Fine-tune the red tint of Side Light #1.",
          .value = &g_ch[CH_VIS1].colorR, .min = 0.0f, .max = 255.0f, .format = "%d", .onChange = on_opt_rgb_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_INT,    .label = "  Green (G)",
          .tooltip = "Fine-tune the green tint of Side Light #1.",
          .value = &g_ch[CH_VIS1].colorG, .min = 0.0f, .max = 255.0f, .format = "%d", .onChange = on_opt_rgb_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_INT,    .label = "  Blue (B)",
          .tooltip = "Fine-tune the blue tint of Side Light #1.",
          .value = &g_ch[CH_VIS1].colorB, .min = 0.0f, .max = 255.0f, .format = "%d", .onChange = on_opt_rgb_changed },

        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_HEADER, .label = "[ 5 ] Side Light #2 (Left Flank)" },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "3D Light Model",
          .tooltip = "Pick which physical light unit is mounted on the left side of the helmet.",
          .value = &g_ch[CH_VIS2].shellModel, .choices = k_shellNames, .choiceCount = SHELL_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "When Visible",
          .tooltip = "Choose whether Side Light #2 glows always, only at night, or only under NVGs.",
          .value = &g_ch[CH_VIS2].condMode, .choices = k_condNames, .choiceCount = COND_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Light Glow Shape",
          .tooltip = "Choose the shape of Side Light #2's glowing emitter.",
          .value = &g_ch[CH_VIS2].shape, .choices = k_shapeNames, .choiceCount = SHAPE_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Flash Pattern",
          .tooltip = "Choose steady glow, single blink, double blink, or tactical strobe pattern.",
          .value = &g_ch[CH_VIS2].pattern, .choices = k_patternNames, .choiceCount = PATTERN_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Squad Blink Sync",
          .tooltip = "Blink all squadmates together, stagger them randomly, or group by squad color.",
          .value = &g_ch[CH_VIS2].syncMode, .choices = k_syncModeNames, .choiceCount = SYNC_MODE_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "Blink Speed",
          .tooltip = "How fast Side Light #2 flashes (higher = faster blinking).",
          .value = &g_ch[CH_VIS2].freqHz, .min = 0.20f, .max = 5.00f, .format = "%.2f Hz", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Color Preset",
          .tooltip = "Quick color preset for Side Light #2. You can fine-tune with the RGB sliders below.",
          .value = &g_optColorPreset[CH_VIS2], .choices = k_colorPresetNames, .choiceCount = COLOR_PRESET_COUNT, .onChange = on_opt_color_preset_changed, .user = (void*)(intptr_t)CH_VIS2 },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_INT,    .label = "  Red (R)",
          .tooltip = "Fine-tune the red tint of Side Light #2.",
          .value = &g_ch[CH_VIS2].colorR, .min = 0.0f, .max = 255.0f, .format = "%d", .onChange = on_opt_rgb_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_INT,    .label = "  Green (G)",
          .tooltip = "Fine-tune the green tint of Side Light #2.",
          .value = &g_ch[CH_VIS2].colorG, .min = 0.0f, .max = 255.0f, .format = "%d", .onChange = on_opt_rgb_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_INT,    .label = "  Blue (B)",
          .tooltip = "Fine-tune the blue tint of Side Light #2.",
          .value = &g_ch[CH_VIS2].colorB, .min = 0.0f, .max = 255.0f, .format = "%d", .onChange = on_opt_rgb_changed },

        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_HEADER, .label = "[ 6 ] Plate Carrier / MOLLE Glowsticks, IR Patches & Lights  (Default OFF)" },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Enable Vest Slot #1 (Back Right MOLLE)",
          .tooltip = "Attach a 3D glowstick, laser-cut IR patch, or strobe to the plate carrier (off by default; place freely in Live Editor).",
          .value = &g_ch[CH_VEST1].enabled, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "  Vest #1 3D Model",
          .tooltip = "Pick a 3D Glowstick, Laser-Cut IR Patch, or strobe model for Plate Carrier slot #1.",
          .value = &g_ch[CH_VEST1].shellModel, .choices = k_shellNames, .choiceCount = SHELL_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "  Vest #1 IR Patch Design",
          .tooltip = "Choose any built-in or custom PNG laser-cut IR Velcro patch (drop PNGs into patches\\ folder).",
          .value = &g_ch[CH_VEST1].patchDesign, .choices = g_patchReg.names, .choiceCount = get_patch_count(), .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "  Vest #1 Color Preset",
          .tooltip = "Quick color preset for Vest #1 (or fine-tune RGB/length/thickness in Live Editor).",
          .value = &g_optColorPreset[CH_VEST1], .choices = k_colorPresetNames, .choiceCount = COLOR_PRESET_COUNT, .onChange = on_opt_color_preset_changed, .user = (void*)(intptr_t)CH_VEST1 },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "  Vest #1 Length",
          .tooltip = "Stretch or shorten the Vest #1 glowstick or module.",
          .value = &g_ch[CH_VEST1].shellLengthScale, .min = 0.35f, .max = 2.50f, .format = "%.2fx", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "  Vest #1 Thickness",
          .tooltip = "Make the Vest #1 glowstick or module slimmer or thicker.",
          .value = &g_ch[CH_VEST1].shellThickScale, .min = 0.35f, .max = 2.50f, .format = "%.2fx", .onChange = on_opt_changed },

        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Enable Vest Slot #2 (Back Left MOLLE)",
          .tooltip = "Attach a second 3D glowstick, IR patch, or strobe to the plate carrier (off by default).",
          .value = &g_ch[CH_VEST2].enabled, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "  Vest #2 3D Model",
          .tooltip = "Pick a 3D Glowstick, Laser-Cut IR Patch, or strobe model for Plate Carrier slot #2.",
          .value = &g_ch[CH_VEST2].shellModel, .choices = k_shellNames, .choiceCount = SHELL_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "  Vest #2 IR Patch Design",
          .tooltip = "Choose any built-in or custom PNG laser-cut IR Velcro patch for Vest #2.",
          .value = &g_ch[CH_VEST2].patchDesign, .choices = g_patchReg.names, .choiceCount = get_patch_count(), .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "  Vest #2 Color Preset",
          .tooltip = "Quick color preset for Vest #2.",
          .value = &g_optColorPreset[CH_VEST2], .choices = k_colorPresetNames, .choiceCount = COLOR_PRESET_COUNT, .onChange = on_opt_color_preset_changed, .user = (void*)(intptr_t)CH_VEST2 },

        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Enable Vest Slot #3 (Shoulder / Chest)",
          .tooltip = "Attach a third 3D glowstick, IR patch, or strobe to the shoulder strap or chest MOLLE (off by default).",
          .value = &g_ch[CH_VEST3].enabled, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "  Vest #3 3D Model",
          .tooltip = "Pick a 3D Glowstick, Laser-Cut IR Patch, or strobe model for Plate Carrier slot #3.",
          .value = &g_ch[CH_VEST3].shellModel, .choices = k_shellNames, .choiceCount = SHELL_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "  Vest #3 IR Patch Design",
          .tooltip = "Choose any built-in or custom PNG laser-cut IR Velcro patch for Vest #3.",
          .value = &g_ch[CH_VEST3].patchDesign, .choices = g_patchReg.names, .choiceCount = get_patch_count(), .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "  Vest #3 Color Preset",
          .tooltip = "Quick color preset for Vest #3.",
          .value = &g_optColorPreset[CH_VEST3], .choices = k_colorPresetNames, .choiceCount = COLOR_PRESET_COUNT, .onChange = on_opt_color_preset_changed, .user = (void*)(intptr_t)CH_VEST3 },

        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BUTTON, .label = "Reset All Settings to Defaults",
          .tooltip = "Restore every strobe and glowstick setting back to its default value.",
          .onChange = on_opt_reset_clicked },
    };

    for (size_t i = 0; i < sizeof(opts) / sizeof(opts[0]); ++i) {
        g_api->AddOption(&opts[i]);
    }
}

/* =========================================================================
 * Symbol Resolution & Plugin Initialization
 * ========================================================================= */

static bool resolve_symbols(void) {
    g_ppRenderer       = (void**)g_api->ResolveSymbol("GameRenderer::_instance");
    if (!g_ppRenderer) g_ppRenderer = (void**)g_api->ResolveSymbol("g_pRenderer");
    g_ppGameClient     = (void**)g_api->ResolveSymbol("GameClient::_instance");
    if (!g_ppGameClient) g_ppGameClient = (void**)g_api->ResolveSymbol("g_pGameClient");
    g_ppGameInput      = (void**)g_api->ResolveSymbol("g_pGameInput");
    g_ppGameGUI        = (void**)g_api->ResolveSymbol("GameGUI::_instance");
    if (!g_ppGameGUI)  g_ppGameGUI = (void**)g_api->ResolveSymbol("g_pGameGUI");
    g_pHumanClientList = g_api->ResolveSymbol("?typeList@Human_Client@@2V?$LinkedList@VHuman_Client@@@@A");

    g_fnGetModel         = (FnGetModel)g_api->ResolveSymbol("?GetModel@CModelLibrary@@SAPEBUsModelDefinition@KHM@@AEBVHashedString@@@Z");
    g_fnGetSelectedHuman = (FnGetSelectedHuman)g_api->ResolveSymbol("?GetSelectedHuman@GameInput@@QEBAPEBVHuman_Client@@XZ");
    g_fnIsAnyMenuOpened  = (FnIsAnyMenuOpened)g_api->ResolveSymbol("?IsAnyMenuOpened@GameGUI@@QEBA_NXZ");
    g_fnRaycastClosest   = (FnRaycastClosest)g_api->ResolveSymbol("?RaycastClosestHit@CollisionWorld@@QEBA_NAEBUsRaycastParams@1@AEAUsRaycastResult@1@@Z");

    g_fnRenderSceneSolid = g_api->ResolveSymbol("?RenderSceneSolid@GameRenderer@@AEAAXXZ");
    g_fnRenderSceneUI    = g_api->ResolveSymbol("?RenderSceneUI@GameRenderer@@AEAAXXZ");
    g_fnRenderGame       = g_api->ResolveSymbol("GameRenderer::RenderGame");

    /* ImGui (optional for Live Editor Window) */
    g_fnGetFgList      = (FnGetFgDrawList)g_api->ResolveSymbol("?GetForegroundDrawList@ImGui@@YAPEAUImDrawList@@XZ");
    g_fnAddRectFilled  = (FnAddRectFilled)g_api->ResolveSymbol("?AddRectFilled@ImDrawList@@QEAAXAEBUImVec2@@0IMH@Z");
    g_fnAddRect        = (FnAddRect)g_api->ResolveSymbol("?AddRect@ImDrawList@@QEAAXAEBUImVec2@@0IMHM@Z");
    g_fnAddLine        = (FnAddLine)g_api->ResolveSymbol("?AddLine@ImDrawList@@QEAAXAEBUImVec2@@0IM@Z");
    g_fnAddText4       = (FnAddText4)g_api->ResolveSymbol("?AddText@ImDrawList@@QEAAXAEBUImVec2@@IPEBD1@Z");
    g_ppImGuiContext   = (void**)g_api->ResolveSymbol("GImGui");
    g_offImGuiIo       = g_api->GetFieldOffset("ImGuiContext", "IO");
    g_offImGuiDispSize = g_api->GetFieldOffset("ImGuiIO", "DisplaySize");

    int64_t ev = 0;
    if (g_api->GetEnumValue("GameClient::eCGameState", "CGAMESTATE_RUNNING", &ev) == DK2ML_OK) g_stateRunning = ev;
    if (g_api->GetEnumValue("eHumanType", "HUMAN_GOODGUY", &ev) == DK2ML_OK) g_humanGoodGuy = ev;

    g_offListHead   = g_api->GetFieldOffset("LinkedList<Human_Client>", "head");
    g_offListNext   = g_api->GetFieldOffset("LinkedList<Human_Client>", "next");
    g_offListOwner  = g_api->GetFieldOffset("LinkedList<Human_Client>", "owner");

    g_offGcColWorld   = g_api->GetFieldOffset("GameCommon", "m_pCollisionWorld");
    g_offGcIsNight    = g_api->GetFieldOffset("GameCommon", "m_isNightTime");
    g_offGcGameTime   = g_api->GetFieldOffset("GameCommon", "m_gameTime");
    g_offGcClientTime = g_api->GetFieldOffset("GameClient", "m_clientTime");
    g_offGcIsMulti    = g_api->GetFieldOffset("GameClient", "m_bIsMultiplayer");
    g_offGcChatMsgs   = g_api->GetFieldOffset("GameClient", "m_chatMessages");
    g_offGcNumChat    = g_api->GetFieldOffset("GameClient", "m_numChatMessages");
    g_offChatMsgTxt   = g_api->GetFieldOffset("sChatMessage", "text");
    g_szChatMsg       = g_api->GetTypeSize("sChatMessage");
    g_fnNetSendChat   = (FnNetSendChat)g_api->ResolveSymbol("?Net_SendChatMessage@GameClient@@QEAAXPEBD@Z");
    g_fnNetProcCmd    = g_api->ResolveSymbol("GameClient::Net_ProcessCommand");

    g_offRenOpts      = g_api->GetFieldOffset("GameRenderer", "m_renderOptions");
    g_offRenOptsNvg   = g_api->GetFieldOffset("GameRenderer::sRenderOptions", "nvg");
    g_offRenMap       = g_api->GetFieldOffset("GameRenderer", "m_map");
    g_offRenMapNight  = g_api->GetFieldOffset("GameRenderer::sMap", "nightMission");
    g_offRenCamera    = g_api->GetFieldOffset("GameRenderer", "m_camera");
    g_offRenObjPool   = g_api->GetFieldOffset("GameRenderer", "m_renderObjectsPool");
    g_offCamPos       = g_api->GetFieldOffset("Camera", "m_actualPos");
    if (g_offCamPos < 0) g_offCamPos = g_api->GetFieldOffset("Camera", "m_pos");
    g_offCamMatView   = g_api->GetFieldOffset("Camera", "m_matView");
    g_offCamMatProj   = g_api->GetFieldOffset("Camera", "m_matProjection");

    g_offEntId            = g_api->GetFieldOffset("Entity_Common", "m_id");
    g_offEntTemplate      = g_api->GetFieldOffset("Entity_Common", "m_pTemplate");
    g_offEntHealth        = g_api->GetFieldOffset("Entity_Common", "m_health");
    g_offEntOrigin        = g_api->GetFieldOffset("Entity_Common", "m_origin");
    g_offEntRenderObjs    = g_api->GetFieldOffset("Entity_Client", "m_renderObjects");
    g_offEntAnimMgr       = g_api->GetFieldOffset("Entity_Client", "m_pAnimManager");
    g_offEntHiddenFow     = g_api->GetFieldOffset("Entity_Client", "m_bHiddenInFOW");
    g_offHumanHasNvg      = g_api->GetFieldOffset("Human_Client", "m_hasNightVision");
    g_offHumanHasPermNvg  = g_api->GetFieldOffset("Human_Client", "m_hasPermanentNightVision");
    g_offHumanHasScopeNvg = g_api->GetFieldOffset("Human_Client", "m_hasScopeNightVision");
    g_offHumanColorIdx    = g_api->GetFieldOffset("Human_Client", "m_assignedColorIndex");
    g_offHumanId          = g_api->GetFieldOffset("Human_Client", "m_humanId");
    g_offHumanIdName      = g_api->GetFieldOffset("sHumanId", "name");
    {
        int32_t sOff = g_api->GetFieldOffset("StaticString<48>", "m_szString");
        if (sOff >= 0) g_offStaticStrBuf = sOff;
    }
    g_offHumanTmplType    = g_api->GetFieldOffset("Human_Template", "type");

    g_szRenderObj        = g_api->GetTypeSize("sRenderObject");
    g_offRoGeom          = g_api->GetFieldOffset("sRenderObject", "pGeometry");
    g_offRoData          = g_api->GetFieldOffset("sRenderObject", "data");
    g_offRoTemplate      = g_api->GetFieldOffset("sRenderObject", "pTemplate");
    g_offRoAttachNode    = g_api->GetFieldOffset("sRenderObject", "attachToNode");
    g_offRoDataTr        = g_api->GetFieldOffset("sRenderObjectData", "tr");
    g_offRoDataNumBones  = g_api->GetFieldOffset("sRenderObjectData", "numBones");
    g_offRoTmplFileName  = g_api->GetFieldOffset("sRenderObject_Template", "fileName");
    g_offRoTmplAttach    = g_api->GetFieldOffset("sRenderObject_Template", "attachSlot");
    g_offRoTmplDiffuseTex= g_api->GetFieldOffset("sRenderObject_Template", "diffuseTex");
    g_offGeomKhmHash     = g_api->GetFieldOffset("sRenderGeometry", "khmModelHash");

    g_offModelFileName   = g_api->GetFieldOffset("KHM::sModelDefinition", "szFileName");
    g_offModelMesh       = g_api->GetFieldOffset("KHM::sModelDefinition", "pMesh");
    g_offModelNumHelpers = g_api->GetFieldOffset("KHM::sModelDefinition", "numHelpers");
    g_offModelHelpers    = g_api->GetFieldOffset("KHM::sModelDefinition", "lHelpers");
    g_szObjBase          = g_api->GetTypeSize("KHM::sObjectBase");
    g_offObjBaseName     = g_api->GetFieldOffset("KHM::sObjectBase", "szName");
    g_offObjBaseMatG     = g_api->GetFieldOffset("KHM::sObjectBase", "matGlobal");
    g_offMeshNumVerts    = g_api->GetFieldOffset("KHM::sObjectMesh", "numVertices");
    g_offMeshVerts       = g_api->GetFieldOffset("KHM::sObjectMesh", "pVertices");
    g_offMeshNumIndices  = g_api->GetFieldOffset("KHM::sObjectMesh", "numIndices");
    g_offMeshIndices     = g_api->GetFieldOffset("KHM::sObjectMesh", "pIndices");
    g_offMeshMin         = g_api->GetFieldOffset("KHM::sObjectMesh", "min");
    g_offMeshMax         = g_api->GetFieldOffset("KHM::sObjectMesh", "max");
    g_offMeshVolume      = g_api->GetFieldOffset("KHM::sObjectMesh", "volume");
    g_offAnimSkel        = g_api->GetFieldOffset("KHM::CAnimationManager", "m_skeleton");
    g_offSkelNumNodes    = g_api->GetFieldOffset("KHM::sSkeleton", "numNodes");
    g_offSkelNodes       = g_api->GetFieldOffset("KHM::sSkeleton", "nodes");
    g_offSkelAttachments = g_api->GetFieldOffset("KHM::sSkeleton", "lAttachments");
    g_szSkelNode         = g_api->GetTypeSize("KHM::sSkeletonNode");
    g_offSkelNodeMatG    = g_api->GetFieldOffset("KHM::sSkeletonNode", "matGlobal");
    g_offSkelNodeName    = g_api->GetFieldOffset("KHM::sSkeletonNode", "sNodeName");
    g_offSkelNodeParentId= g_api->GetFieldOffset("KHM::sSkeletonNode", "iParentBoneId");
    {
        int32_t sd = g_api->GetFieldOffset("List<KHM::sSkeletonNode>", "m_list");
        int32_t sc = g_api->GetFieldOffset("List<KHM::sSkeletonNode>", "m_elements");
        if (sd >= 0) g_offListSkelData  = sd;
        if (sc >= 0) g_offListSkelCount = sc;
    }

    g_szRayParams        = g_api->GetTypeSize("CollisionWorld::sRaycastParams");
    g_szRayResult        = g_api->GetTypeSize("CollisionWorld::sRaycastResult");
    g_offRayOrigin       = g_api->GetFieldOffset("CollisionWorld::sRaycastParams", "origin");
    g_offRayDir          = g_api->GetFieldOffset("CollisionWorld::sRaycastParams", "unitDir");
    g_offRayDist         = g_api->GetFieldOffset("CollisionWorld::sRaycastParams", "distance");
    g_offRayFlags        = g_api->GetFieldOffset("CollisionWorld::sRaycastParams", "flags");
    g_offRayIgnore       = g_api->GetFieldOffset("CollisionWorld::sRaycastParams", "ignoreEntity");
    g_offRayResBlocking  = g_api->GetFieldOffset("CollisionWorld::sRaycastResult", "bBlocking");
    g_offRayResDist      = g_api->GetFieldOffset("CollisionWorld::sRaycastResult", "distance");

    int32_t listDataOff = g_api->GetFieldOffset("List<unsigned int>", "m_list");
    int32_t listCntOff  = g_api->GetFieldOffset("List<unsigned int>", "m_elements");
    if (listDataOff >= 0) g_offListData  = listDataOff;
    if (listCntOff  >= 0) g_offListCount = listCntOff;

    if (!g_ppRenderer || !g_ppGameClient || !g_pHumanClientList ||
        !g_fnRenderSceneSolid || !g_fnRenderSceneUI ||
        g_offRenCamera < 0 || g_offCamMatView < 0 || g_offCamMatProj < 0 ||
        g_offRenObjPool < 0 || g_szRenderObj == 0) {
        g_api->Log("FitD: required engine symbols missing; aborting init.");
        return false;
    }

    return true;
}

__declspec(dllexport)
int DK2ML_PluginInit(const DK2ML_API* api, const DK2ML_PluginInfo* info) {
    if (!api || api->apiVersion < DK2ML_API_VERSION) return 1;
    g_api = api;
    g_startTickMs = GetTickCount64();

    const wchar_t* cfgDir = api->GetConfigDir ? api->GetConfigDir() : NULL;
    const wchar_t* modDir = (info && info->modDir) ? info->modDir : NULL;
    if (cfgDir && cfgDir[0] != L'\0') {
        size_t clen = wcslen(cfgDir);
        bool hasSlash = (clen > 0 && (cfgDir[clen - 1] == L'\\' || cfgDir[clen - 1] == L'/'));
        swprintf(g_iniPath, sizeof(g_iniPath) / sizeof(g_iniPath[0]),
                 hasSlash ? L"%lsrealistic_helmet_ir.ini" : L"%ls\\realistic_helmet_ir.ini", cfgDir);
    }
    ir_patch_registry_init(&g_patchReg, modDir, cfgDir);
    load_settings_ini();

    if (!resolve_symbols()) {
        return 1;
    }

    if (api->CreateSafeHook(g_fnRenderSceneSolid, hook_render_scene_solid_pre, hook_render_scene_solid_post, NULL) != DK2ML_OK ||
        api->EnableHook(g_fnRenderSceneSolid) != DK2ML_OK) {
        api->Log("FitD: failed to hook RenderSceneSolid");
        return 1;
    }
    if (api->CreateSafeHook(g_fnRenderSceneUI, hook_render_scene_ui_pre, NULL, NULL) != DK2ML_OK ||
        api->EnableHook(g_fnRenderSceneUI) != DK2ML_OK) {
        api->Log("FitD: failed to hook RenderSceneUI");
        return 1;
    }
    if (g_fnRenderGame) {
        if (api->CreateSafeHook(g_fnRenderGame, hook_render_game_pre, hook_render_game_post, NULL) == DK2ML_OK) {
            api->EnableHook(g_fnRenderGame);
        }
    }
    if (g_fnNetProcCmd && g_offGcChatMsgs >= 0 && g_offGcNumChat >= 0 && g_offChatMsgTxt >= 0 && g_szChatMsg > 0) {
        if (api->CreateSafeHook(g_fnNetProcCmd, hook_fitd_net_proc_pre, hook_fitd_net_proc_post, NULL) == DK2ML_OK) {
            api->EnableHook(g_fnNetProcCmd);
        }
    }
    if (api->structSize > offsetof(DK2ML_API, AddReplayData) && api->AddReplayData) {
        DK2ML_ReplayData rd;
        memset(&rd, 0, sizeof(rd));
        rd.structSize = sizeof(rd);
        rd.key        = "local.fitd_strobes";
        rd.save       = fitd_on_replay_save;
        rd.load       = fitd_on_replay_load;
        api->AddReplayData(&rd);
    }

    api->Subscribe(DK2ML_EVENT_FRAME,      on_frame,      NULL);
    api->Subscribe(DK2ML_EVENT_MAP_LOADED, on_map_loaded, NULL);

    if (api->structSize > offsetof(DK2ML_API, AddMenuButton) && api->AddMenuButton) {
        DK2ML_MenuButton btn;
        memset(&btn, 0, sizeof(btn));
        btn.structSize = sizeof(DK2ML_MenuButton);
        btn.icon       = "data/textures/gui/helmet_ir_normal.dds";
        btn.iconHover  = "data/textures/gui/helmet_ir_hover.dds";
        btn.label      = NULL;
        btn.tooltip    = "Open Flickering in the Dark (Helmet IR + Dual Visible V-Lite) live editor.";
        btn.onClick    = on_esc_menu_button;
        api->AddMenuButton(&btn);
    }

    register_options();

    api->Log("Flickering in the Dark v%s initialized (3-channel IR + Dual Visible V-Lite, KHM scanner=%s, Raycast=%s)",
             MOD_VERSION,
             g_fnGetModel ? "OK" : "Fallback",
             g_fnRaycastClosest ? "OK" : "Off");
    return 0;
}
