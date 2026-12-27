/*
 * realistic_helmet_ir.c
 *
 * Standalone dk2ml v3 native plugin for Door Kickers 2 (v1.0.16.0 / gameVersion 116):
 *   "Realistic Helmet IR"
 *
 * Features:
 *   - Live RAM .khm 3D mesh scanner via CModelLibrary::GetModel (works automatically
 *     with vanilla helmets, Blue Vector multi-skin helmets, and all workshop helmet mods).
 *   - Smart Bip001 Head attachment filtering: keys by .khm mesh (not skin/diffuseTex),
 *     ignores chin straps, NVG tubes, mounts, headsets, and patches, and auto-detects
 *     modeled 3D helmet strobes (e.g., Hel-Star 6) or top-rear helmet crown surface.
 *   - OpenGL 3.3 Core (#version 140) additive 3D billboard renderer with analytical
 *     hot core, soft exponential NVG bloom halo, and optical diffraction starburst flare,
 *     rendered before HUD/UI (behind waypoints & menus) with full replay/cinematic support.
 *   - True IR (NVG / Night-only) mode + visible-spectrum toggle, friendly-only filter,
 *     helmet-required filter, FOW & wall/roof occlusion, per-operator phase desync,
 *     per-operator manual toggle, and authentic strobe patterns (Steady, MS2000 Single,
 *     Hel-Star 6 Double-Pulse, Triple-Pulse, Irregular Flicker) with phosphor afterglow.
 *   - Full dk2ml Modloader Options + movable in-mission Live Editor Window (Esc menu
 *     "HELMET IR" button or customizable hotkey) with per-.khm offset override saving
 *     and INI persistence.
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

#define MOD_NAME         "Flickering in the Dark"
#define MOD_VERSION      "1.0"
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
#define MAX_RENDER_STROBES       128
#define MAX_RENDER_OBJECTS_SCAN  256

typedef struct Vec2 { float x, y; } Vec2;
typedef struct Vec3 { float x, y, z; } Vec3;
typedef struct Vec4 { float x, y, z, w; } Vec4;
typedef struct Mat3x4 { float m[12]; } Mat3x4;
typedef struct Mat4 { float m[16]; } Mat4;

/* DK2 HashedString layout (verified from DoorKickers2.pdb):
 *   +0x00: const char* m_pString
 *   +0x08: uint32_t    m_hash
 */
typedef struct DK2_HashedString {
    const char* m_pString;
    uint32_t    m_hash;
    uint32_t    _pad;
} DK2_HashedString;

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
#define GL_FRAGMENT_SHADER        0x8B30
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER          0x8B31
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS         0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS            0x8B82
#endif
#ifndef GL_CURRENT_PROGRAM
#define GL_CURRENT_PROGRAM        0x8B8D
#endif
#ifndef GL_VERTEX_ARRAY_BINDING
#define GL_VERTEX_ARRAY_BINDING   0x85B5
#endif
#ifndef GL_BLEND_SRC_RGB
#define GL_BLEND_SRC_RGB          0x80C9
#endif
#ifndef GL_BLEND_DST_RGB
#define GL_BLEND_DST_RGB          0x80C8
#endif
#ifndef GL_BLEND_SRC_ALPHA
#define GL_BLEND_SRC_ALPHA        0x80CB
#endif
#ifndef GL_BLEND_DST_ALPHA
#define GL_BLEND_DST_ALPHA        0x80CA
#endif
#ifndef GL_BLEND_EQUATION_RGB
#define GL_BLEND_EQUATION_RGB     0x8009
#endif
#ifndef GL_BLEND_EQUATION_ALPHA
#define GL_BLEND_EQUATION_ALPHA   0x883D
#endif
#ifndef GL_FUNC_ADD
#define GL_FUNC_ADD               0x8006
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER       0x8CA9
#endif
#ifndef GL_DRAW_FRAMEBUFFER_BINDING
#define GL_DRAW_FRAMEBUFFER_BINDING 0x8CA6
#endif

typedef char GLchar;

typedef GLuint (APIENTRY *PFN_glCreateShader)(GLenum);
typedef void   (APIENTRY *PFN_glShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*);
typedef void   (APIENTRY *PFN_glCompileShader)(GLuint);
typedef void   (APIENTRY *PFN_glGetShaderiv)(GLuint, GLenum, GLint*);
typedef void   (APIENTRY *PFN_glDeleteShader)(GLuint);
typedef GLuint (APIENTRY *PFN_glCreateProgram)(void);
typedef void   (APIENTRY *PFN_glAttachShader)(GLuint, GLuint);
typedef void   (APIENTRY *PFN_glLinkProgram)(GLuint);
typedef void   (APIENTRY *PFN_glGetProgramiv)(GLuint, GLenum, GLint*);
typedef void   (APIENTRY *PFN_glDeleteProgram)(GLuint);
typedef void   (APIENTRY *PFN_glUseProgram)(GLuint);
typedef GLint  (APIENTRY *PFN_glGetUniformLocation)(GLuint, const GLchar*);
typedef void   (APIENTRY *PFN_glUniform1f)(GLint, GLfloat);
typedef void   (APIENTRY *PFN_glUniform3f)(GLint, GLfloat, GLfloat, GLfloat);
typedef void   (APIENTRY *PFN_glUniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
typedef void   (APIENTRY *PFN_glUniformMatrix4fv)(GLint, GLsizei, GLboolean, const GLfloat*);
typedef void   (APIENTRY *PFN_glGenVertexArrays)(GLsizei, GLuint*);
typedef void   (APIENTRY *PFN_glBindVertexArray)(GLuint);
typedef void   (APIENTRY *PFN_glBlendFuncSeparate)(GLenum, GLenum, GLenum, GLenum);
typedef void   (APIENTRY *PFN_glBlendEquationSeparate)(GLenum, GLenum);
typedef void   (APIENTRY *PFN_glBindFramebuffer)(GLenum, GLuint);

typedef struct GLProcs {
    bool                       tried;
    bool                       ready;
    PFN_glCreateShader         CreateShader;
    PFN_glShaderSource         ShaderSource;
    PFN_glCompileShader        CompileShader;
    PFN_glGetShaderiv          GetShaderiv;
    PFN_glDeleteShader         DeleteShader;
    PFN_glCreateProgram        CreateProgram;
    PFN_glAttachShader         AttachShader;
    PFN_glLinkProgram          LinkProgram;
    PFN_glGetProgramiv         GetProgramiv;
    PFN_glDeleteProgram        DeleteProgram;
    PFN_glUseProgram           UseProgram;
    PFN_glGetUniformLocation   GetUniformLocation;
    PFN_glUniform1f            Uniform1f;
    PFN_glUniform3f            Uniform3f;
    PFN_glUniform4f            Uniform4f;
    PFN_glUniformMatrix4fv     UniformMatrix4fv;
    PFN_glGenVertexArrays      GenVertexArrays;
    PFN_glBindVertexArray      BindVertexArray;
    PFN_glBlendFuncSeparate    BlendFuncSeparate;
    PFN_glBlendEquationSeparate BlendEquationSeparate;
    PFN_glBindFramebuffer      BindFramebuffer;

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
    GLint  uParams1; /* x=coreRadiusNorm, y=masterBrightness, z=phaseAngle, w=0 */
} GLProcs;

static GLProcs g_gl = {0};

/* =========================================================================
 * User Settings (Persisted to INI, Exposed to dk2ml & Live Editor Window)
 * ========================================================================= */

/* Master & Opt-in toggles */
static bool  g_optEnabled           = true;
static bool  g_optNvgOnly           = true;   /* True IR: invisible in daylight, active under NVG/night */
static bool  g_optRequireNvgEqp     = false;  /* Extra strictness: require friendly NVG equipped on night maps */
static bool  g_optFriendlyOnly      = true;   /* Friendly operators only */
static bool  g_optRequireHelmet     = true;   /* Skip bare heads, caps, boonies */
static int   g_optSyncMode          = SYNC_INDEPENDENT; /* 0=Independent, 1=Synced All, 2=Synced by Team Color */
static bool  g_optDisableOnDead     = true;   /* Turn off when downed/dead */
static bool  g_optHideInFow         = true;   /* Hide in Fog of War */
static bool  g_optOccludeWalls      = false;  /* Optional 3D raycast camera -> strobe occlusion (great for freecam) */

/* Keybinds (VK codes; 0 = unbound) */
static int   g_optKeyGlobalToggle   = 'I';
static int   g_optKeyUnitToggle     = 0;
static int   g_optKeyEditorToggle   = 0;

/* Strobe / Flicker (Calibrated for authentic Gen-3 NVG Hel-Star 6 realism) */
static int   g_optPattern           = PATTERN_DOUBLE_PULSE; /* Hel-Star 6 IR signature */
static float g_optFreqHz            = 0.68f;  /* ~1.47s tactical strobe cycle */
static float g_optDutyPct           = 11.0f;  /* Crisp capacitor-discharge LED snap */
static float g_optAfterglowPct      = 42.0f;  /* Realistic IIT phosphor persistence tail */

/* Global 3D Offset in cm (intuitive helmet-relative axes) */
static float g_optOffsetUpCm        = 0.0f;   /* maps to Bip001 Head +X */
static float g_optOffsetSideCm      = 0.0f;   /* maps to Bip001 Head +Y */
static float g_optOffsetFwdCm       = 0.0f;   /* maps to Bip001 Head -Z (+ = Forward, - = Back) */

/* Color & Optical Intensity (Gen-3 White Phosphor IR optical profile) */
static int   g_optColorR            = 218;    /* Crisp pale White-Phosphor IR */
static int   g_optColorG            = 246;
static int   g_optColorB            = 255;
static float g_optCoreIntensityPct  = 175.0f; /* Intense pinpoint LED diode core */
static float g_optGlowIntensityPct  = 88.0f;  /* Tight, refined NVG bloom halo */
static float g_optFlareIntensityPct = 48.0f;  /* Subtle optical diffraction flare */
static float g_optCoreSize          = 0.72f;  /* Realistic physical strobe dome scale */
static float g_optGlowSize          = 0.78f;  /* Refined crown-hugging halo */
static float g_optMasterBrightPct   = 95.0f;  /* Balanced realism brightness */

/* Runtime mission toggle (toggled by Global keybind without rewriting user's permanent Enabled opt?
 * Actually: toggling keybind flips g_missionIrOn, which defaults to true on mission load!) */
static bool  g_missionIrOn          = true;

/* Per-operator manual disable/enable overrides (keyed by Entity_Common::m_id) */
typedef struct UnitOverride {
    uint32_t entityId;
    bool     enabled;
} UnitOverride;

static UnitOverride g_unitOverrides[MAX_UNIT_OVERRIDES];
static int          g_unitOverrideCount = 0;

/* Per-KHM manual offset overrides (in cm: up, side, fwd), persisted in [ModelOffsets] */
typedef struct ModelOffsetOverride {
    char  baseName[96]; /* lowercase basename, e.g. "nghs_derailed.khm" */
    float upCm;
    float sideCm;
    float fwdCm;
} ModelOffsetOverride;

static ModelOffsetOverride g_modelOverrides[MAX_MODEL_OVERRIDES];
static int                 g_modelOverrideCount = 0;

/* =========================================================================
 * KHM Geometry Scan Cache (keyed by fileName)
 * ========================================================================= */

typedef enum KhmClass {
    KHM_UNKNOWN      = 0,
    KHM_HELMET_SHELL = 1,
    KHM_SOFT_HEADGEAR = 2,
    KHM_ACCESSORY    = 3
} KhmClass;

typedef struct KhmCacheEntry {
    char     fileName[128];
    char     baseName[96];
    uint32_t hash;
    KhmClass kind;
    bool     hasHelper;
    Vec3     anchorLocal;  /* in Bip001 Head / KHM local space (meters) */
    float    crownMaxX;    /* peak +X of mesh (for selecting shell over strap/cover) */
    float    shellScore;   /* higher = better helmet shell candidate */
} KhmCacheEntry;

static KhmCacheEntry g_khmCache[MAX_KHM_CACHE];
static int           g_khmCacheCount = 0;

/* Telemetry for currently selected operator (shown in Live Editor Window) */
typedef struct SelectedTelemetry {
    bool     hasSelected;
    uint32_t entityId;
    bool     unitIrEnabled;
    bool     hasHelmet;
    bool     usedFallbackBone;
    bool     hasModelOverride;
    char     helmetBaseName[96];
    Vec3     scannedAnchor;
    Vec3     finalLocal;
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
static int32_t  g_offMeshMin         = -1;
static int32_t  g_offMeshMax         = -1;
static int32_t  g_offMeshVolume      = -1;
static int32_t  g_offAnimSkel        = -1;
static int32_t  g_offSkelNumNodes    = -1;
static int32_t  g_offSkelNodes       = -1;
static uint32_t g_szSkelNode         = 0;
static int32_t  g_offSkelNodeMatG    = -1;
static int32_t  g_offSkelNodeName    = -1;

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
static bool     g_uiOpen             = false;
static int      g_uiTab              = 0; /* 0 = Visuals & Strobe, 1 = 3D Offset & KHM, 2 = Filters & Keys */
static Vec2     g_uiPos              = { 60.0f, 90.0f };
static bool     g_uiDragging         = false;
static Vec2     g_uiDragOffset       = { 0.0f, 0.0f };
static int      g_uiActiveSlider     = -1;
static int      g_uiCaptureKeyTarget = 0; /* 0=none, 1=global, 2=unit, 3=editor */
static bool     g_prevLmbDown        = false;
static bool     g_prevKeyGlobal      = false;
static bool     g_prevKeyUnit        = false;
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

static float vec3_len(Vec3 v) {
    return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
}

static Vec3 mat3x4_mul_point(const Mat3x4* m, Vec3 p) {
    Vec3 r;
    r.x = m->m[0] * p.x + m->m[1] * p.y + m->m[2]  * p.z + m->m[3];
    r.y = m->m[4] * p.x + m->m[5] * p.y + m->m[6]  * p.z + m->m[7];
    r.z = m->m[8] * p.x + m->m[9] * p.y + m->m[10] * p.z + m->m[11];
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
 * INI Persistence & Per-Model Overrides
 * ========================================================================= */

static ModelOffsetOverride* find_model_override(const char* baseName) {
    if (!baseName || !baseName[0]) return NULL;
    for (int i = 0; i < g_modelOverrideCount; ++i) {
        if (_stricmp(g_modelOverrides[i].baseName, baseName) == 0) {
            return &g_modelOverrides[i];
        }
    }
    return NULL;
}

static void set_model_override(const char* baseName, float upCm, float sideCm, float fwdCm) {
    if (!baseName || !baseName[0]) return;
    ModelOffsetOverride* ov = find_model_override(baseName);
    if (!ov) {
        if (g_modelOverrideCount >= MAX_MODEL_OVERRIDES) return;
        ov = &g_modelOverrides[g_modelOverrideCount++];
        snprintf(ov->baseName, sizeof(ov->baseName), "%s", baseName);
    }
    ov->upCm   = clampf(upCm,   -15.0f, 15.0f);
    ov->sideCm = clampf(sideCm, -15.0f, 15.0f);
    ov->fwdCm  = clampf(fwdCm,  -15.0f, 15.0f);
}

static void remove_model_override(const char* baseName) {
    if (!baseName || !baseName[0]) return;
    for (int i = 0; i < g_modelOverrideCount; ++i) {
        if (_stricmp(g_modelOverrides[i].baseName, baseName) == 0) {
            for (int j = i; j + 1 < g_modelOverrideCount; ++j) {
                g_modelOverrides[j] = g_modelOverrides[j + 1];
            }
            --g_modelOverrideCount;
            return;
        }
    }
}

static void write_ini_int(const wchar_t* sec, const wchar_t* key, int val) {
    wchar_t buf[32];
    swprintf(buf, 32, L"%d", val);
    WritePrivateProfileStringW(sec, key, buf, g_iniPath);
}

static void save_settings_ini(void) {
    if (g_iniPath[0] == L'\0') return;

    write_ini_int(L"General", L"enabled",            g_optEnabled ? 1 : 0);
    write_ini_int(L"General", L"nvg_only",           g_optNvgOnly ? 1 : 0);
    write_ini_int(L"General", L"require_nvg_eqp",    g_optRequireNvgEqp ? 1 : 0);
    write_ini_int(L"General", L"friendly_only",      g_optFriendlyOnly ? 1 : 0);
    write_ini_int(L"General", L"require_helmet",     g_optRequireHelmet ? 1 : 0);
    write_ini_int(L"General", L"disable_on_dead",    g_optDisableOnDead ? 1 : 0);
    write_ini_int(L"General", L"hide_in_fow",        g_optHideInFow ? 1 : 0);
    write_ini_int(L"General", L"occlude_walls",      g_optOccludeWalls ? 1 : 0);
    write_ini_int(L"General", L"key_global_toggle",  g_optKeyGlobalToggle);
    write_ini_int(L"General", L"key_unit_toggle",    g_optKeyUnitToggle);
    write_ini_int(L"General", L"key_editor_toggle",  g_optKeyEditorToggle);

    write_ini_int(L"Strobe",  L"pattern",            g_optPattern);
    write_ini_int(L"Strobe",  L"sync_mode",          g_optSyncMode);
    write_ini_int(L"Strobe",  L"freq_hz_x100",       (int)lroundf(g_optFreqHz * 100.0f));
    write_ini_int(L"Strobe",  L"duty_pct",           (int)lroundf(g_optDutyPct));
    write_ini_int(L"Strobe",  L"afterglow_pct",      (int)lroundf(g_optAfterglowPct));

    write_ini_int(L"Offset",  L"up_cm_x10",          (int)lroundf(g_optOffsetUpCm * 10.0f));
    write_ini_int(L"Offset",  L"side_cm_x10",        (int)lroundf(g_optOffsetSideCm * 10.0f));
    write_ini_int(L"Offset",  L"fwd_cm_x10",         (int)lroundf(g_optOffsetFwdCm * 10.0f));

    write_ini_int(L"Visuals", L"color_r",            g_optColorR);
    write_ini_int(L"Visuals", L"color_g",            g_optColorG);
    write_ini_int(L"Visuals", L"color_b",            g_optColorB);
    write_ini_int(L"Visuals", L"core_intensity_pct", (int)lroundf(g_optCoreIntensityPct));
    write_ini_int(L"Visuals", L"glow_intensity_pct", (int)lroundf(g_optGlowIntensityPct));
    write_ini_int(L"Visuals", L"flare_intensity_pct",(int)lroundf(g_optFlareIntensityPct));
    write_ini_int(L"Visuals", L"core_size_x100",     (int)lroundf(g_optCoreSize * 100.0f));
    write_ini_int(L"Visuals", L"glow_size_x100",     (int)lroundf(g_optGlowSize * 100.0f));
    write_ini_int(L"Visuals", L"master_bright_pct",  (int)lroundf(g_optMasterBrightPct));

    /* Rewrite [ModelOffsets] cleanly */
    WritePrivateProfileStringW(L"ModelOffsets", NULL, NULL, g_iniPath);
    for (int i = 0; i < g_modelOverrideCount; ++i) {
        wchar_t wKey[128];
        wchar_t wVal[96];
        MultiByteToWideChar(CP_UTF8, 0, g_modelOverrides[i].baseName, -1, wKey, 128);
        swprintf(wVal, 96, L"%.2f,%.2f,%.2f",
                 g_modelOverrides[i].upCm,
                 g_modelOverrides[i].sideCm,
                 g_modelOverrides[i].fwdCm);
        WritePrivateProfileStringW(L"ModelOffsets", wKey, wVal, g_iniPath);
    }
}

static void load_settings_ini(void) {
    if (g_iniPath[0] == L'\0') return;

    g_optEnabled          = GetPrivateProfileIntW(L"General", L"enabled",           1, g_iniPath) != 0;
    g_optNvgOnly          = GetPrivateProfileIntW(L"General", L"nvg_only",          1, g_iniPath) != 0;
    g_optRequireNvgEqp    = GetPrivateProfileIntW(L"General", L"require_nvg_eqp",   0, g_iniPath) != 0;
    g_optFriendlyOnly     = GetPrivateProfileIntW(L"General", L"friendly_only",     1, g_iniPath) != 0;
    g_optRequireHelmet    = GetPrivateProfileIntW(L"General", L"require_helmet",    1, g_iniPath) != 0;
    g_optDisableOnDead    = GetPrivateProfileIntW(L"General", L"disable_on_dead",   1, g_iniPath) != 0;
    g_optHideInFow        = GetPrivateProfileIntW(L"General", L"hide_in_fow",       1, g_iniPath) != 0;
    g_optOccludeWalls     = GetPrivateProfileIntW(L"General", L"occlude_walls",     0, g_iniPath) != 0;

    g_optKeyGlobalToggle  = clampi((int)GetPrivateProfileIntW(L"General", L"key_global_toggle", 'I', g_iniPath), 0, 254);
    g_optKeyUnitToggle    = clampi((int)GetPrivateProfileIntW(L"General", L"key_unit_toggle",    0,  g_iniPath), 0, 254);
    g_optKeyEditorToggle  = clampi((int)GetPrivateProfileIntW(L"General", L"key_editor_toggle",  0,  g_iniPath), 0, 254);

    g_optPattern          = clampi((int)GetPrivateProfileIntW(L"Strobe", L"pattern", PATTERN_DOUBLE_PULSE, g_iniPath), 0, PATTERN_COUNT - 1);
    {
        int legacyRand    = (int)GetPrivateProfileIntW(L"General", L"random_phase", 1, g_iniPath);
        int defSync       = (legacyRand == 0) ? SYNC_ALL_UNITS : SYNC_INDEPENDENT;
        g_optSyncMode     = clampi((int)GetPrivateProfileIntW(L"Strobe", L"sync_mode", defSync, g_iniPath), 0, SYNC_MODE_COUNT - 1);
    }
    g_optFreqHz           = clampf((float)(int)GetPrivateProfileIntW(L"Strobe", L"freq_hz_x100", 68, g_iniPath) / 100.0f, 0.20f, 5.00f);
    g_optDutyPct          = clampf((float)(int)GetPrivateProfileIntW(L"Strobe", L"duty_pct", 11, g_iniPath), 5.0f, 80.0f);
    g_optAfterglowPct     = clampf((float)(int)GetPrivateProfileIntW(L"Strobe", L"afterglow_pct", 42, g_iniPath), 0.0f, 100.0f);

    g_optOffsetUpCm       = clampf((float)(int)GetPrivateProfileIntW(L"Offset", L"up_cm_x10",   0, g_iniPath) / 10.0f, -15.0f, 15.0f);
    g_optOffsetSideCm     = clampf((float)(int)GetPrivateProfileIntW(L"Offset", L"side_cm_x10", 0, g_iniPath) / 10.0f, -15.0f, 15.0f);
    g_optOffsetFwdCm      = clampf((float)(int)GetPrivateProfileIntW(L"Offset", L"fwd_cm_x10",  0, g_iniPath) / 10.0f, -15.0f, 15.0f);

    g_optColorR           = clampi((int)GetPrivateProfileIntW(L"Visuals", L"color_r", 218, g_iniPath), 0, 255);
    g_optColorG           = clampi((int)GetPrivateProfileIntW(L"Visuals", L"color_g", 246, g_iniPath), 0, 255);
    g_optColorB           = clampi((int)GetPrivateProfileIntW(L"Visuals", L"color_b", 255, g_iniPath), 0, 255);
    g_optCoreIntensityPct = clampf((float)(int)GetPrivateProfileIntW(L"Visuals", L"core_intensity_pct",  175, g_iniPath), 0.0f, 300.0f);
    g_optGlowIntensityPct = clampf((float)(int)GetPrivateProfileIntW(L"Visuals", L"glow_intensity_pct",   88, g_iniPath), 0.0f, 300.0f);
    g_optFlareIntensityPct= clampf((float)(int)GetPrivateProfileIntW(L"Visuals", L"flare_intensity_pct",  48, g_iniPath), 0.0f, 250.0f);
    g_optCoreSize         = clampf((float)(int)GetPrivateProfileIntW(L"Visuals", L"core_size_x100",       72, g_iniPath) / 100.0f, 0.30f, 3.00f);
    g_optGlowSize         = clampf((float)(int)GetPrivateProfileIntW(L"Visuals", L"glow_size_x100",       78, g_iniPath) / 100.0f, 0.30f, 3.00f);
    g_optMasterBrightPct  = clampf((float)(int)GetPrivateProfileIntW(L"Visuals", L"master_bright_pct",    95, g_iniPath), 10.0f, 250.0f);

    /* Load [ModelOffsets] */
    g_modelOverrideCount = 0;
    wchar_t secBuf[8192];
    DWORD len = GetPrivateProfileSectionW(L"ModelOffsets", secBuf, (DWORD)(sizeof(secBuf) / sizeof(secBuf[0])), g_iniPath);
    if (len > 0) {
        const wchar_t* p = secBuf;
        while (*p && g_modelOverrideCount < MAX_MODEL_OVERRIDES) {
            const wchar_t* eq = wcschr(p, L'=');
            if (eq && eq > p) {
                wchar_t wKey[128];
                size_t klen = (size_t)(eq - p);
                if (klen >= 127) klen = 127;
                memcpy(wKey, p, klen * sizeof(wchar_t));
                wKey[klen] = L'\0';
                char keyUtf8[96];
                WideCharToMultiByte(CP_UTF8, 0, wKey, -1, keyUtf8, sizeof(keyUtf8), NULL, NULL);
                float u = 0.0f, s = 0.0f, f = 0.0f;
                if (swscanf(eq + 1, L"%f,%f,%f", &u, &s, &f) == 3) {
                    set_model_override(keyUtf8, u, s, f);
                }
            }
            p += wcslen(p) + 1;
        }
    }
}

static void reset_all_defaults(void) {
    g_optEnabled           = true;
    g_optNvgOnly           = true;
    g_optRequireNvgEqp     = false;
    g_optFriendlyOnly      = true;
    g_optRequireHelmet     = true;
    g_optSyncMode          = SYNC_INDEPENDENT;
    g_optDisableOnDead     = true;
    g_optHideInFow         = true;
    g_optOccludeWalls      = false;
    g_optKeyGlobalToggle   = 'I';
    g_optKeyUnitToggle     = 0;
    g_optKeyEditorToggle   = 0;
    g_optPattern           = PATTERN_DOUBLE_PULSE;
    g_optFreqHz            = 0.68f;
    g_optDutyPct           = 11.0f;
    g_optAfterglowPct      = 42.0f;
    g_optOffsetUpCm        = 0.0f;
    g_optOffsetSideCm      = 0.0f;
    g_optOffsetFwdCm       = 0.0f;
    g_optColorR            = 218;
    g_optColorG            = 246;
    g_optColorB            = 255;
    g_optCoreIntensityPct  = 175.0f;
    g_optGlowIntensityPct  = 88.0f;
    g_optFlareIntensityPct = 48.0f;
    g_optCoreSize          = 0.72f;
    g_optGlowSize          = 0.78f;
    g_optMasterBrightPct   = 95.0f;
    g_missionIrOn          = true;
    g_unitOverrideCount    = 0;
    save_settings_ini();
}

/* =========================================================================
 * Per-Operator Toggle Table
 * ========================================================================= */

static bool is_unit_ir_enabled(uint32_t entityId) {
    for (int i = 0; i < g_unitOverrideCount; ++i) {
        if (g_unitOverrides[i].entityId == entityId) {
            return g_unitOverrides[i].enabled;
        }
    }
    return true; /* default ON when global IR is ON */
}

static void toggle_unit_ir(uint32_t entityId) {
    for (int i = 0; i < g_unitOverrideCount; ++i) {
        if (g_unitOverrides[i].entityId == entityId) {
            g_unitOverrides[i].enabled = !g_unitOverrides[i].enabled;
            return;
        }
    }
    if (g_unitOverrideCount < MAX_UNIT_OVERRIDES) {
        g_unitOverrides[g_unitOverrideCount].entityId = entityId;
        g_unitOverrides[g_unitOverrideCount].enabled  = false;
        ++g_unitOverrideCount;
    }
}

/* =========================================================================
 * .khm 3D Geometry Scanner (RAM via CModelLibrary::GetModel)
 * ========================================================================= */

static bool name_is_explicit_accessory(const char* name) {
    static const char* const k_exclude[] = {
        "strap", "chinstrap", "nvg", "goggle", "pvs", "gpnvg", "anvis", "quad",
        "mount", "shroud", "patch", "flag", "visor", "mask", "glass", "oakley",
        "eyewear", "eyepro", "earpro", "comtac", "peltor", "headset", "amp_",
        "mic", "hair", "beard", "face", "balaclava", "neck", "collar", "radio",
        "ptt", "antenna", "battery", "counterweight", "cable", "wire", "cigar",
        "torch", "flashlight", "lens", "tube"
    };
    for (size_t i = 0; i < sizeof(k_exclude) / sizeof(k_exclude[0]); ++i) {
        if (str_contains_ci(name, k_exclude[i])) return true;
    }
    return false;
}

static bool name_is_soft_headgear(const char* name) {
    static const char* const k_soft[] = {
        "cap", "boonie", "beanie", "beret", "hat", "bandana", "turban",
        "headwrap", "shemagh", "kefiy", "keffiy", "hood", "watchcap", "ballcap"
    };
    for (size_t i = 0; i < sizeof(k_soft) / sizeof(k_soft[0]); ++i) {
        if (str_contains_ci(name, k_soft[i])) return true;
    }
    return false;
}

static bool name_hints_helmet(const char* name) {
    static const char* const k_helm[] = {
        "helmet", "helm", "fast", "mich", "ach", "opscore", "ops_core",
        "airframe", "exfil", "caiman", "altyn", "nghs", "outlaw", "bump",
        "maritime", "highcut", "ballistic", "cover", "scrim", "ihps", "ech",
        "pasgt", "lwh", "crye", "tw_", "sf_"
    };
    for (size_t i = 0; i < sizeof(k_helm) / sizeof(k_helm[0]); ++i) {
        if (str_contains_ci(name, k_helm[i])) return true;
    }
    return false;
}

static bool helper_name_is_strobe(const char* name) {
    return str_contains_ci(name, "strobe") ||
           str_contains_ci(name, "ir_")    ||
           str_contains_ci(name, "_ir")    ||
           str_contains_ci(name, "beacon") ||
           str_contains_ci(name, "hlst")   ||
           str_contains_ci(name, "helstar")||
           str_contains_ci(name, "vlite")  ||
           str_contains_ci(name, "ms2000");
}

static const KhmCacheEntry* scan_or_get_khm(const char* fileName, uint32_t khmModelHash) {
    if (!fileName || !fileName[0]) return NULL;
    uint32_t h = fnv1a_32_ci(fileName);
    for (int i = 0; i < g_khmCacheCount; ++i) {
        if (g_khmCache[i].hash == h && _stricmp(g_khmCache[i].fileName, fileName) == 0) {
            return &g_khmCache[i];
        }
    }
    if (g_khmCacheCount >= MAX_KHM_CACHE) return NULL;

    KhmCacheEntry* e = &g_khmCache[g_khmCacheCount++];
    memset(e, 0, sizeof(*e));
    snprintf(e->fileName, sizeof(e->fileName), "%s", fileName);
    extract_basename_lower(fileName, e->baseName, sizeof(e->baseName));
    e->hash = h;
    e->kind = KHM_ACCESSORY;
    e->anchorLocal.x = 0.252f;
    e->anchorLocal.y = 0.0f;
    e->anchorLocal.z = 0.045f;

    /* Fast name reject for obvious straps/goggles/headsets unless filename also strongly says helmet */
    bool explicitAcc  = name_is_explicit_accessory(e->baseName);
    bool softGear     = name_is_soft_headgear(e->baseName);
    bool hintsHelm    = name_hints_helmet(e->fileName);

    if (explicitAcc && !hintsHelm) {
        e->kind = KHM_ACCESSORY;
        return e;
    }
    if (softGear && !hintsHelm) {
        e->kind = KHM_SOFT_HEADGEAR;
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
        /* Fallback heuristic if GetModel returned NULL */
        if (hintsHelm && !explicitAcc) {
            e->kind       = KHM_HELMET_SHELL;
            e->crownMaxX  = 0.250f;
            e->shellScore = 1.0f;
        }
        return e;
    }

    /* 1. Check named helpers for an explicit strobe/IR helper node */
    if (g_offModelNumHelpers >= 0 && g_offModelHelpers >= 0 && g_szObjBase > 0 &&
        g_offObjBaseName >= 0 && g_offObjBaseMatG >= 0) {
        int32_t numHelpers = *(const int32_t*)(modelDef + g_offModelNumHelpers);
        const uint8_t* helpers = *(const uint8_t* const*)(modelDef + g_offModelHelpers);
        if (helpers && numHelpers > 0 && numHelpers <= 64) {
            for (int32_t hi = 0; hi < numHelpers; ++hi) {
                const uint8_t* hObj = helpers + (size_t)hi * g_szObjBase;
                const char* hName = (const char*)(hObj + g_offObjBaseName);
                if (helper_name_is_strobe(hName)) {
                    const float* mG = (const float*)(hObj + g_offObjBaseMatG);
                    /* Matrix 4x4 row-major translation in m[3], m[7], m[11] */
                    Vec3 hp = { mG[3], mG[7], mG[11] };
                    if (isfinite(hp.x) && isfinite(hp.y) && isfinite(hp.z) &&
                        hp.x > 0.12f && hp.x < 0.40f) {
                        e->hasHelper   = true;
                        e->anchorLocal = hp;
                        break;
                    }
                }
            }
        }
    }

    /* 2. Inspect KHM::sObjectMesh geometry bounds & vertices */
    const uint8_t* mesh = *(const uint8_t* const*)(modelDef + g_offModelMesh);
    if (!mesh) return e;

    int32_t numVerts = (g_offMeshNumVerts >= 0) ? *(const int32_t*)(mesh + g_offMeshNumVerts) : 0;
    const Vec3* verts = (g_offMeshVerts >= 0) ? *(const Vec3* const*)(mesh + g_offMeshVerts) : NULL;
    Vec3 bmin = (g_offMeshMin >= 0) ? *(const Vec3*)(mesh + g_offMeshMin) : (Vec3){0, 0, 0};
    Vec3 bmax = (g_offMeshMax >= 0) ? *(const Vec3*)(mesh + g_offMeshMax) : (Vec3){0, 0, 0};

    /* Recompute true bounds from vertices if available (most reliable) */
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

    /* Geometry-based helmet shell validation in Bip001 Head space:
     *   - Chin straps peak around maxX = 0.141m -> rejected (bmax.x < 0.195f)
     *   - NVG goggles sit in front (bmax.z < 0.03f) -> rejected (bmax.z < 0.055f)
     *   - Patches / earpieces have small width/depth -> rejected
     *   - Real helmets (vanilla FAST, CIA, SWAT, BV NGHS, SF Outlaw, DK Frog, SBS)
     *     all have bmax.x in [0.22, 0.34], widthY >= 0.16, depthZ >= 0.18, bmax.z >= 0.07.
     */
    bool geomLooksLikeHelmet =
        (bmax.x >= 0.195f && bmax.x <= 0.42f) &&
        (widthY >= 0.155f && widthY <= 0.45f) &&
        (depthZ >= 0.175f && depthZ <= 0.50f) &&
        (heightX >= 0.10f) &&
        (bmax.z >= 0.055f);

    if (!geomLooksLikeHelmet) {
        e->kind = softGear ? KHM_SOFT_HEADGEAR : KHM_ACCESSORY;
        return e;
    }

    /* Even if filename contained a word like "nvg" (e.g. "helmet_with_nvg.khm"),
     * geometry confirmed it is a full helmet shell! */
    if (explicitAcc && !hintsHelm) {
        /* Accessory that happens to be big (e.g., full head balaclava/hair) */
        if (str_contains_ci(e->baseName, "hair") ||
            str_contains_ci(e->baseName, "head") ||
            str_contains_ci(e->baseName, "face") ||
            str_contains_ci(e->baseName, "balaclava") ||
            str_contains_ci(e->baseName, "mask") ||
            str_contains_ci(e->baseName, "strap")) {
            e->kind = KHM_ACCESSORY;
            return e;
        }
    }

    e->kind      = KHM_HELMET_SHELL;
    e->crownMaxX = bmax.x;
    /* Score favors real helmet-named shells + higher crown (helmet cover sits over shell) */
    e->shellScore = (hintsHelm ? 10.0f : 0.0f) + bmax.x * 10.0f + widthY + depthZ;

    /* 3. Auto-detect 3D modeled strobe bump or top-rear crown surface!
     *    Corridor: |Y| <= 0.042m (centerline), Z in [-0.020m, +0.115m] (top-rear strobe zone),
     *    X >= 0.18m (above earline).
     *    On BV sf_outlaw / dk_mc_helmet, this locks straight onto the 3D Hel-Star 6 strobe
     *    top face (~X=0.273, Y=0.000, Z=+0.079).
     *    On BV nghs_derailed, it locks onto the top-crown strobe (~X=0.268, Y=0.000, Z=+0.002).
     *    On vanilla ranger_assaulter_helmet, it locks onto the top-rear strobe (~X=0.252, Z=+0.063).
     *    On smooth domes (SWAT / CIA), it lands cleanly on the top-rear crown surface.
     */
    if (!e->hasHelper && verts && numVerts > 0 && numVerts < 200000) {
        float peakX = -1e9f;
        for (int32_t vi = 0; vi < numVerts; ++vi) {
            Vec3 v = verts[vi];
            if (fabsf(v.y) <= 0.042f && v.z >= -0.020f && v.z <= 0.115f && v.x >= 0.18f) {
                if (v.x > peakX) peakX = v.x;
            }
        }
        if (peakX > 0.18f) {
            double sy = 0.0, sz = 0.0;
            int cnt = 0;
            /* Collect top plateau vertices within 7mm of peakX */
            for (int32_t vi = 0; vi < numVerts; ++vi) {
                Vec3 v = verts[vi];
                if (fabsf(v.y) <= 0.042f && v.z >= -0.020f && v.z <= 0.115f && v.x >= peakX - 0.007f) {
                    sy += (double)v.y;
                    sz += (double)v.z;
                    ++cnt;
                }
            }
            if (cnt > 0) {
                e->anchorLocal.x = peakX + 0.006f; /* +6mm surface clearance above strobe lens */
                e->anchorLocal.y = (float)(sy / (double)cnt);
                e->anchorLocal.z = (float)(sz / (double)cnt);
            }
        } else {
            /* Smooth AABB fallback */
            e->anchorLocal.x = bmax.x + 0.006f;
            e->anchorLocal.y = 0.5f * (bmin.y + bmax.y);
            e->anchorLocal.z = 0.035f;
        }
    }

    return e;
}

/* =========================================================================
 * OpenGL 3.3 Core Additive IR Strobe Shader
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
    "uniform vec4 uParams1;\n" /* x=coreRadius, y=masterBright, z=rotAngle, w=0 */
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
    "\n"
    "    /* Layer 1: Intense LED emitter core with white-hot IIT bloom saturation */\n"
    "    float nr   = r / coreRad;\n"
    "    float core = exp(-nr * nr * 2.85) * coreInt;\n"
    "\n"
    "    /* Layer 2: Multi-band exponential optical NVG bloom halo */\n"
    "    float haloInner = exp(-r * 6.0) * 0.62;\n"
    "    float haloOuter = exp(-r * 2.5) * 0.19;\n"
    "    float glow      = (haloInner + haloOuter) * glowInt;\n"
    "\n"
    "    /* Layer 3: Optical diffraction starburst / lens flare spikes */\n"
    "    float ca = cos(uParams1.z);\n"
    "    float sa = sin(uParams1.z);\n"
    "    vec2 p1  = vec2(vUV.x * ca - vUV.y * sa, vUV.x * sa + vUV.y * ca);\n"
    "    float spH = exp(-abs(p1.y) * 32.0) * exp(-abs(p1.x) * 3.2);\n"
    "    float spV = exp(-abs(p1.x) * 32.0) * exp(-abs(p1.y) * 3.2);\n"
    "    vec2 p2  = vec2(p1.x + p1.y, p1.y - p1.x) * 0.70710678;\n"
    "    float spD = (exp(-abs(p2.y) * 44.0) * exp(-abs(p2.x) * 5.2) +\n"
    "                 exp(-abs(p2.x) * 44.0) * exp(-abs(p2.y) * 5.2)) * 0.42;\n"
    "    float flare = (spH + spV + spD) * flareInt * 0.65;\n"
    "\n"
    "    float energy = (core + glow + flare) * pulse * master * edgeFade;\n"
    "    if (energy <= 0.0005) discard;\n"
    "\n"
    "    /* Hot center slightly desaturates toward white like a real overdriven NVG phosphor tube */\n"
    "    float hotMix = clamp(core * pulse * 0.48, 0.0, 0.82);\n"
    "    vec3 rgb = mix(uColor, vec3(1.0, 1.0, 1.0), hotMix) * energy;\n"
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
    LOAD_GL(BlendFuncSeparate,     glBlendFuncSeparate);
    LOAD_GL(BlendEquationSeparate, glBlendEquationSeparate);
    LOAD_GL(BindFramebuffer,       glBindFramebuffer);
    #undef LOAD_GL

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

    g_gl.GenVertexArrays(1, &g_gl.vao);
    g_gl.ready = true;
    return true;
}

/* =========================================================================
 * Strobe / Flicker Pattern Waveform Evaluation
 * ========================================================================= */

static float eval_pulse_window(float phase, float start, float dur, float decay) {
    /* Wrap delta into [0, 1) */
    float dt = phase - start;
    if (dt < 0.0f) dt += 1.0f;
    if (dt < dur) {
        /* Fast crisp LED rise (first 12% of pulse) and crisp plateau */
        float rise = dur * 0.12f;
        if (rise > 1e-4f && dt < rise) {
            return dt / rise;
        }
        return 1.0f;
    }
    if (decay > 1e-4f) {
        float after = dt - dur;
        return expf(-after / decay);
    }
    return 0.0f;
}

static float evaluate_strobe_intensity(double timeSec, uint32_t entityId, uint32_t teamColorIdx) {
    if (g_optPattern == PATTERN_STEADY) {
        return 1.0f;
    }

    float phaseOffset = 0.0f;
    float freqScale   = 1.0f;
    if (g_optSyncMode == SYNC_INDEPENDENT) {
        /* Deterministic per-operator phase desync & subtle +-4% hardware clock drift */
        uint32_t h = entityId * 2654435761u;
        h ^= (h >> 16);
        phaseOffset = (float)(h & 0xFFFFu) / 65536.0f;
        freqScale   = 0.96f + 0.08f * ((float)((h >> 16) & 0xFFu) / 255.0f);
    } else if (g_optSyncMode == SYNC_BY_TEAM) {
        /* Operators on the same squad color blink in exact lockstep; distinct teams offset by 1/4 cycle */
        phaseOffset = (float)(teamColorIdx % 4u) * 0.25f;
        freqScale   = 1.0f;
    } else {
        /* SYNC_ALL_UNITS: exact lockstep synchronization across all operators */
        phaseOffset = 0.0f;
        freqScale   = 1.0f;
    }

    double cycles = timeSec * (double)(g_optFreqHz * freqScale) + (double)phaseOffset;
    float  phase  = (float)(cycles - floor(cycles));
    float  duty   = clampf(g_optDutyPct / 100.0f, 0.04f, 0.80f);
    float  decay  = (g_optAfterglowPct / 100.0f) * 0.085f; /* subtle phosphor tail */

    switch (g_optPattern) {
        case PATTERN_SINGLE_BLINK:
            return eval_pulse_window(phase, 0.0f, duty, decay);

        case PATTERN_DOUBLE_PULSE: {
            /* Authentic Hel-Star 6: two brisk pulses separated by a short gap, then dark pause */
            float d = clampf(duty * 0.55f, 0.03f, 0.22f);
            float p1 = eval_pulse_window(phase, 0.0f, d, decay * 0.75f);
            float p2 = eval_pulse_window(phase, d + 0.075f, d, decay);
            return (p1 > p2) ? p1 : p2;
        }

        case PATTERN_TRIPLE_PULSE: {
            float d = clampf(duty * 0.42f, 0.025f, 0.14f);
            float step = d + 0.06f;
            float p1 = eval_pulse_window(phase, 0.0f, d, decay * 0.65f);
            float p2 = eval_pulse_window(phase, step, d, decay * 0.65f);
            float p3 = eval_pulse_window(phase, step * 2.0f, d, decay);
            float m  = (p1 > p2) ? p1 : p2;
            return (m > p3) ? m : p3;
        }

        case PATTERN_IRREGULAR: {
            /* Morse-like organic tactical flicker (long-short-short) */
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
 * Human Inspection, Head-Bone / Helmet Anchor Resolution & Occlusion
 * ========================================================================= */

typedef struct ResolvedStrobe {
    Vec3     worldPos;
    uint32_t entityId;
    float    pulse;
    float    rotAngle;
} ResolvedStrobe;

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

    /* Stop 0.35m before the helmet so the operator's own body/helmet collision never self-blocks */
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
    if (g_offRayFlags >= 0) {
        *(uint32_t*)(params + g_offRayFlags) = 8u; /* solid world geometry */
    }
    if (g_offRayIgnore >= 0) {
        /* ignoreEntity is a 32-bit Entity_Common::m_id, NOT a pointer */
        *(uint32_t*)(params + g_offRayIgnore) = entityId;
    }

    bool hit = g_fnRaycastClosest(colWorld, params, result);
    if (!hit) return false;
    uint8_t blocking = *(const uint8_t*)(result + g_offRayResBlocking);
    if (!blocking) return false;
    if (g_offRayResDist >= 0) {
        float hitDist = *(const float*)(result + g_offRayResDist);
        if (hitDist > 0.05f && hitDist < testDist - 0.05f) {
            return true;
        }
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

static bool resolve_human_strobe_position(
    const uint8_t* renderer,
    const uint8_t* human,
    bool isSelected,
    Vec3* outWorldPos)
{
    if (!renderer || !human || !outWorldPos) return false;
    if (g_offRenObjPool < 0 || g_szRenderObj == 0 || g_offEntRenderObjs < 0) return false;

    const uint8_t* pool = renderer + g_offRenObjPool;
    const uint8_t* poolData  = *(const uint8_t* const*)(pool + g_offListData);
    int32_t        poolCount = *(const int32_t*)(pool + g_offListCount);
    if (!poolData || poolCount <= 0) return false;

    const uint8_t* roList    = human + g_offEntRenderObjs;
    const uint32_t* roIds    = *(const uint32_t* const*)(roList + g_offListData);
    int32_t         roCount  = *(const int32_t*)(roList + g_offListCount);
    if (!roIds || roCount <= 0 || roCount > MAX_RENDER_OBJECTS_SCAN) return false;

    const uint8_t* animMgr = (g_offEntAnimMgr >= 0) ? *(const uint8_t* const*)(human + g_offEntAnimMgr) : NULL;
    int headNodeIdx = find_head_node_index(animMgr);

    /* Scan all render objects attached to Bip001 Head */
    const KhmCacheEntry* bestHelmet = NULL;
    const uint8_t*       bestRo     = NULL;
    const KhmCacheEntry* bestSoft   = NULL;
    const uint8_t*       bestSoftRo = NULL;

    for (int32_t i = 0; i < roCount; ++i) {
        uint32_t idx = roIds[i];
        if (idx >= (uint32_t)poolCount) continue;
        const uint8_t* ro = poolData + (size_t)idx * g_szRenderObj;

        const uint8_t* tmpl = (g_offRoTemplate >= 0) ? *(const uint8_t* const*)(ro + g_offRoTemplate) : NULL;
        int32_t attachNode  = (g_offRoAttachNode >= 0) ? *(const int32_t*)(ro + g_offRoAttachNode) : -1;

        bool isHeadAttached = (headNodeIdx >= 0 && attachNode == headNodeIdx);
        if (!isHeadAttached && tmpl && g_offRoTmplAttach >= 0) {
            const char* slot = (const char*)(tmpl + g_offRoTmplAttach);
            if (slot[0] && str_contains_ci(slot, "head")) {
                isHeadAttached = true;
            }
        }
        if (!isHeadAttached) continue;

        const char* fileName = (tmpl && g_offRoTmplFileName >= 0) ? (const char*)(tmpl + g_offRoTmplFileName) : NULL;
        if (!fileName || !fileName[0]) continue;

        uint32_t khmHash = 0u;
        if (g_offRoGeom >= 0 && g_offGeomKhmHash >= 0) {
            const uint8_t* geom = *(const uint8_t* const*)(ro + g_offRoGeom);
            if (geom) khmHash = *(const uint32_t*)(geom + g_offGeomKhmHash);
        }

        const KhmCacheEntry* kc = scan_or_get_khm(fileName, khmHash);
        if (!kc) continue;

        if (kc->kind == KHM_HELMET_SHELL) {
            if (!bestHelmet || kc->shellScore > bestHelmet->shellScore) {
                bestHelmet = kc;
                bestRo     = ro;
            }
        } else if (kc->kind == KHM_SOFT_HEADGEAR) {
            if (!bestSoft) {
                bestSoft   = kc;
                bestSoftRo = ro;
            }
        }
    }

    /* Respect "Require Helmet Equipped" opt-in */
    if (!bestHelmet && g_optRequireHelmet) {
        if (isSelected) {
            g_selInfo.hasHelmet        = false;
            g_selInfo.usedFallbackBone = false;
            g_selInfo.hasModelOverride = false;
            snprintf(g_selInfo.helmetBaseName, sizeof(g_selInfo.helmetBaseName),
                     bestSoft ? "%s (Soft Gear)" : "(No Helmet)",
                     bestSoft ? bestSoft->baseName : "");
        }
        return false;
    }

    /* Compute local anchor + per-model override + global user offset (cm -> meters) */
    Vec3 scannedAnchor = { 0.245f, 0.0f, 0.030f }; /* fallback bare-head top-rear */
    const char* activeBaseName = "";
    bool usedFallback = false;

    if (bestHelmet) {
        scannedAnchor  = bestHelmet->anchorLocal;
        activeBaseName = bestHelmet->baseName;
    } else if (bestSoft) {
        scannedAnchor  = bestSoft->anchorLocal;
        activeBaseName = bestSoft->baseName;
        usedFallback   = true;
    } else {
        usedFallback   = true;
    }

    float ovUpCm = 0.0f, ovSideCm = 0.0f, ovFwdCm = 0.0f;
    const ModelOffsetOverride* modOv = find_model_override(activeBaseName);
    if (modOv) {
        ovUpCm   = modOv->upCm;
        ovSideCm = modOv->sideCm;
        ovFwdCm  = modOv->fwdCm;
    }

    /* Bip001 Head axes: +X = Up, +Y = Side, -Z = Forward (+Z = Back) */
    Vec3 localPos;
    localPos.x = scannedAnchor.x + (g_optOffsetUpCm   + ovUpCm)   * 0.01f;
    localPos.y = scannedAnchor.y + (g_optOffsetSideCm + ovSideCm) * 0.01f;
    localPos.z = scannedAnchor.z - (g_optOffsetFwdCm  + ovFwdCm)  * 0.01f;

    if (isSelected) {
        g_selInfo.hasHelmet        = (bestHelmet != NULL);
        g_selInfo.usedFallbackBone = usedFallback;
        g_selInfo.hasModelOverride = (modOv != NULL);
        g_selInfo.scannedAnchor    = scannedAnchor;
        g_selInfo.finalLocal       = localPos;
        snprintf(g_selInfo.helmetBaseName, sizeof(g_selInfo.helmetBaseName), "%s",
                 activeBaseName[0] ? activeBaseName : "(Head Bone Fallback)");
    }

    /* Transform localPos -> World Space */
    const uint8_t* chosenRo = bestRo ? bestRo : bestSoftRo;
    Vec3 entOrigin = (g_offEntOrigin >= 0) ? *(const Vec3*)(human + g_offEntOrigin) : (Vec3){0, 0, 0};

    if (chosenRo && g_offRoData >= 0 && g_offRoDataTr >= 0) {
        const uint8_t* data = chosenRo + g_offRoData;
        int32_t numBones = (g_offRoDataNumBones >= 0) ? *(const int32_t*)(data + g_offRoDataNumBones) : 0;
        const Mat3x4* tr = (const Mat3x4*)(data + g_offRoDataTr);
        if (numBones == 0 && mat3x4_is_valid(tr)) {
            Vec3 wp = mat3x4_mul_point(tr, localPos);
            /* Sanity check against entity origin to guard against uninitialized spawn frame */
            if (vec3_len(vec3_sub(wp, entOrigin)) < 3.5f) {
                *outWorldPos = wp;
                return true;
            }
        }
    }

    /* Fallback: Body sRenderObject world transform * Bip001 Head skeleton node matGlobal */
    if (animMgr && headNodeIdx >= 0 && g_offSkelNodeMatG >= 0 && g_offRoData >= 0 && g_offRoDataTr >= 0) {
        const uint8_t* skel = animMgr + g_offAnimSkel;
        const uint8_t* node = skel + g_offSkelNodes + (size_t)headNodeIdx * g_szSkelNode;
        const Mat3x4* headMat = (const Mat3x4*)(node + g_offSkelNodeMatG);
        /* Find entity's body sRenderObject (attachToNode < 0) */
        for (int32_t i = 0; i < roCount; ++i) {
            uint32_t idx = roIds[i];
            if (idx >= (uint32_t)poolCount) continue;
            const uint8_t* ro = poolData + (size_t)idx * g_szRenderObj;
            int32_t attachNode = (g_offRoAttachNode >= 0) ? *(const int32_t*)(ro + g_offRoAttachNode) : -1;
            if (attachNode >= 0) continue;
            const Mat3x4* bodyTr = (const Mat3x4*)(ro + g_offRoData + g_offRoDataTr);
            if (mat3x4_is_valid(bodyTr) && mat3x4_is_valid(headMat)) {
                Vec3 inEnt = mat3x4_mul_point(headMat, localPos);
                Vec3 wp    = mat3x4_mul_point(bodyTr, inEnt);
                if (vec3_len(vec3_sub(wp, entOrigin)) < 3.5f) {
                    *outWorldPos = wp;
                    return true;
                }
            }
        }
    }

    return false;
}

/* =========================================================================
 * Collect Active Strobes & Render via OpenGL 3.3 Additive Shader
 * ========================================================================= */

static bool is_nvg_condition_met(const uint8_t* renderer, const uint8_t* gameClient, bool anyFriendlyHasNvg) {
    if (!g_optNvgOnly) return true;

    bool nightMission = false;
    if (renderer && g_offRenMap >= 0 && g_offRenMapNight >= 0) {
        nightMission = (*(const uint8_t*)(renderer + g_offRenMap + g_offRenMapNight)) != 0;
    }
    if (!nightMission && gameClient && g_offGcIsNight >= 0) {
        nightMission = (*(const uint8_t*)(gameClient + g_offGcIsNight)) != 0;
    }
    if (!nightMission) return false;

    bool nvgRenderOn = true;
    if (renderer && g_offRenOpts >= 0 && g_offRenOptsNvg >= 0) {
        nvgRenderOn = (*(const uint8_t*)(renderer + g_offRenOpts + g_offRenOptsNvg)) != 0;
    }
    if (!nvgRenderOn) return false;

    if (g_optRequireNvgEqp && !anyFriendlyHasNvg) return false;
    return true;
}

static double get_strobe_clock_sec(const uint8_t* gameClient) {
    /* Prefer mission game time while live/replaying so strobes pause naturally when paused
     * and stay synchronized in replays; fall back to wall clock if unavailable. */
    if (gameClient && g_offGcGameTime >= 0) {
        int32_t ms = *(const int32_t*)(gameClient + g_offGcGameTime);
        if (ms > 0) return (double)ms * 0.001;
    }
    return (double)(GetTickCount64() - g_startTickMs) * 0.001;
}

static void render_helmet_ir_strobes(const uint8_t* renderer) {
    if (!g_optEnabled || !g_missionIrOn || !g_cameraReady || !renderer) return;
    if (!g_ppGameClient || !*g_ppGameClient || !g_pHumanClientList) return;
    if (g_api && g_api->GetGameState() != g_stateRunning) return;
    if (g_offListHead < 0 || g_offListNext < 0 || g_offListOwner < 0) return;

    const uint8_t* gameClient = (const uint8_t*)(*g_ppGameClient);
    const void* selectedHuman = (g_ppGameInput && *g_ppGameInput && g_fnGetSelectedHuman)
                                    ? g_fnGetSelectedHuman(*g_ppGameInput)
                                    : NULL;

    /* Reset selected operator telemetry */
    g_selInfo.hasSelected = false;

    /* Pass 1: Walk Human_Client::typeList to check NVG presence and gather candidates */
    const uint8_t* list = (const uint8_t*)g_pHumanClientList;
    const uint8_t* end  = *(const uint8_t* const*)(list + g_offListHead);
    const uint8_t* it   = *(const uint8_t* const*)(list + g_offListNext);

    const uint8_t* humans[MAX_RENDER_STROBES];
    int humanCount = 0;
    bool anyFriendlyHasNvg = false;

    for (int guard = 0; it && it != end && guard < 512; ++guard) {
        const uint8_t* h = *(const uint8_t* const*)(it + g_offListOwner);
        it = *(const uint8_t* const*)(it + g_offListNext);
        if (!h) continue;

        /* Determine faction from Human_Template::type */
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

        if ((const void*)h == selectedHuman) {
            g_selInfo.hasSelected   = true;
            g_selInfo.entityId      = (g_offEntId >= 0) ? *(const uint32_t*)(h + g_offEntId) : 0u;
            g_selInfo.unitIrEnabled = is_unit_ir_enabled(g_selInfo.entityId);
        }

        if (g_optFriendlyOnly && !isFriendly) continue;
        if (g_optDisableOnDead && hp <= 0.0f) continue;
        if (g_optHideInFow && g_offEntHiddenFow >= 0 && *(const uint8_t*)(h + g_offEntHiddenFow)) continue;

        if (humanCount < MAX_RENDER_STROBES) {
            humans[humanCount++] = h;
        }
    }

    bool nvgActive = is_nvg_condition_met(renderer, gameClient, anyFriendlyHasNvg);

    /* Even if NVG is inactive, still update telemetry for selected operator if Editor Window is open */
    if (!nvgActive && !g_uiOpen) return;

    double timeSec = get_strobe_clock_sec(gameClient);
    ResolvedStrobe strobes[MAX_RENDER_STROBES];
    int strobeCount = 0;

    for (int i = 0; i < humanCount; ++i) {
        const uint8_t* h = humans[i];
        uint32_t entId = (g_offEntId >= 0) ? *(const uint32_t*)(h + g_offEntId) : (uint32_t)(i + 1);
        bool isSel = ((const void*)h == selectedHuman);

        Vec3 worldPos;
        if (!resolve_human_strobe_position(renderer, h, isSel, &worldPos)) {
            continue;
        }

        if (!nvgActive) continue;
        if (!is_unit_ir_enabled(entId)) continue;

        uint32_t teamCol = (g_offHumanColorIdx >= 0) ? *(const uint32_t*)(h + g_offHumanColorIdx) : 0u;
        float pulse = evaluate_strobe_intensity(timeSec, entId, teamCol);
        if (pulse <= 0.002f) continue;

        if (is_occluded_by_world(gameClient, entId, g_sceneCamPos, worldPos)) continue;

        strobes[strobeCount].worldPos = worldPos;
        strobes[strobeCount].entityId = entId;
        strobes[strobeCount].pulse    = pulse;
        /* Subtle per-operator starburst orientation angle */
        strobes[strobeCount].rotAngle = ((float)((entId * 131u) % 360u) * (PI_F / 180.0f)) * 0.25f;
        ++strobeCount;
    }

    if (strobeCount <= 0) return;
    if (!init_gl_resources()) return;

    /* Save OpenGL state completely so we never interfere with DK2, TVO, or ReShade */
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

    /* Configure additive optical blending */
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

    /* Extract camera basis vectors from DK2 row-major view matrix */
    Vec3 camRight = { g_sceneView.m[0], g_sceneView.m[1], g_sceneView.m[2] };
    Vec3 camUp    = { g_sceneView.m[4], g_sceneView.m[5], g_sceneView.m[6] };
    float rLen = vec3_len(camRight);
    float uLen = vec3_len(camUp);
    if (rLen > 1e-4f) { camRight.x /= rLen; camRight.y /= rLen; camRight.z /= rLen; }
    if (uLen > 1e-4f) { camUp.x    /= uLen; camUp.y    /= uLen; camUp.z    /= uLen; }

    g_gl.Uniform3f(g_gl.uCamRight, camRight.x, camRight.y, camRight.z);
    g_gl.Uniform3f(g_gl.uCamUp,    camUp.x,    camUp.y,    camUp.z);

    float colR = (float)g_optColorR / 255.0f;
    float colG = (float)g_optColorG / 255.0f;
    float colB = (float)g_optColorB / 255.0f;
    g_gl.Uniform3f(g_gl.uColor, colR, colG, colB);

    float coreInt   = g_optCoreIntensityPct  * 0.01f;
    float glowInt   = g_optGlowIntensityPct  * 0.01f;
    float flareInt  = g_optFlareIntensityPct * 0.01f;
    float masterBr  = g_optMasterBrightPct   * 0.01f;
    float baseHalf  = 0.28f * g_optGlowSize;
    float coreRadN  = clampf(0.082f * (g_optCoreSize / (g_optGlowSize > 0.25f ? g_optGlowSize : 0.25f)), 0.02f, 0.45f);

    for (int i = 0; i < strobeCount; ++i) {
        Vec3 wp = strobes[i].worldPos;
        float dist = vec3_len(vec3_sub(wp, g_sceneCamPos));
        /* Keep realistic 3D world scale up close, with subtle minimum readable footprint when zoomed way out */
        float halfSize = baseHalf;
        float minZoomHalf = dist * 0.0115f * g_optGlowSize;
        if (minZoomHalf > halfSize) halfSize = minZoomHalf;

        g_gl.Uniform3f(g_gl.uWorldPos, wp.x, wp.y, wp.z);
        g_gl.Uniform1f(g_gl.uHalfSize, halfSize);
        g_gl.Uniform4f(g_gl.uParams0,  strobes[i].pulse, coreInt, glowInt, flareInt);
        g_gl.Uniform4f(g_gl.uParams1,  coreRadN, masterBr, strobes[i].rotAngle, 0.0f);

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
 * Safe Hooks (RenderSceneSolid, RenderSceneUI, RenderGame)
 * ========================================================================= */

static int hook_render_scene_solid_pre(DK2ML_Regs* regs, void* user) {
    (void)user;
    const uint8_t* renderer = (const uint8_t*)DK2ML_Arg(regs, 0);
    if (renderer && g_offRenCamera >= 0 && g_offCamMatView >= 0 && g_offCamMatProj >= 0) {
        const uint8_t* cam = renderer + g_offRenCamera;
        g_sceneView = *(const Mat4*)(cam + g_offCamMatView);
        g_sceneProj = *(const Mat4*)(cam + g_offCamMatProj);
        if (g_offCamPos >= 0) {
            g_sceneCamPos = *(const Vec3*)(cam + g_offCamPos);
        }
        g_cameraReady = true;
    }
    return DK2ML_CALL_ORIGINAL;
}

static int hook_render_scene_ui_pre(DK2ML_Regs* regs, void* user) {
    (void)user;
    if (g_deferredReplayDraw) return DK2ML_CALL_ORIGINAL;
    const uint8_t* renderer = (const uint8_t*)DK2ML_Arg(regs, 0);
    if (renderer && g_ppRenderer && renderer == (const uint8_t*)(*g_ppRenderer)) {
        render_helmet_ir_strobes(renderer);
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
        render_helmet_ir_strobes((const uint8_t*)(uintptr_t)regs->scratch[0]);

        g_gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevFb);
        glViewport(prevVp[0], prevVp[1], prevVp[2], prevVp[3]);
    }
    g_deferredReplayDraw = false;
}

/* =========================================================================
 * Live In-Mission ImGui Editor Window (Zero ImGui::Begin ABI dependency)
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
    ui_text(dl, x + w - 72.0f, y, IM_COL32(160, 240, 195, 255), valStr);

    float sy = y + 17.0f;
    float sh = 12.0f;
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

static void draw_live_editor_window(void) {
    if (!g_uiOpen || !g_fnGetFgList || !g_fnAddRectFilled || !g_fnAddText4) return;
    void* dl = g_fnGetFgList();
    if (!dl) return;

    Vec2 disp = get_display_size();
    Vec2 mp   = { 0.0f, 0.0f };
    get_mouse_pos_client(&mp);

    bool focused = (g_api && g_api->IsGameFocused() != 0);
    bool lmbDown = focused && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
    bool clicked = (lmbDown && !g_prevLmbDown);
    if (!lmbDown) {
        if (g_uiActiveSlider >= 0) save_settings_ini();
        g_uiActiveSlider = -1;
        g_uiDragging     = false;
    }
    g_prevLmbDown = lmbDown;

    /* Keybind capture mode */
    if (g_uiCaptureKeyTarget != 0 && focused) {
        if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) {
            g_uiCaptureKeyTarget = 0;
        } else {
            for (int vk = 0x08; vk <= 0xFE; ++vk) {
                if (vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_ESCAPE) continue;
                if (GetAsyncKeyState(vk) & 0x8000) {
                    int setVk = (vk == VK_BACK) ? 0 : vk;
                    if (g_uiCaptureKeyTarget == 1) g_optKeyGlobalToggle = setVk;
                    else if (g_uiCaptureKeyTarget == 2) g_optKeyUnitToggle = setVk;
                    else if (g_uiCaptureKeyTarget == 3) g_optKeyEditorToggle = setVk;
                    g_uiCaptureKeyTarget = 0;
                    save_settings_ini();
                    break;
                }
            }
        }
    }

    const float winW = 410.0f;
    const float winH = 548.0f;
    g_uiPos.x = clampf(g_uiPos.x, 8.0f, disp.x - winW - 8.0f);
    g_uiPos.y = clampf(g_uiPos.y, 8.0f, disp.y - winH - 8.0f);

    float wx = g_uiPos.x, wy = g_uiPos.y;

    /* Drag titlebar */
    if (clicked && pt_in_rect(mp, wx, wy, wx + winW - 34.0f, wy + 28.0f)) {
        g_uiDragging   = true;
        g_uiDragOffset.x = mp.x - wx;
        g_uiDragOffset.y = mp.y - wy;
    }
    if (g_uiDragging && lmbDown) {
        g_uiPos.x = mp.x - g_uiDragOffset.x;
        g_uiPos.y = mp.y - g_uiDragOffset.y;
        wx = g_uiPos.x;
        wy = g_uiPos.y;
    }

    /* Window frame */
    ui_rect_filled(dl, wx, wy, wx + winW, wy + winH, IM_COL32(16, 20, 26, 238), 6.0f);
    ui_rect_filled(dl, wx, wy, wx + winW, wy + 28.0f, IM_COL32(28, 38, 46, 250), 6.0f);
    ui_rect(dl, wx, wy, wx + winW, wy + winH, IM_COL32(82, 185, 130, 210), 6.0f, 1.5f);
    ui_text(dl, wx + 12.0f, wy + 7.0f, IM_COL32(190, 255, 215, 255), "FLICKERING IN THE DARK  v1.0");

    /* Close button */
    if (ui_button(dl, mp, clicked, wx + winW - 28.0f, wy + 4.0f, 22.0f, 20.0f,
                  "X", IM_COL32(120, 42, 42, 230), IM_COL32(185, 55, 55, 255))) {
        g_uiOpen = false;
        return;
    }

    /* Tabs */
    float ty = wy + 34.0f;
    float tw = (winW - 28.0f) / 3.0f;
    const char* tabLabels[3] = { "Strobe & Visuals", "3D Offset & KHM", "Filters & Keys" };
    for (int t = 0; t < 3; ++t) {
        uint32_t bg = (g_uiTab == t) ? IM_COL32(55, 140, 95, 255) : IM_COL32(34, 40, 48, 235);
        if (ui_button(dl, mp, clicked, wx + 10.0f + t * (tw + 4.0f), ty, tw, 24.0f,
                      tabLabels[t], bg, IM_COL32(72, 168, 118, 255))) {
            g_uiTab = t;
        }
    }

    float cx = wx + 14.0f;
    float cw = winW - 28.0f;
    float y  = ty + 32.0f;
    char  buf[128];

    if (g_uiTab == 0) {
        /* --- TAB 0: STROBE & VISUALS --- */
        ui_text(dl, cx, y, IM_COL32(150, 220, 185, 255), "Strobe Pattern:");
        if (ui_button(dl, mp, clicked, cx + 110.0f, y - 3.0f, cw - 110.0f, 22.0f,
                      k_patternNames[g_optPattern], IM_COL32(38, 46, 56, 255), IM_COL32(58, 72, 86, 255))) {
            g_optPattern = (g_optPattern + 1) % PATTERN_COUNT;
            save_settings_ini();
        }
        y += 26.0f;

        ui_text(dl, cx, y, IM_COL32(150, 220, 185, 255), "Unit Sync:");
        if (ui_button(dl, mp, clicked, cx + 110.0f, y - 3.0f, cw - 110.0f, 22.0f,
                      k_syncModeNames[g_optSyncMode],
                      (g_optSyncMode != SYNC_INDEPENDENT) ? IM_COL32(45, 110, 78, 255) : IM_COL32(38, 46, 56, 255),
                      (g_optSyncMode != SYNC_INDEPENDENT) ? IM_COL32(62, 145, 102, 255) : IM_COL32(58, 72, 86, 255))) {
            g_optSyncMode = (g_optSyncMode + 1) % SYNC_MODE_COUNT;
            save_settings_ini();
        }
        y += 28.0f;

        snprintf(buf, sizeof(buf), "%.2f Hz", g_optFreqHz);
        ui_slider_float(dl, mp, lmbDown, clicked, 1, cx, y, cw, "Flicker Frequency", buf, &g_optFreqHz, 0.20f, 5.00f);
        y += 34.0f;

        snprintf(buf, sizeof(buf), "%.0f%%", g_optDutyPct);
        ui_slider_float(dl, mp, lmbDown, clicked, 2, cx, y, cw, "Flash Duration (Duty)", buf, &g_optDutyPct, 5.0f, 80.0f);
        y += 34.0f;

        snprintf(buf, sizeof(buf), "%.0f%%", g_optAfterglowPct);
        ui_slider_float(dl, mp, lmbDown, clicked, 3, cx, y, cw, "Phosphor Afterglow", buf, &g_optAfterglowPct, 0.0f, 100.0f);
        y += 37.0f;

        /* Color Presets + Swatch */
        ui_text(dl, cx, y, IM_COL32(150, 220, 185, 255), "Color Presets:");
        ui_rect_filled(dl, cx + cw - 44.0f, y - 2.0f, cx + cw, y + 16.0f,
                       IM_COL32(g_optColorR, g_optColorG, g_optColorB, 255), 3.0f);
        ui_rect(dl, cx + cw - 44.0f, y - 2.0f, cx + cw, y + 16.0f, IM_COL32(255, 255, 255, 210), 3.0f, 1.0f);
        y += 20.0f;

        static const struct { const char* name; int r, g, b; } k_presets[6] = {
            { "WP IR",  218, 246, 255 },
            { "P43 IR", 155, 255, 178 },
            { "HotWht", 242, 248, 255 },
            { "Amber",  255, 192,  82 },
            { "Red",    255,  72,  62 },
            { "Blue",    78, 156, 255 }
        };
        float pw = (cw - 20.0f) / 6.0f;
        for (int p = 0; p < 6; ++p) {
            if (ui_button(dl, mp, clicked, cx + p * (pw + 4.0f), y, pw, 21.0f,
                          k_presets[p].name, IM_COL32(36, 44, 54, 255), IM_COL32(60, 74, 88, 255))) {
                g_optColorR = k_presets[p].r;
                g_optColorG = k_presets[p].g;
                g_optColorB = k_presets[p].b;
                save_settings_ini();
            }
        }
        y += 27.0f;

        float rf = (float)g_optColorR, gf = (float)g_optColorG, bf = (float)g_optColorB;
        float rgbW = (cw - 16.0f) / 3.0f;
        snprintf(buf, sizeof(buf), "%d", g_optColorR);
        if (ui_slider_float(dl, mp, lmbDown, clicked, 4, cx, y, rgbW, "R", buf, &rf, 0.0f, 255.0f)) g_optColorR = (int)lroundf(rf);
        snprintf(buf, sizeof(buf), "%d", g_optColorG);
        if (ui_slider_float(dl, mp, lmbDown, clicked, 5, cx + rgbW + 8.0f, y, rgbW, "G", buf, &gf, 0.0f, 255.0f)) g_optColorG = (int)lroundf(gf);
        snprintf(buf, sizeof(buf), "%d", g_optColorB);
        if (ui_slider_float(dl, mp, lmbDown, clicked, 6, cx + (rgbW + 8.0f) * 2.0f, y, rgbW, "B", buf, &bf, 0.0f, 255.0f)) g_optColorB = (int)lroundf(bf);
        y += 37.0f;

        snprintf(buf, sizeof(buf), "%.0f%%", g_optCoreIntensityPct);
        ui_slider_float(dl, mp, lmbDown, clicked, 7, cx, y, cw, "Core Flare Intensity", buf, &g_optCoreIntensityPct, 0.0f, 300.0f);
        y += 34.0f;

        snprintf(buf, sizeof(buf), "%.0f%%", g_optGlowIntensityPct);
        ui_slider_float(dl, mp, lmbDown, clicked, 8, cx, y, cw, "Outer Glow Intensity", buf, &g_optGlowIntensityPct, 0.0f, 300.0f);
        y += 34.0f;

        snprintf(buf, sizeof(buf), "%.0f%%", g_optFlareIntensityPct);
        ui_slider_float(dl, mp, lmbDown, clicked, 9, cx, y, cw, "Starburst Lens Flare", buf, &g_optFlareIntensityPct, 0.0f, 250.0f);
        y += 34.0f;

        float halfW = (cw - 12.0f) * 0.5f;
        snprintf(buf, sizeof(buf), "%.2fx", g_optCoreSize);
        ui_slider_float(dl, mp, lmbDown, clicked, 10, cx, y, halfW, "Core Size", buf, &g_optCoreSize, 0.30f, 3.00f);
        snprintf(buf, sizeof(buf), "%.2fx", g_optGlowSize);
        ui_slider_float(dl, mp, lmbDown, clicked, 11, cx + halfW + 12.0f, y, halfW, "Glow Radius", buf, &g_optGlowSize, 0.30f, 3.00f);
        y += 34.0f;

        snprintf(buf, sizeof(buf), "%.0f%%", g_optMasterBrightPct);
        ui_slider_float(dl, mp, lmbDown, clicked, 12, cx, y, cw, "Master Brightness", buf, &g_optMasterBrightPct, 10.0f, 250.0f);

    } else if (g_uiTab == 1) {
        /* --- TAB 1: 3D OFFSET & KHM SCANNER --- */
        ui_rect_filled(dl, cx, y, cx + cw, y + 92.0f, IM_COL32(24, 30, 38, 245), 4.0f);
        ui_rect(dl, cx, y, cx + cw, y + 92.0f, IM_COL32(75, 130, 105, 180), 4.0f, 1.0f);

        ui_text(dl, cx + 8.0f, y + 6.0f, IM_COL32(150, 235, 190, 255), "Selected Operator KHM Telemetry");
        if (g_selInfo.hasSelected) {
            snprintf(buf, sizeof(buf), "Mesh: %s", g_selInfo.helmetBaseName);
            ui_text(dl, cx + 8.0f, y + 26.0f, IM_COL32(235, 242, 248, 255), buf);
            snprintf(buf, sizeof(buf), "Auto-Scan (cm): Up %.1f | Side %.1f | Back %.1f",
                     g_selInfo.scannedAnchor.x * 100.0f,
                     g_selInfo.scannedAnchor.y * 100.0f,
                     g_selInfo.scannedAnchor.z * 100.0f);
            ui_text(dl, cx + 8.0f, y + 46.0f, IM_COL32(185, 210, 225, 255), buf);
            snprintf(buf, sizeof(buf), "Status: %s | Unit IR: %s | Override: %s",
                     g_selInfo.hasHelmet ? "Helmet KHM" : (g_selInfo.usedFallbackBone ? "Head Fallback" : "No Helmet"),
                     g_selInfo.unitIrEnabled ? "ON" : "OFF",
                     g_selInfo.hasModelOverride ? "ACTIVE" : "None");
            ui_text(dl, cx + 8.0f, y + 66.0f, IM_COL32(170, 225, 195, 255), buf);
        } else {
            ui_text(dl, cx + 8.0f, y + 34.0f, IM_COL32(175, 185, 195, 255),
                    "Select an operator in-mission to inspect their .khm helmet.");
        }
        y += 106.0f;

        ui_text(dl, cx, y, IM_COL32(150, 220, 185, 255), "Global 3D Fine-Tune Offset (Head-Bone Local):");
        y += 22.0f;

        snprintf(buf, sizeof(buf), "%+.1f cm", g_optOffsetUpCm);
        ui_slider_float(dl, mp, lmbDown, clicked, 20, cx, y, cw, "Up / Down (+Up / -Down)", buf, &g_optOffsetUpCm, -15.0f, 15.0f);
        y += 38.0f;

        snprintf(buf, sizeof(buf), "%+.1f cm", g_optOffsetSideCm);
        ui_slider_float(dl, mp, lmbDown, clicked, 21, cx, y, cw, "Left / Right (+Left / -Right)", buf, &g_optOffsetSideCm, -15.0f, 15.0f);
        y += 38.0f;

        snprintf(buf, sizeof(buf), "%+.1f cm", g_optOffsetFwdCm);
        ui_slider_float(dl, mp, lmbDown, clicked, 22, cx, y, cw, "Forward / Back (+Fwd / -Back)", buf, &g_optOffsetFwdCm, -15.0f, 15.0f);
        y += 44.0f;

        if (ui_button(dl, mp, clicked, cx, y, cw, 24.0f, "Zero Global 3D Offset (Use Pure KHM Auto-Scan)",
                      IM_COL32(42, 50, 60, 255), IM_COL32(62, 74, 88, 255))) {
            g_optOffsetUpCm = g_optOffsetSideCm = g_optOffsetFwdCm = 0.0f;
            save_settings_ini();
        }
        y += 34.0f;

        /* Per-KHM Model Override Save / Clear */
        if (g_selInfo.hasSelected && g_selInfo.hasHelmet && g_selInfo.helmetBaseName[0]) {
            if (ui_button(dl, mp, clicked, cx, y, cw, 24.0f, "Bake Current Global Offset into Selected Helmet .khm",
                          IM_COL32(45, 110, 78, 255), IM_COL32(62, 145, 102, 255))) {
                const ModelOffsetOverride* prev = find_model_override(g_selInfo.helmetBaseName);
                float nu = (prev ? prev->upCm   : 0.0f) + g_optOffsetUpCm;
                float ns = (prev ? prev->sideCm : 0.0f) + g_optOffsetSideCm;
                float nf = (prev ? prev->fwdCm  : 0.0f) + g_optOffsetFwdCm;
                set_model_override(g_selInfo.helmetBaseName, nu, ns, nf);
                g_optOffsetUpCm = g_optOffsetSideCm = g_optOffsetFwdCm = 0.0f;
                save_settings_ini();
            }
            y += 30.0f;
            if (g_selInfo.hasModelOverride) {
                if (ui_button(dl, mp, clicked, cx, y, cw, 24.0f, "Remove Per-Model Override for Selected .khm",
                              IM_COL32(115, 48, 48, 255), IM_COL32(155, 62, 62, 255))) {
                    remove_model_override(g_selInfo.helmetBaseName);
                    save_settings_ini();
                }
                y += 30.0f;
            }
        }

        if (g_selInfo.hasSelected) {
            if (ui_button(dl, mp, clicked, cx, y, cw, 24.0f,
                          g_selInfo.unitIrEnabled ? "Turn OFF IR for Selected Operator" : "Turn ON IR for Selected Operator",
                          IM_COL32(45, 58, 72, 255), IM_COL32(68, 88, 108, 255))) {
                toggle_unit_ir(g_selInfo.entityId);
            }
        }

    } else {
        /* --- TAB 2: FILTERS & KEYBINDS --- */
        ui_checkbox(dl, mp, clicked, cx, y, cw, "Enable Helmet IR Strobes (Master)", &g_optEnabled); y += 24.0f;
        ui_checkbox(dl, mp, clicked, cx, y, cw, "NVG / Night-Only Mode (True IR)", &g_optNvgOnly); y += 24.0f;
        ui_checkbox(dl, mp, clicked, cx, y, cw, "Require Friendly NVG Equipped on Night Map", &g_optRequireNvgEqp); y += 24.0f;
        ui_checkbox(dl, mp, clicked, cx, y, cw, "Friendly Operators Only", &g_optFriendlyOnly); y += 24.0f;
        ui_checkbox(dl, mp, clicked, cx, y, cw, "Require Helmet Equipped (Skip Caps/Bare Heads)", &g_optRequireHelmet); y += 24.0f;
        {
            bool syncAll = (g_optSyncMode == SYNC_ALL_UNITS);
            if (ui_checkbox(dl, mp, clicked, cx, y, cw, "Sync Flickering Across All Units", &syncAll)) {
                g_optSyncMode = syncAll ? SYNC_ALL_UNITS : SYNC_INDEPENDENT;
                save_settings_ini();
            }
        }
        y += 24.0f;
        ui_checkbox(dl, mp, clicked, cx, y, cw, "Disable on Downed / Dead Operators", &g_optDisableOnDead); y += 24.0f;
        ui_checkbox(dl, mp, clicked, cx, y, cw, "Hide in Fog of War", &g_optHideInFow); y += 24.0f;
        ui_checkbox(dl, mp, clicked, cx, y, cw, "Occlude Behind Walls & Roofs (3D Raycast)", &g_optOccludeWalls); y += 30.0f;

        ui_text(dl, cx, y, IM_COL32(150, 220, 185, 255), "Keybinds (Click -> Press Key, Backspace=Clear, Esc=Cancel):");
        y += 22.0f;

        char kName[32];
        vk_to_name(g_optKeyGlobalToggle, kName, sizeof(kName));
        snprintf(buf, sizeof(buf), "Global IR On/Off Key:  [ %s ]", (g_uiCaptureKeyTarget == 1) ? "Press Key..." : kName);
        if (ui_button(dl, mp, clicked, cx, y, cw, 24.0f, buf, IM_COL32(38, 46, 56, 255), IM_COL32(58, 72, 86, 255))) {
            g_uiCaptureKeyTarget = 1;
        }
        y += 28.0f;

        vk_to_name(g_optKeyUnitToggle, kName, sizeof(kName));
        snprintf(buf, sizeof(buf), "Selected Operator Toggle Key:  [ %s ]", (g_uiCaptureKeyTarget == 2) ? "Press Key..." : kName);
        if (ui_button(dl, mp, clicked, cx, y, cw, 24.0f, buf, IM_COL32(38, 46, 56, 255), IM_COL32(58, 72, 86, 255))) {
            g_uiCaptureKeyTarget = 2;
        }
        y += 28.0f;

        vk_to_name(g_optKeyEditorToggle, kName, sizeof(kName));
        snprintf(buf, sizeof(buf), "Live Editor Window Hotkey:  [ %s ]", (g_uiCaptureKeyTarget == 3) ? "Press Key..." : kName);
        if (ui_button(dl, mp, clicked, cx, y, cw, 24.0f, buf, IM_COL32(38, 46, 56, 255), IM_COL32(58, 72, 86, 255))) {
            g_uiCaptureKeyTarget = 3;
        }
        y += 34.0f;

        if (ui_button(dl, mp, clicked, cx, y, cw, 26.0f, "Reset All Settings to Defaults",
                      IM_COL32(115, 45, 45, 255), IM_COL32(160, 58, 58, 255))) {
            reset_all_defaults();
        }
    }

    /* Footer status bar */
    snprintf(buf, sizeof(buf), "Mission IR: %s  |  Cached KHMs: %d  |  Overrides: %d",
             (g_optEnabled && g_missionIrOn) ? "ACTIVE" : "OFF",
             g_khmCacheCount, g_modelOverrideCount);
    ui_text(dl, cx, wy + winH - 22.0f, IM_COL32(145, 165, 180, 255), buf);
}

/* =========================================================================
 * Events: Frame Input Polling, Map Load Reset, Esc Menu Button
 * ========================================================================= */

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
        return;
    }

    /* Handle keybinds when game is focused and not capturing a rebind */
    if (g_api->IsGameFocused() && g_uiCaptureKeyTarget == 0) {
        bool menuOpen = is_game_menu_open();

        /* Global IR On/Off keybind */
        if (g_optKeyGlobalToggle > 0 && !menuOpen) {
            bool down = (GetAsyncKeyState(g_optKeyGlobalToggle) & 0x8000) != 0;
            if (down && !g_prevKeyGlobal) {
                g_missionIrOn = !g_missionIrOn;
                g_api->Log("HelmetIR: mission strobes toggled %s", g_missionIrOn ? "ON" : "OFF");
            }
            g_prevKeyGlobal = down;
        } else {
            g_prevKeyGlobal = false;
        }

        /* Selected operator IR toggle keybind */
        if (g_optKeyUnitToggle > 0 && !menuOpen) {
            bool down = (GetAsyncKeyState(g_optKeyUnitToggle) & 0x8000) != 0;
            if (down && !g_prevKeyUnit && g_ppGameInput && *g_ppGameInput && g_fnGetSelectedHuman) {
                const uint8_t* sel = (const uint8_t*)g_fnGetSelectedHuman(*g_ppGameInput);
                if (sel && g_offEntId >= 0) {
                    uint32_t id = *(const uint32_t*)(sel + g_offEntId);
                    toggle_unit_ir(id);
                }
            }
            g_prevKeyUnit = down;
        } else {
            g_prevKeyUnit = false;
        }

        /* Live Editor Window hotkey */
        if (g_optKeyEditorToggle > 0) {
            bool down = (GetAsyncKeyState(g_optKeyEditorToggle) & 0x8000) != 0;
            if (down && !g_prevKeyEditor) {
                g_uiOpen = !g_uiOpen;
            }
            g_prevKeyEditor = down;
        } else {
            g_prevKeyEditor = false;
        }
    }

    if (g_uiOpen) {
        draw_live_editor_window();
    }
}

static void on_map_loaded(const DK2ML_Event* ev, void* user) {
    (void)ev; (void)user;
    g_missionIrOn       = true;
    g_unitOverrideCount = 0;
    g_cameraReady       = false;
    g_deferredReplayDraw = false;
}

static void on_esc_menu_button(void* item, float x, float y, void* user) {
    (void)item; (void)x; (void)y; (void)user;
    g_uiOpen = !g_uiOpen;
}

/* =========================================================================
 * dk2ml Modloader Options Registration
 * ========================================================================= */

static void on_opt_changed(const DK2ML_Option* opt, void* user) {
    (void)opt; (void)user;
    save_settings_ini();
}

static void on_opt_reset_clicked(const DK2ML_Option* opt, void* user) {
    (void)opt; (void)user;
    reset_all_defaults();
}

static void register_options(void) {
    DK2ML_Option opts[] = {
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_HEADER, .label = "[ 1 ] General & Opt-In Filters" },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Enable Helmet IR Strobes",
          .tooltip = "Master toggle for realistic helmet-mounted IR strobes.",
          .value = &g_optEnabled, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "NVG / Night-Only Mode (True IR)",
          .tooltip = "When ON, IR strobes are invisible in daylight and illuminate on night maps with NVG active. Turn OFF for visible-spectrum strobes on any map.",
          .value = &g_optNvgOnly, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Require Friendly NVG Equipped",
          .tooltip = "Strict True IR: on night maps, only show IR strobes if at least one alive friendly operator has NVG equipped.",
          .value = &g_optRequireNvgEqp, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Friendly Operators Only",
          .tooltip = "Limit helmet IR strobes to friendly operators (HUMAN_GOODGUY).",
          .value = &g_optFriendlyOnly, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Require Helmet Equipped (.khm Scan)",
          .tooltip = "Automatically scans Bip001 Head .khm meshes (vanilla, Blue Vector, and workshop mods). Skips bare heads, caps, and boonies.",
          .value = &g_optRequireHelmet, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Disable on Downed / Dead",
          .tooltip = "Turns off helmet IR strobes on incapacitated or KIA operators.",
          .value = &g_optDisableOnDead, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Hide in Fog of War",
          .tooltip = "Hides IR strobes on operators currently concealed by Fog of War.",
          .value = &g_optHideInFow, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BOOL,   .label = "Occlude Behind Walls & Roofs",
          .tooltip = "Performs a 3D line-of-sight check from the camera to each helmet strobe so roofs and solid walls block it naturally.",
          .value = &g_optOccludeWalls, .onChange = on_opt_changed },

        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_HEADER, .label = "[ 2 ] Keybinds" },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_KEY,    .label = "Global IR On/Off Keybind",
          .tooltip = "Toggle helmet IR strobes On/Off mid-mission (default: I).",
          .value = &g_optKeyGlobalToggle, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_KEY,    .label = "Selected Operator IR Toggle Key",
          .tooltip = "Optional keybind to toggle the IR strobe for only the currently selected operator.",
          .value = &g_optKeyUnitToggle, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_KEY,    .label = "Live Editor Window Hotkey",
          .tooltip = "Optional hotkey to open/close the in-mission Helmet IR settings window (also accessible via Esc -> HELMET IR).",
          .value = &g_optKeyEditorToggle, .onChange = on_opt_changed },

        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_HEADER, .label = "[ 3 ] Strobe & Flicker Behavior" },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Strobe Pattern",
          .tooltip = "Select authentic strobe signature: Steady, Single Blink (MS2000), Double-Pulse (Hel-Star 6), Triple-Pulse, or Irregular Flicker.",
          .value = &g_optPattern, .choices = k_patternNames, .choiceCount = PATTERN_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_CHOICE, .label = "Unit Flicker Sync Mode",
          .tooltip = "Choose whether each operator flashes independently (desynced), all units blink in lockstep together, or units sharing a team color blink together.",
          .value = &g_optSyncMode, .choices = k_syncModeNames, .choiceCount = SYNC_MODE_COUNT, .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "Flicker Frequency (Hz)",
          .tooltip = "How often the IR strobe cycles per second (0.20 Hz = every 5s, 1.0 Hz = once/sec, up to 5.0 Hz).",
          .value = &g_optFreqHz, .min = 0.20f, .max = 5.00f, .format = "%.2f Hz", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "Flash Duration (%)",
          .tooltip = "Duty cycle percentage of each flash pulse (5% = crisp strobe snap, 80% = long beacon).",
          .value = &g_optDutyPct, .min = 5.0f, .max = 80.0f, .format = "%.0f%%", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "NVG Phosphor Afterglow (%)",
          .tooltip = "Subtle optical phosphor decay tail after each flash.",
          .value = &g_optAfterglowPct, .min = 0.0f, .max = 100.0f, .format = "%.0f%%", .onChange = on_opt_changed },

        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_HEADER, .label = "[ 4 ] 3D Placement Offset (Head-Bone Local)" },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "3D Offset: Up / Down (cm)",
          .tooltip = "Fine-tune height above the auto-scanned .khm helmet crown/strobe (+Up / -Down).",
          .value = &g_optOffsetUpCm, .min = -15.0f, .max = 15.0f, .format = "%+.1f cm", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "3D Offset: Left / Right (cm)",
          .tooltip = "Fine-tune lateral position on the helmet (+Left / -Right).",
          .value = &g_optOffsetSideCm, .min = -15.0f, .max = 15.0f, .format = "%+.1f cm", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "3D Offset: Forward / Back (cm)",
          .tooltip = "Fine-tune front-to-back placement on the helmet (+Forward / -Back).",
          .value = &g_optOffsetFwdCm, .min = -15.0f, .max = 15.0f, .format = "%+.1f cm", .onChange = on_opt_changed },

        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_HEADER, .label = "[ 5 ] Color, Glow & Optical Flare" },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_INT,    .label = "Color Red (R)",
          .value = &g_optColorR, .min = 0.0f, .max = 255.0f, .format = "%d", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_INT,    .label = "Color Green (G)",
          .value = &g_optColorG, .min = 0.0f, .max = 255.0f, .format = "%d", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_INT,    .label = "Color Blue (B)",
          .value = &g_optColorB, .min = 0.0f, .max = 255.0f, .format = "%d", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "Core Flare Intensity (%)",
          .tooltip = "Brightness of the intense inner LED emitter core.",
          .value = &g_optCoreIntensityPct, .min = 0.0f, .max = 300.0f, .format = "%.0f%%", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "Outer Glow Intensity (%)",
          .tooltip = "Brightness of the soft additive NVG bloom halo.",
          .value = &g_optGlowIntensityPct, .min = 0.0f, .max = 300.0f, .format = "%.0f%%", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "Optical Starburst / Lens Flare (%)",
          .tooltip = "Intensity of the cross-diffraction lens flare spikes.",
          .value = &g_optFlareIntensityPct, .min = 0.0f, .max = 250.0f, .format = "%.0f%%", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "Core Size Multiplier",
          .value = &g_optCoreSize, .min = 0.30f, .max = 3.00f, .format = "%.2fx", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "Glow Radius Multiplier",
          .value = &g_optGlowSize, .min = 0.30f, .max = 3.00f, .format = "%.2fx", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_FLOAT,  .label = "Master Brightness (%)",
          .value = &g_optMasterBrightPct, .min = 10.0f, .max = 250.0f, .format = "%.0f%%", .onChange = on_opt_changed },
        { .structSize = sizeof(DK2ML_Option), .type = DK2ML_OPTION_BUTTON, .label = "Reset All Helmet IR Settings",
          .tooltip = "Restore all Realistic Helmet IR settings to factory defaults.",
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

    /* Enums */
    int64_t ev = 0;
    if (g_api->GetEnumValue("GameClient::eCGameState", "CGAMESTATE_RUNNING", &ev) == DK2ML_OK) g_stateRunning = ev;
    if (g_api->GetEnumValue("eHumanType", "HUMAN_GOODGUY", &ev) == DK2ML_OK) g_humanGoodGuy = ev;

    /* Field offsets */
    g_offListHead   = g_api->GetFieldOffset("LinkedList<Human_Client>", "head");
    g_offListNext   = g_api->GetFieldOffset("LinkedList<Human_Client>", "next");
    g_offListOwner  = g_api->GetFieldOffset("LinkedList<Human_Client>", "owner");

    g_offGcColWorld   = g_api->GetFieldOffset("GameCommon", "m_pCollisionWorld");
    g_offGcIsNight    = g_api->GetFieldOffset("GameCommon", "m_isNightTime");
    g_offGcGameTime   = g_api->GetFieldOffset("GameCommon", "m_gameTime");
    g_offGcClientTime = g_api->GetFieldOffset("GameClient", "m_clientTime");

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
    g_offMeshMin         = g_api->GetFieldOffset("KHM::sObjectMesh", "min");
    g_offMeshMax         = g_api->GetFieldOffset("KHM::sObjectMesh", "max");
    g_offMeshVolume      = g_api->GetFieldOffset("KHM::sObjectMesh", "volume");
    g_offAnimSkel        = g_api->GetFieldOffset("KHM::CAnimationManager", "m_skeleton");
    g_offSkelNumNodes    = g_api->GetFieldOffset("KHM::sSkeleton", "numNodes");
    g_offSkelNodes       = g_api->GetFieldOffset("KHM::sSkeleton", "nodes");
    g_szSkelNode         = g_api->GetTypeSize("KHM::sSkeletonNode");
    g_offSkelNodeMatG    = g_api->GetFieldOffset("KHM::sSkeletonNode", "matGlobal");
    g_offSkelNodeName    = g_api->GetFieldOffset("KHM::sSkeletonNode", "sNodeName");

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
        g_api->Log("HelmetIR: required engine symbols missing; aborting init.");
        return false;
    }

    return true;
}

__declspec(dllexport)
int DK2ML_PluginInit(const DK2ML_API* api, const DK2ML_PluginInfo* info) {
    (void)info;
    if (!api || api->apiVersion < DK2ML_API_VERSION) return 1;
    g_api = api;
    g_startTickMs = GetTickCount64();

    /* Persistent INI path in %LOCALAPPDATA%\KillHouseGames\DoorKickers2\dk2ml\realistic_helmet_ir\ */
    const wchar_t* cfgDir = api->GetConfigDir ? api->GetConfigDir() : NULL;
    if (cfgDir && cfgDir[0] != L'\0') {
        size_t clen = wcslen(cfgDir);
        bool hasSlash = (clen > 0 && (cfgDir[clen - 1] == L'\\' || cfgDir[clen - 1] == L'/'));
        swprintf(g_iniPath, sizeof(g_iniPath) / sizeof(g_iniPath[0]),
                 hasSlash ? L"%lsrealistic_helmet_ir.ini" : L"%ls\\realistic_helmet_ir.ini", cfgDir);
    }
    load_settings_ini();

    if (!resolve_symbols()) {
        return 1;
    }

    /* Install safe hooks */
    if (api->CreateSafeHook(g_fnRenderSceneSolid, hook_render_scene_solid_pre, NULL, NULL) != DK2ML_OK ||
        api->EnableHook(g_fnRenderSceneSolid) != DK2ML_OK) {
        api->Log("HelmetIR: failed to hook RenderSceneSolid");
        return 1;
    }
    if (api->CreateSafeHook(g_fnRenderSceneUI, hook_render_scene_ui_pre, NULL, NULL) != DK2ML_OK ||
        api->EnableHook(g_fnRenderSceneUI) != DK2ML_OK) {
        api->Log("HelmetIR: failed to hook RenderSceneUI");
        return 1;
    }
    if (g_fnRenderGame) {
        if (api->CreateSafeHook(g_fnRenderGame, hook_render_game_pre, hook_render_game_post, NULL) == DK2ML_OK) {
            api->EnableHook(g_fnRenderGame);
        }
    }

    /* Subscribe to frame & map events */
    api->Subscribe(DK2ML_EVENT_FRAME,      on_frame,      NULL);
    api->Subscribe(DK2ML_EVENT_MAP_LOADED, on_map_loaded, NULL);

    /* Register Esc menu button for Live Editor Window */
    if (api->structSize > offsetof(DK2ML_API, AddMenuButton) && api->AddMenuButton) {
        DK2ML_MenuButton btn;
        memset(&btn, 0, sizeof(btn));
        btn.structSize = sizeof(DK2ML_MenuButton);
        btn.icon       = "data/textures/gui/helmet_ir_normal.dds";
        btn.iconHover  = "data/textures/gui/helmet_ir_hover.dds";
        btn.label      = NULL;
        btn.tooltip    = "Open Flickering in the Dark (Helmet IR) live settings & .khm offset editor.";
        btn.onClick    = on_esc_menu_button;
        api->AddMenuButton(&btn);
    }

    /* Register native dk2ml Modloader options */
    register_options();

    api->Log("Realistic Helmet IR v%s initialized (KHM RAM scanner=%s, Raycast occlusion=%s)",
             MOD_VERSION,
             g_fnGetModel ? "OK" : "Fallback",
             g_fnRaycastClosest ? "OK" : "Off");
    return 0;
}
