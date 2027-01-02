/*
 * fitd_live_editor.h
 *
 * Ultra-clean, user-friendly Live Editor UI for Flickering in the Dark.
 * Preserves FitD's signature deep dark-slate + emerald tactical aesthetic while:
 *   - Replacing confusing multi-scope "Del" buttons with ONE unmistakable "+ Attach" / "- Remove" bar
 *   - Eliminating slider overload via clean collapsible "Fine-Tune / Advanced" drawers
 *   - Showing ONLY controls relevant to the selected module (IR Patch vs Glowstick vs Strobe)
 *   - Pinning an active operator with < > squad cycling (never stuck on "No Sel / No Vest")
 *
 * Included directly inside realistic_helmet_ir.c after UI primitives & state.
 */

#ifndef FITD_LIVE_EDITOR_H
#define FITD_LIVE_EDITOR_H

static bool  g_uiAdvGear    = false; /* Collapsible Fine-Tune Color Picker / Size / Curve drawer */
static bool  g_uiAdvLight   = false; /* Collapsible Fine-Tune Color Picker / Blink / Glow drawer */
static float g_uiPickerHue  = 0.55f; /* Preserved Hue (0..1) while dragging near black/white */

/* 1-step Undo & feedback state for Live Surface Snap & Wrap */
static bool  g_snapUndoValid = false;
static int   g_snapUndoCh    = -1;
static float g_snapUndoUp    = 0.0f, g_snapUndoSide  = 0.0f, g_snapUndoFwd   = 0.0f;
static float g_snapUndoYaw   = 0.0f, g_snapUndoPitch = 0.0f, g_snapUndoRoll  = 0.0f;
static float g_snapUndoCurve = 0.0f;
static char  g_snapStatusMsg[128] = "";
static bool  g_snapStatusOk  = true;

static void ui_hsv_to_rgb(float h, float s, float v, int* outR, int* outG, int* outB) {
    float hh = h - floorf(h);
    float sector = hh * 6.0f;
    int   i = (int)floorf(sector) % 6;
    float f = sector - floorf(sector);
    float p = v * (1.0f - s);
    float q = v * (1.0f - f * s);
    float t = v * (1.0f - (1.0f - f) * s);
    float r = v, g = t, b = p;
    if      (i == 1) { r = q; g = v; b = p; }
    else if (i == 2) { r = p; g = v; b = t; }
    else if (i == 3) { r = p; g = q; b = v; }
    else if (i == 4) { r = t; g = p; b = v; }
    else if (i == 5) { r = v; g = p; b = q; }
    *outR = clampi((int)lroundf(r * 255.0f), 0, 255);
    *outG = clampi((int)lroundf(g * 255.0f), 0, 255);
    *outB = clampi((int)lroundf(b * 255.0f), 0, 255);
}

static void ui_rgb_to_hsv(int r, int g, int b, float* outH, float* outS, float* outV) {
    float rf = (float)r / 255.0f, gf = (float)g / 255.0f, bf = (float)b / 255.0f;
    float mx = fmaxf(rf, fmaxf(gf, bf));
    float mn = fminf(rf, fminf(gf, bf));
    float d  = mx - mn;
    *outV = mx;
    *outS = (mx > 1e-4f) ? (d / mx) : 0.0f;
    if (d > 1e-4f) {
        float h = 0.0f;
        if      (mx == rf) h = (gf - bf) / d + (gf < bf ? 6.0f : 0.0f);
        else if (mx == gf) h = (bf - rf) / d + 2.0f;
        else               h = (rf - gf) / d + 4.0f;
        *outH = h / 6.0f;
    }
}

/* MS Paint-style 2D Saturation x Value Color Box + Vertical Rainbow Hue Bar */
static bool ui_color_picker_hsv(void* dl, Vec2 mp, bool lmbDown, bool clicked, int baseId,
                                float x, float y, float w, float h, int* ioR, int* ioG, int* ioB) {
    const float hueW = 20.0f;
    const float gap  = 6.0f;
    float svW = w - hueW - gap;
    float hueX = x + svW + gap;

    float curH = g_uiPickerHue, curS = 0.0f, curV = 0.0f;
    ui_rgb_to_hsv(*ioR, *ioG, *ioB, &curH, &curS, &curV);
    if (curS > 0.04f && curV > 0.04f && g_uiActiveSlider != baseId + 1) {
        g_uiPickerHue = curH;
    } else {
        curH = g_uiPickerHue;
    }

    bool changed = false;
    /* 1. Handle drag on 2D SxV square (baseId) */
    if (clicked && pt_in_rect(mp, x, y, x + svW, y + h)) {
        g_uiActiveSlider = baseId;
    }
    if (g_uiActiveSlider == baseId && lmbDown) {
        curS = clampf((mp.x - x) / svW, 0.0f, 1.0f);
        curV = clampf(1.0f - (mp.y - y) / h, 0.0f, 1.0f);
        ui_hsv_to_rgb(curH, curS, curV, ioR, ioG, ioB);
        changed = true;
    }
    /* 2. Handle drag on Rainbow Hue bar (baseId + 1) */
    if (clicked && pt_in_rect(mp, hueX, y, hueX + hueW, y + h)) {
        g_uiActiveSlider = baseId + 1;
    }
    if (g_uiActiveSlider == baseId + 1 && lmbDown) {
        curH = clampf((mp.y - y) / h, 0.0f, 0.999f);
        g_uiPickerHue = curH;
        if (curS < 0.08f) curS = 0.85f;
        if (curV < 0.08f) curV = 0.85f;
        ui_hsv_to_rgb(curH, curS, curV, ioR, ioG, ioB);
        changed = true;
    }

    /* Draw 18 x 10 smooth SxV gradient grid */
    const int cols = 18, rows = 10;
    float cwCell = svW / (float)cols;
    float chCell = h / (float)rows;
    for (int ry = 0; ry < rows; ++ry) {
        float vv = 1.0f - ((float)ry + 0.5f) / (float)rows;
        float y0 = y + (float)ry * chCell;
        float y1 = y + (float)(ry + 1) * chCell + 0.5f;
        for (int cxC = 0; cxC < cols; ++cxC) {
            float ss = ((float)cxC + 0.5f) / (float)cols;
            int cr, cg, cb;
            ui_hsv_to_rgb(curH, ss, vv, &cr, &cg, &cb);
            ui_rect_filled(dl, x + (float)cxC * cwCell, y0, x + (float)(cxC + 1) * cwCell + 0.5f, y1,
                           IM_COL32(cr, cg, cb, 255), 0.0f);
        }
    }
    ui_rect(dl, x, y, x + svW, y + h, IM_COL32(82, 118, 108, 220), 2.0f, 1.0f);

    /* Draw crisp crosshair on active S,V position */
    float px = x + curS * svW;
    float py = y + (1.0f - curV) * h;
    ui_rect(dl, px - 5.0f, py - 5.0f, px + 5.0f, py + 5.0f, IM_COL32(0, 0, 0, 235), 2.0f, 2.0f);
    ui_rect(dl, px - 4.0f, py - 4.0f, px + 4.0f, py + 4.0f, IM_COL32(255, 255, 255, 255), 2.0f, 1.5f);

    /* Draw 24-band vertical Rainbow Hue bar */
    const int hSteps = 24;
    float hStepH = h / (float)hSteps;
    for (int i = 0; i < hSteps; ++i) {
        int hr, hg, hb;
        ui_hsv_to_rgb(((float)i + 0.5f) / (float)hSteps, 1.0f, 1.0f, &hr, &hg, &hb);
        ui_rect_filled(dl, hueX, y + (float)i * hStepH, hueX + hueW, y + (float)(i + 1) * hStepH + 0.5f,
                       IM_COL32(hr, hg, hb, 255), 0.0f);
    }
    ui_rect(dl, hueX, y, hueX + hueW, y + h, IM_COL32(82, 118, 108, 220), 2.0f, 1.0f);

    /* Hue marker notch */
    float hy = y + curH * h;
    ui_rect_filled(dl, hueX - 2.0f, hy - 2.5f, hueX + hueW + 2.0f, hy + 2.5f, IM_COL32(255, 255, 255, 250), 1.5f);
    ui_rect(dl, hueX - 2.0f, hy - 2.5f, hueX + hueW + 2.0f, hy + 2.5f, IM_COL32(0, 0, 0, 220), 1.5f, 1.0f);
    return changed;
}

static void ui_card_box(void* dl, float x, float y, float w, float h, const char* title, const char* rightHint) {
    ui_rect_filled(dl, x, y, x + w, y + h, IM_COL32(21, 27, 35, 240), 5.0f);
    ui_rect(dl, x, y, x + w, y + h, IM_COL32(58, 92, 82, 175), 5.0f, 1.0f);
    if (title && title[0]) {
        ui_rect_filled(dl, x + 1.0f, y + 1.0f, x + w - 1.0f, y + 21.0f, IM_COL32(27, 36, 44, 245), 4.0f);
        ui_rect_filled(dl, x + 1.0f, y + 21.0f, x + w - 1.0f, y + 22.0f, IM_COL32(54, 86, 78, 165), 0.0f);
        ui_text(dl, x + 8.0f, y + 4.0f, IM_COL32(155, 232, 192, 255), title);
    }
    if (rightHint && rightHint[0]) {
        float tw = (float)strlen(rightHint) * 6.8f;
        ui_text(dl, x + w - tw - 8.0f, y + 4.0f, IM_COL32(148, 182, 202, 255), rightHint);
    }
}

static void ui_apply_vest_spot_preset(int spotIdx, ResolvedPhysicalModule* editPhys) {
    Vec3 curAnc = g_selInfo.hasSelected
                      ? g_selInfo.scannedAnchor[g_uiChannel]
                      : ((g_uiChannel == CH_VEST3)
                             ? (Vec3){ 0.185f,  0.000f, -0.185f }
                             : ((g_uiChannel == CH_VEST2)
                                    ? (Vec3){ 0.075f,  0.070f,  0.175f }
                                    : (Vec3){ 0.080f, -0.060f,  0.175f }));
    Vec3 ancR = g_selInfo.hasSelected ? g_selInfo.scannedAnchor[CH_VEST1] : (Vec3){ 0.080f, -0.060f,  0.175f };
    Vec3 ancL = g_selInfo.hasSelected ? g_selInfo.scannedAnchor[CH_VEST2] : (Vec3){ 0.075f,  0.070f,  0.175f };
    Vec3 ancC = g_selInfo.hasSelected ? g_selInfo.scannedAnchor[CH_VEST3] : (Vec3){ 0.185f,  0.000f, -0.185f };
    float bCtrZ = g_selInfo.hasSelected ? g_selInfo.vestBackCtrZ    :  0.185f;
    float shUpX = g_selInfo.hasSelected ? g_selInfo.vestShoulderUpX :  0.340f;

    const Vec3 spotPos[6] = {
        ancR,                                /* 0: Back R */
        ancL,                                /* 1: Back L */
        { 0.185f,  0.000f, bCtrZ },          /* 2: Back Ctr */
        { shUpX,  -0.105f, 0.000f },         /* 3: R Shldr */
        { shUpX,   0.105f, 0.000f },         /* 4: L Shldr */
        ancC                                 /* 5: Chest */
    };
    if (spotIdx < 0 || spotIdx >= 6) return;
    editPhys->upCm   = (spotPos[spotIdx].x - curAnc.x) * 100.0f;
    editPhys->sideCm = (spotPos[spotIdx].y - curAnc.y) * 100.0f;
    editPhys->fwdCm  = -(spotPos[spotIdx].z - curAnc.z) * 100.0f;

    bool isChestBase = (g_uiChannel == CH_VEST3);
    bool isPatch     = (editPhys->shellModel == SHELL_IR_PATCH);
    if (spotIdx == 5) {
        editPhys->shellYawDeg   = isPatch ? 0.0f : 90.0f;
        editPhys->shellPitchDeg = 0.0f;
        editPhys->shellRollDeg  = isChestBase ? 0.0f : 180.0f;
    } else if (spotIdx == 3 || spotIdx == 4) {
        editPhys->shellYawDeg   = 0.0f;
        editPhys->shellPitchDeg = isChestBase ? 90.0f : -90.0f;
        editPhys->shellRollDeg  = 0.0f;
    } else {
        editPhys->shellYawDeg   = (spotIdx == 2 && !isPatch) ? 90.0f : 0.0f;
        editPhys->shellPitchDeg = 0.0f;
        editPhys->shellRollDeg  = isChestBase ? 180.0f : 0.0f;
    }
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

    /* Keybind capture mode (R28-safe) */
    if (g_uiCaptureKeyTarget != 0) {
        if (!focused) {
            g_uiCaptureKeyTarget = 0;
        } else if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) {
            g_uiCaptureKeyTarget = 0;
            g_prevKeyIr = g_prevKeyVis = g_prevKeyUnitIr = g_prevKeyUnitVis = g_prevKeyEditor = true;
        } else {
            for (int vk = 0x08; vk <= 0xFE; ++vk) {
                if (vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_ESCAPE) continue;
                if (GetAsyncKeyState(vk) & 0x8000) {
                    int setVk = (vk == VK_BACK) ? 0 : vk;
                    if      (g_uiCaptureKeyTarget == 1) g_optKeyIrToggle      = setVk;
                    else if (g_uiCaptureKeyTarget == 2) g_optKeyVisToggle     = setVk;
                    else if (g_uiCaptureKeyTarget == 3) g_optKeyUnitIrToggle  = setVk;
                    else if (g_uiCaptureKeyTarget == 4) g_optKeyUnitVisToggle = setVk;
                    else if (g_uiCaptureKeyTarget == 5) g_optKeyEditorToggle  = setVk;
                    g_uiCaptureKeyTarget = 0;
                    g_prevKeyIr = g_prevKeyVis = g_prevKeyUnitIr = g_prevKeyUnitVis = g_prevKeyEditor = true;
                    save_settings_ini();
                    break;
                }
            }
        }
    }

    const float winW = k_uiWinW;
    const float winH = k_uiWinH;
    g_uiPos.x = clampf(g_uiPos.x, 8.0f, disp.x - winW - 8.0f);
    g_uiPos.y = clampf(g_uiPos.y, 8.0f, disp.y - winH - 8.0f);
    float wx = g_uiPos.x, wy = g_uiPos.y;

    /* Drag titlebar */
    if (clicked && pt_in_rect(mp, wx, wy, wx + winW - 34.0f, wy + 28.0f)) {
        g_uiDragging     = true;
        g_uiDragOffset.x = mp.x - wx;
        g_uiDragOffset.y = mp.y - wy;
    }
    if (g_uiDragging && lmbDown) {
        g_uiPos.x = mp.x - g_uiDragOffset.x;
        g_uiPos.y = mp.y - g_uiDragOffset.y;
        wx = g_uiPos.x;
        wy = g_uiPos.y;
    }

    /* Window frame (signature FitD deep dark-slate + emerald border) */
    ui_rect_filled(dl, wx, wy, wx + winW, wy + winH, IM_COL32(16, 20, 26, 242), 6.0f);
    ui_rect_filled(dl, wx, wy, wx + winW, wy + 28.0f, IM_COL32(26, 36, 44, 252), 6.0f);
    ui_rect(dl, wx, wy, wx + winW, wy + winH, IM_COL32(82, 185, 130, 210), 6.0f, 1.5f);
    ui_text(dl, wx + 12.0f, wy + 7.0f, IM_COL32(190, 255, 215, 255), "FLICKERING IN THE DARK  v1.1");

    if (ui_button(dl, mp, clicked, wx + winW - 28.0f, wy + 4.0f, 22.0f, 20.0f,
                  "X", IM_COL32(120, 42, 42, 230), IM_COL32(185, 55, 55, 255))) {
        g_uiOpen = false;
        return;
    }

    float cx = wx + 12.0f;
    float cw = winW - 24.0f;
    float y  = wy + 34.0f;
    char  buf[192];

    bool isVestUi = IS_VEST_CHANNEL(g_uiChannel);
    const char* curSkinKey  = isVestUi ? g_selInfo.vestSkinKey  : g_selInfo.helmetSkinKey;
    const char* curSkinBase = isVestUi ? g_selInfo.vestBaseName : g_selInfo.helmetBaseName;
    bool hasSelSkin = g_selInfo.hasSelected &&
                      (isVestUi ? (g_selInfo.hasVest && curSkinKey[0] != '\0')
                                : (g_selInfo.hasHelmet && curSkinKey[0] != '\0'));
    char shortSkin[40] = {0};
    if (hasSelSkin) format_short_skin_label(curSkinKey, shortSkin, sizeof(shortSkin), 18);

    /* ---------------------------------------------------------------------
     * 1. WHO ARE YOU EDITING?  (All Operators vs < Selected Operator >)
     * --------------------------------------------------------------------- */
    {
        float leftW  = cw * 0.40f;
        float rightX = cx + leftW + 6.0f;
        float rightW = cw - leftW - 6.0f;
        float navW   = 24.0f;
        float midW   = rightW - navW * 2.0f - 6.0f;

        if (ui_button(dl, mp, clicked, cx, y, leftW, 23.0f,
                      "All Operators",
                      !g_uiEditUnit ? IM_COL32(46, 128, 86, 255) : IM_COL32(28, 34, 42, 240),
                      !g_uiEditUnit ? IM_COL32(62, 155, 106, 255) : IM_COL32(44, 54, 66, 250))) {
            g_uiEditUnit = false;
        }

        bool hasSquad = (g_uiSquadCount > 0 && g_selInfo.hasSelected);
        if (ui_button(dl, mp, clicked, rightX, y, navW, 23.0f, "<",
                      hasSquad ? IM_COL32(34, 52, 68, 255) : IM_COL32(26, 30, 36, 220),
                      hasSquad ? IM_COL32(52, 82, 108, 255) : IM_COL32(32, 36, 42, 220))) {
            if (g_uiSquadCount > 0) {
                int curIdx = 0;
                for (int si = 0; si < g_uiSquadCount; ++si) {
                    if (g_uiSquadEntIds[si] == g_uiPinnedEntId) { curIdx = si; break; }
                }
                g_uiPinnedEntId = g_uiSquadEntIds[(curIdx + g_uiSquadCount - 1) % g_uiSquadCount];
                g_uiEditUnit = true;
            }
        }
        if (g_selInfo.hasSelected) {
            snprintf(buf, sizeof(buf), "Operator: %s", g_selInfo.unitKey);
        } else {
            snprintf(buf, sizeof(buf), "Operator: (In Mission)");
        }
        if (ui_button(dl, mp, clicked, rightX + navW + 3.0f, y, midW, 23.0f, buf,
                      (g_uiEditUnit && g_selInfo.hasSelected) ? IM_COL32(42, 104, 148, 255) : IM_COL32(28, 34, 42, 240),
                      g_selInfo.hasSelected ? IM_COL32(58, 130, 182, 255) : IM_COL32(34, 40, 48, 240))) {
            if (g_selInfo.hasSelected) g_uiEditUnit = true;
        }
        if (ui_button(dl, mp, clicked, rightX + navW + midW + 6.0f, y, navW, 23.0f, ">",
                      hasSquad ? IM_COL32(34, 52, 68, 255) : IM_COL32(26, 30, 36, 220),
                      hasSquad ? IM_COL32(52, 82, 108, 255) : IM_COL32(32, 36, 42, 220))) {
            if (g_uiSquadCount > 0) {
                int curIdx = 0;
                for (int si = 0; si < g_uiSquadCount; ++si) {
                    if (g_uiSquadEntIds[si] == g_uiPinnedEntId) { curIdx = si; break; }
                }
                g_uiPinnedEntId = g_uiSquadEntIds[(curIdx + 1) % g_uiSquadCount];
                g_uiEditUnit = true;
            }
        }
    }
    y += 28.0f;

    bool editingUnit = (g_uiEditUnit && g_selInfo.hasSelected);
    bool editingSkin = (g_uiEditSkin && hasSelSkin);
    UnitProfile* activeUp = editingUnit ? find_unit_profile(g_selInfo.unitKey) : NULL;

    /* ---------------------------------------------------------------------
     * 2. PICK A SLOT  (Row 1 = Helmet, Row 2 = Plate Carrier)
     * --------------------------------------------------------------------- */
    {
        float chW = (cw - 8.0f) / 3.0f;
        for (int chIdx = 0; chIdx < CH_COUNT; ++chIdx) {
            int row = chIdx / 3;
            int col = chIdx % 3;
            float bx = cx + col * (chW + 4.0f);
            float by = y + row * 23.0f;

            const StrobeChannel* dispCfg = (editingUnit && activeUp && activeUp->chCustom[chIdx])
                                               ? &activeUp->chCfg[chIdx] : &g_ch[chIdx];
            bool dispSkinDel = (hasSelSkin && g_selInfo.skinDisabled[chIdx]);
            bool dispOn = !dispSkinDel && dispCfg->enabled &&
                          (!editingUnit || ((get_unit_ch_mask_by_key(g_selInfo.unitKey) & (1u << chIdx)) != 0u));

            snprintf(buf, sizeof(buf), "%s  [%s]", k_channelShortNames[chIdx], dispOn ? "ON" : "OFF");

            uint32_t bg = (g_uiChannel == chIdx)
                              ? (IS_VEST_CHANNEL(chIdx) ? IM_COL32(42, 108, 146, 255) : IM_COL32(46, 128, 86, 255))
                              : (dispOn ? IM_COL32(31, 40, 48, 245) : IM_COL32(24, 28, 34, 235));
            uint32_t hv = (g_uiChannel == chIdx)
                              ? (IS_VEST_CHANNEL(chIdx) ? IM_COL32(58, 136, 182, 255) : IM_COL32(62, 155, 106, 255))
                              : IM_COL32(44, 54, 66, 250);
            if (ui_button(dl, mp, clicked, bx, by, chW, 20.0f, buf, bg, hv)) {
                g_uiChannel = chIdx;
                isVestUi    = IS_VEST_CHANNEL(g_uiChannel);
                curSkinKey  = isVestUi ? g_selInfo.vestSkinKey  : g_selInfo.helmetSkinKey;
                curSkinBase = isVestUi ? g_selInfo.vestBaseName : g_selInfo.helmetBaseName;
                hasSelSkin  = g_selInfo.hasSelected &&
                              (isVestUi ? (g_selInfo.hasVest && curSkinKey[0] != '\0')
                                        : (g_selInfo.hasHelmet && curSkinKey[0] != '\0'));
                shortSkin[0] = '\0';
                if (hasSelSkin) format_short_skin_label(curSkinKey, shortSkin, sizeof(shortSkin), 18);
                editingSkin = (g_uiEditSkin && hasSelSkin);
            }

            int swR = dispCfg->colorR, swG = dispCfg->colorG, swB = dispCfg->colorB;
            if (chIdx == CH_IR) {
                int swEnv = (g_uiChannel == CH_IR) ? g_uiStrobeEnv : g_liveStrobeEnv;
                swR = dispCfg->envProf[swEnv].colorR;
                swG = dispCfg->envProf[swEnv].colorG;
                swB = dispCfg->envProf[swEnv].colorB;
            }
            ui_rect_filled(dl, bx + chW - 12.0f, by + 4.0f, bx + chW - 4.0f, by + 16.0f,
                           dispOn ? IM_COL32(swR, swG, swB, 255) : IM_COL32(58, 64, 72, 165), 2.0f);
        }
    }
    y += 48.0f;

    /* Resolve active channel & physical module for the current target */
    StrobeChannel scratchCfg = g_ch[g_uiChannel];
    StrobeChannel* ch = &g_ch[g_uiChannel];
    bool unitCustomized = false;
    if (editingUnit) {
        unitCustomized = (activeUp && activeUp->chCustom[g_uiChannel]);
        if (unitCustomized) {
            ch = &activeUp->chCfg[g_uiChannel];
        } else {
            scratchCfg = g_ch[g_uiChannel];
            ch = &scratchCfg;
        }
    }

    ResolvedPhysicalModule editPhys;
    bool skinCustomized = false;
    if (editingSkin) {
        resolve_physical_module(g_uiChannel, curSkinKey, curSkinBase, &editPhys);
        const ModelOffsetOverride* exactOv = find_model_override(g_uiChannel, curSkinKey);
        skinCustomized = (exactOv != NULL && exactOv->hasShell);
    } else {
        init_resolved_phys_from_channel(&g_ch[g_uiChannel], &editPhys);
    }

    /* ---------------------------------------------------------------------
     * 3. ONE-CLICK  [ + ATTACH ]  /  [ - REMOVE ]  ACTION BAR!
     *    Unifies Unit / Global / Skin-hide so adding & removing takes 1 click!
     * --------------------------------------------------------------------- */
    {
        bool slotActive = !editPhys.skinDisabled &&
                          (editingUnit
                               ? (((get_unit_ch_mask_by_key(g_selInfo.unitKey) & (1u << g_uiChannel)) != 0u) && ch->enabled)
                               : ch->enabled);
        bool showResetBtn = (editingUnit && unitCustomized);
        float mainW = showResetBtn ? (cw - 102.0f) : cw;

        if (slotActive) {
            snprintf(buf, sizeof(buf), "- Remove %s  (%s)",
                     k_channelShortNames[g_uiChannel],
                     editingUnit ? g_selInfo.unitKey : "All Operators");
        } else {
            snprintf(buf, sizeof(buf), "+ Attach %s  (%s)",
                     k_channelShortNames[g_uiChannel],
                     editingUnit ? g_selInfo.unitKey : "All Operators");
        }

        uint32_t actBg = slotActive ? IM_COL32(112, 46, 46, 245) : IM_COL32(42, 122, 82, 255);
        uint32_t actHv = slotActive ? IM_COL32(152, 60, 60, 255) : IM_COL32(58, 152, 104, 255);
        if (ui_button(dl, mp, clicked, cx, y, mainW, 24.0f, buf, actBg, actHv)) {
            bool wantOn = !slotActive;
            /* If attaching and it was previously hidden on this gear skin, auto-unhide cleanly! */
            if (wantOn && editPhys.skinDisabled && hasSelSkin) {
                set_skin_channel_disabled(g_uiChannel, curSkinKey, curSkinBase, false);
                g_selInfo.skinDisabled[g_uiChannel] = false;
                editPhys.skinDisabled = false;
            }
            if (editingUnit) {
                set_unit_channel_enabled(g_selInfo.unitKey, g_selInfo.unitIsPersistent, g_uiChannel, wantOn);
                activeUp = find_unit_profile(g_selInfo.unitKey);
                unitCustomized = (activeUp && activeUp->chCustom[g_uiChannel]);
                ch = unitCustomized ? &activeUp->chCfg[g_uiChannel] : &scratchCfg;
            } else {
                set_global_channel_enabled(g_uiChannel, wantOn);
            }
            save_settings_ini();
        }

        if (showResetBtn) {
            if (ui_button(dl, mp, clicked, cx + mainW + 6.0f, y, 96.0f, 24.0f,
                          "Use Global", IM_COL32(42, 52, 64, 245), IM_COL32(62, 76, 94, 255))) {
                activeUp->chCustom[g_uiChannel] = false;
                activeUp->chCfg[g_uiChannel]    = g_ch[g_uiChannel];
                save_settings_ini();
                unitCustomized = false;
                scratchCfg     = g_ch[g_uiChannel];
                ch             = &scratchCfg;
            }
        }
    }
    y += 30.0f;

    /* ---------------------------------------------------------------------
     * 4. FOUR CLEAN TABS (Zero Duplicate Sliders!)
     * --------------------------------------------------------------------- */
    {
        float tw = (cw - 12.0f) / 4.0f;
        static const char* const k_tabLabels[4] = {
            "Gear & Patch", "Light & Color", "Position", "Options"
        };
        for (int t = 0; t < 4; ++t) {
            uint32_t bg = (g_uiTab == t) ? IM_COL32(52, 136, 92, 255) : IM_COL32(30, 37, 45, 240);
            if (ui_button(dl, mp, clicked, cx + t * (tw + 4.0f), y, tw, 23.0f,
                          k_tabLabels[t], bg, IM_COL32(70, 166, 116, 255))) {
                g_uiTab = t;
            }
        }
    }
    y += 29.0f;

    bool scratchModified = false;
    bool physModified    = false;

    /* =====================================================================
     * TAB 0: GEAR & PATCH (Simple Essentials + Collapsible Fine-Tune!)
     * ===================================================================== */
    if (g_uiTab == 0) {
        float ix = cx + 8.0f, iw = cw - 16.0f;
        float thirdW = (iw - 16.0f) / 3.0f;
        float halfW  = (iw - 8.0f) * 0.5f;

        /* Card 1: Model Picker (4 x 2 Grid) */
        float c1H = 82.0f;
        char bindHint[64];
        if (editingSkin) snprintf(bindHint, sizeof(bindHint), "%s: %s", isVestUi ? "Vest" : "Helmet", shortSkin);
        else             snprintf(bindHint, sizeof(bindHint), "Global (%s)", isVestUi ? "All Vests" : "All Helmets");
        ui_card_box(dl, cx, y, cw, c1H, "1. Gear Type", bindHint);

        float iy = y + 27.0f;
        static const int k_uiShellOrder[SHELL_COUNT] = {
            SHELL_NONE,  SHELL_VLITE,     SHELL_HELSTAR6, SHELL_GLOWSTICK,
            SHELL_MANTA, SHELL_TRILOBYTE, SHELL_MS2000,   SHELL_IR_PATCH
        };
        float mw4 = (iw - 12.0f) / 4.0f;
        for (int idx = 0; idx < SHELL_COUNT; ++idx) {
            int m   = k_uiShellOrder[idx];
            int row = idx / 4;
            int col = idx % 4;
            bool activeM = (editPhys.shellModel == m);
            uint32_t bg = activeM ? IM_COL32(46, 128, 86, 255)
                                  : ((m == SHELL_GLOWSTICK || m == SHELL_IR_PATCH)
                                         ? IM_COL32(34, 52, 68, 255)
                                         : IM_COL32(34, 42, 52, 255));
            uint32_t hv = activeM ? IM_COL32(62, 155, 106, 255) : IM_COL32(56, 72, 88, 255);
            if (ui_button(dl, mp, clicked, ix + col * (mw4 + 4.0f), iy + row * 24.0f, mw4, 21.0f,
                          k_shellShortNames[m], bg, hv)) {
                editPhys.shellModel = m;
                editPhys.shellScale = (m == SHELL_IR_PATCH)
                                          ? (isVestUi ? 1.00f : 0.68f)
                                          : get_default_shell_scale(m);
                if (m != SHELL_GLOWSTICK) {
                    editPhys.shellLengthScale = 1.00f;
                    editPhys.shellThickScale  = 1.00f;
                }
                if (m == SHELL_IR_PATCH) {
                    editPhys.shellColorR   = 26;
                    editPhys.shellColorG   = 28;
                    editPhys.shellColorB   = 32;
                    editPhys.patchCurvePct = isVestUi ? 10.0f : 100.0f; /* Auto-wrap helmet dome; subtle curve on vest */
                    if (g_uiChannel != CH_IR) {
                        ch->condMode         = COND_NIGHT_NVG;
                        ch->pattern          = PATTERN_STEADY;
                        ch->colorR           = 218;
                        ch->colorG           = 246;
                        ch->colorB           = 255;
                        ch->coreIntensityPct = 110.0f;
                        ch->masterBrightPct  = 75.0f;
                        scratchModified      = true;
                    }
                } else if (m == SHELL_GLOWSTICK && g_uiChannel != CH_IR) {
                    ch->condMode    = COND_ALWAYS;
                    ch->pattern     = PATTERN_STEADY;
                    scratchModified = true;
                }
                get_default_shell_light_shape(m, &editPhys.shape, &editPhys.shapeAspect);
                editPhys.shapeAngleDeg = 0.0f;
                if (m != SHELL_NONE) editPhys.skinDisabled = false;
                physModified = true;
            }
        }
        y += c1H + 8.0f;

        /* Card 2: Context-Smart Essentials + Collapsible Fine-Tune Drawer */
        float c2H = (wy + winH - 26.0f) - y;
        if (c2H < 180.0f) c2H = 180.0f;

        if (editPhys.shellModel == SHELL_IR_PATCH) {
            ui_card_box(dl, cx, y, cw, c2H, "2. IR Patch Design & Fabric", "Drop PNGs in patches\\");
            iy = y + 28.0f;

            /* Patch Selector + Reload */
            int pCount = get_patch_count();
            int curP = clampi(editPhys.patchDesign, 0, pCount - 1);
            float navW = 28.0f, relW = 62.0f;
            float midW = iw - navW * 2.0f - relW - 12.0f;
            if (ui_button(dl, mp, clicked, ix, iy, navW, 24.0f, "<",
                          IM_COL32(38, 52, 64, 255), IM_COL32(58, 80, 98, 255))) {
                editPhys.patchDesign = (curP + pCount - 1) % pCount;
                physModified = true;
            }
            snprintf(buf, sizeof(buf), "%02d / %02d  :  %s", curP + 1, pCount, get_patch_name(curP));
            if (ui_button(dl, mp, clicked, ix + navW + 4.0f, iy, midW, 24.0f, buf,
                          IM_COL32(36, 66, 58, 255), IM_COL32(50, 96, 84, 255))) {
                editPhys.patchDesign = (curP + 1) % pCount;
                physModified = true;
            }
            if (ui_button(dl, mp, clicked, ix + navW + midW + 8.0f, iy, navW, 24.0f, ">",
                          IM_COL32(38, 52, 64, 255), IM_COL32(58, 80, 98, 255))) {
                editPhys.patchDesign = (curP + 1) % pCount;
                physModified = true;
            }
            if (ui_button(dl, mp, clicked, ix + navW * 2.0f + midW + 12.0f, iy, relW, 24.0f, "Reload",
                          IM_COL32(42, 74, 96, 255), IM_COL32(62, 108, 138, 255))) {
                g_patchAtlasDirty = true;
            }
            iy += 29.0f;

            /* 7 Quick-Jump Patches */
            static const struct { const char* lbl; int idx; } k_qp[7] = {
                { "USA", 0 }, { "UK", 1 }, { "KR", 5 }, { "Medic", 17 },
                { "Skull", 18 }, { "HRT", 23 }, { "POLICE", 24 }
            };
            float qpw = (iw - 24.0f) / 7.0f;
            for (int q = 0; q < 7; ++q) {
                bool act = (editPhys.patchDesign == k_qp[q].idx);
                if (ui_button(dl, mp, clicked, ix + q * (qpw + 4.0f), iy, qpw, 21.0f, k_qp[q].lbl,
                              act ? IM_COL32(46, 128, 86, 255) : IM_COL32(34, 44, 56, 255),
                              act ? IM_COL32(62, 155, 106, 255) : IM_COL32(54, 70, 88, 255))) {
                    editPhys.patchDesign = k_qp[q].idx;
                    physModified = true;
                }
            }
            iy += 30.0f;

            /* Fabric Color Presets (click swatch to toggle MS Paint Color Picker!) */
            ui_text(dl, ix, iy, IM_COL32(150, 220, 185, 255), "Fabric Color (click swatch for Color Picker):");
            if (clicked && pt_in_rect(mp, ix + iw - 44.0f, iy - 1.0f, ix + iw, iy + 13.0f)) g_uiAdvGear = !g_uiAdvGear;
            ui_rect_filled(dl, ix + iw - 44.0f, iy - 1.0f, ix + iw, iy + 13.0f,
                           IM_COL32(editPhys.shellColorR, editPhys.shellColorG, editPhys.shellColorB, 255), 3.0f);
            ui_rect(dl, ix + iw - 44.0f, iy - 1.0f, ix + iw, iy + 13.0f, IM_COL32(255, 255, 255, 195), 3.0f, 1.0f);
            iy += 18.0f;

            static const struct { const char* name; int r, g, b; } k_fab[6] = {
                { "Black",   26,  28,  32 }, { "Tan",    152, 136, 112 }, { "MC Tan", 168, 152, 120 },
                { "RgrGrn", 104, 108,  94 }, { "OD Grn",  94, 104,  72 }, { "Grey",   116, 122, 128 }
            };
            float fw = (iw - 20.0f) / 6.0f;
            for (int f = 0; f < 6; ++f) {
                if (ui_button(dl, mp, clicked, ix + f * (fw + 4.0f), iy, fw, 21.0f, k_fab[f].name,
                              IM_COL32(36, 44, 54, 255), IM_COL32(58, 72, 86, 255))) {
                    editPhys.shellColorR = k_fab[f].r;
                    editPhys.shellColorG = k_fab[f].g;
                    editPhys.shellColorB = k_fab[f].b;
                    physModified = true;
                }
            }
            iy += 29.0f;

            if (isVestUi) {
                ui_text(dl, ix, iy, IM_COL32(150, 220, 185, 255), "Quick Vest Spot:");
                iy += 17.0f;
                static const char* const k_vs[6] = { "Back R", "Back L", "Back Ctr", "R Shldr", "L Shldr", "Chest" };
                float vw = (iw - 20.0f) / 6.0f;
                for (int k = 0; k < 6; ++k) {
                    if (ui_button(dl, mp, clicked, ix + k * (vw + 4.0f), iy, vw, 21.0f, k_vs[k],
                                  IM_COL32(34, 52, 68, 255), IM_COL32(52, 82, 108, 255))) {
                        ui_apply_vest_spot_preset(k, &editPhys);
                        physModified = true;
                    }
                }
                iy += 29.0f;
            }

            /* Collapsible Fine-Tune Drawer: MS Paint Color Picker + RGB + Size + Curve (Bend) */
            if (ui_button(dl, mp, clicked, ix, iy, iw, 21.0f,
                          g_uiAdvGear ? "v  Hide Color Picker, Size & Curve" : ">  Color Picker, Fabric RGB, Size & Curve",
                          IM_COL32(30, 38, 48, 245), IM_COL32(46, 58, 72, 255))) {
                g_uiAdvGear = !g_uiAdvGear;
            }
            iy += 25.0f;
            if (g_uiAdvGear) {
                if (ui_color_picker_hsv(dl, mp, lmbDown, clicked, 60, ix, iy, iw, 74.0f,
                                        &editPhys.shellColorR, &editPhys.shellColorG, &editPhys.shellColorB)) {
                    physModified = true;
                }
                iy += 80.0f;
                float srf = (float)editPhys.shellColorR, sgf = (float)editPhys.shellColorG, sbf = (float)editPhys.shellColorB;
                snprintf(buf, sizeof(buf), "%d", editPhys.shellColorR);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 30, ix, iy, thirdW, "R", buf, &srf, 0.0f, 255.0f)) { editPhys.shellColorR = (int)lroundf(srf); physModified = true; }
                snprintf(buf, sizeof(buf), "%d", editPhys.shellColorG);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 31, ix + thirdW + 8.0f, iy, thirdW, "G", buf, &sgf, 0.0f, 255.0f)) { editPhys.shellColorG = (int)lroundf(sgf); physModified = true; }
                snprintf(buf, sizeof(buf), "%d", editPhys.shellColorB);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 32, ix + (thirdW + 8.0f) * 2.0f, iy, thirdW, "B", buf, &sbf, 0.0f, 255.0f)) { editPhys.shellColorB = (int)lroundf(sbf); physModified = true; }
                iy += 32.0f;
                snprintf(buf, sizeof(buf), "%.2fx", editPhys.shellScale);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 33, ix, iy, halfW, "Patch Size", buf, &editPhys.shellScale, 0.40f, 2.50f)) physModified = true;
                snprintf(buf, sizeof(buf), "%.0f%%", editPhys.patchCurvePct);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 44, ix + halfW + 8.0f, iy, halfW, "Curve (Bend)", buf, &editPhys.patchCurvePct, -50.0f, 150.0f)) physModified = true;
            } else {
                /* Even when collapsed, keep Patch Curve (Bend) 1 drag away for curved vests/helmets! */
                snprintf(buf, sizeof(buf), "%.0f%%", editPhys.patchCurvePct);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 44, ix, iy + 2.0f, halfW, "Curve (Bend)", buf, &editPhys.patchCurvePct, -50.0f, 150.0f)) physModified = true;
                snprintf(buf, sizeof(buf), "%.2fx", editPhys.shellScale);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 33, ix + halfW + 8.0f, iy + 2.0f, halfW, "Patch Size", buf, &editPhys.shellScale, 0.40f, 2.50f)) physModified = true;
            }

        } else if (editPhys.shellModel == SHELL_GLOWSTICK) {
            ui_card_box(dl, cx, y, cw, c2H, "2. Glowstick Color & Angle", "Cyalume ChemLight");
            iy = y + 28.0f;

            StrobeLightProfile* ep = (g_uiChannel == CH_IR) ? &ch->envProf[g_uiStrobeEnv] : NULL;
            int* pR = ep ? &ep->colorR : &ch->colorR;
            int* pG = ep ? &ep->colorG : &ch->colorG;
            int* pB = ep ? &ep->colorB : &ch->colorB;

            ui_text(dl, ix, iy, IM_COL32(150, 220, 185, 255), "Glow Color (click swatch for Color Picker):");
            if (clicked && pt_in_rect(mp, ix + iw - 44.0f, iy - 1.0f, ix + iw, iy + 13.0f)) g_uiAdvGear = !g_uiAdvGear;
            ui_rect_filled(dl, ix + iw - 44.0f, iy - 1.0f, ix + iw, iy + 13.0f, IM_COL32(*pR, *pG, *pB, 255), 3.0f);
            ui_rect(dl, ix + iw - 44.0f, iy - 1.0f, ix + iw, iy + 13.0f, IM_COL32(255, 255, 255, 195), 3.0f, 1.0f);
            iy += 18.0f;

            static const struct { const char* name; int r, g, b; } k_gcol[5] = {
                { "Blue",   72, 178, 255 }, { "Green",  88, 255, 118 },
                { "Red",   255,  64,  58 }, { "Yellow",255, 224,  52 },
                { "IR",    218, 246, 255 }
            };
            float gw = (iw - 16.0f) / 5.0f;
            for (int g = 0; g < 5; ++g) {
                if (ui_button(dl, mp, clicked, ix + g * (gw + 4.0f), iy, gw, 22.0f, k_gcol[g].name,
                              IM_COL32(34, 46, 58, 255), IM_COL32(56, 76, 94, 255))) {
                    *pR = k_gcol[g].r; *pG = k_gcol[g].g; *pB = k_gcol[g].b;
                    if (g == 4 && g_uiChannel != CH_IR) ch->condMode = COND_NIGHT_NVG;
                    else if (g != 4 && g_uiChannel != CH_IR && ch->condMode == COND_NIGHT_NVG) ch->condMode = COND_ALWAYS;
                    scratchModified = true;
                    if (g_uiChannel == CH_IR) sync_ir_legacy_from_nvg(ch);
                    if (!editingUnit || unitCustomized) save_settings_ini();
                }
            }
            iy += 30.0f;

            ui_text(dl, ix, iy, IM_COL32(150, 220, 185, 255), "Angle:");
            iy += 17.0f;
            float qw = (iw - 12.0f) / 4.0f;
            static const struct { const char* lbl; float yaw; } k_ori[4] = {
                { "Vertical", 0.0f }, { "Horizontal", 90.0f }, { "Diag +45d", 45.0f }, { "Diag -45d", -45.0f }
            };
            for (int k = 0; k < 4; ++k) {
                if (ui_button(dl, mp, clicked, ix + k * (qw + 4.0f), iy, qw, 21.0f, k_ori[k].lbl,
                              IM_COL32(36, 46, 58, 255), IM_COL32(58, 76, 94, 255))) {
                    editPhys.shellYawDeg = k_ori[k].yaw;
                    physModified = true;
                }
            }
            iy += 29.0f;

            if (isVestUi) {
                ui_text(dl, ix, iy, IM_COL32(150, 220, 185, 255), "Quick Vest Spot:");
                iy += 17.0f;
                static const char* const k_vs[6] = { "Back R", "Back L", "Back Ctr", "R Shldr", "L Shldr", "Chest" };
                float vw = (iw - 20.0f) / 6.0f;
                for (int k = 0; k < 6; ++k) {
                    if (ui_button(dl, mp, clicked, ix + k * (vw + 4.0f), iy, vw, 21.0f, k_vs[k],
                                  IM_COL32(34, 52, 68, 255), IM_COL32(52, 82, 108, 255))) {
                        ui_apply_vest_spot_preset(k, &editPhys);
                        physModified = true;
                    }
                }
                iy += 29.0f;
            }

            if (ui_button(dl, mp, clicked, ix, iy, iw, 21.0f,
                          g_uiAdvGear ? "v  Hide Color Picker, Length & Thickness" : ">  Color Picker, RGB, Length & Thickness",
                          IM_COL32(30, 38, 48, 245), IM_COL32(46, 58, 72, 255))) {
                g_uiAdvGear = !g_uiAdvGear;
            }
            iy += 25.0f;
            if (g_uiAdvGear) {
                if (ui_color_picker_hsv(dl, mp, lmbDown, clicked, 62, ix, iy, iw, 74.0f, pR, pG, pB)) {
                    scratchModified = true;
                    if (g_uiChannel == CH_IR) sync_ir_legacy_from_nvg(ch);
                }
                iy += 80.0f;
                float rf = (float)*pR, gf = (float)*pG, bf = (float)*pB;
                snprintf(buf, sizeof(buf), "%d", *pR);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 4, ix, iy, thirdW, "Glow R", buf, &rf, 0.0f, 255.0f)) { *pR = (int)lroundf(rf); scratchModified = true; }
                snprintf(buf, sizeof(buf), "%d", *pG);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 5, ix + thirdW + 8.0f, iy, thirdW, "Glow G", buf, &gf, 0.0f, 255.0f)) { *pG = (int)lroundf(gf); scratchModified = true; }
                snprintf(buf, sizeof(buf), "%d", *pB);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 6, ix + (thirdW + 8.0f) * 2.0f, iy, thirdW, "Glow B", buf, &bf, 0.0f, 255.0f)) { *pB = (int)lroundf(bf); scratchModified = true; }
                iy += 32.0f;
                snprintf(buf, sizeof(buf), "%.2fx", editPhys.shellScale);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 33, ix, iy, thirdW, "Scale", buf, &editPhys.shellScale, 0.40f, 2.50f)) physModified = true;
                snprintf(buf, sizeof(buf), "%.2fx", editPhys.shellLengthScale);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 42, ix + thirdW + 8.0f, iy, thirdW, "Length", buf, &editPhys.shellLengthScale, 0.35f, 2.50f)) physModified = true;
                snprintf(buf, sizeof(buf), "%.2fx", editPhys.shellThickScale);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 43, ix + (thirdW + 8.0f) * 2.0f, iy, thirdW, "Thick", buf, &editPhys.shellThickScale, 0.35f, 2.50f)) physModified = true;
            }

        } else {
            /* Standard Strobe / Light-Only Card */
            ui_card_box(dl, cx, y, cw, c2H, "2. Housing & Quick Actions", k_shellShortNames[editPhys.shellModel]);
            iy = y + 28.0f;

            bool isShellOnly = (g_uiChannel == CH_IR)
                                   ? (!ch->envProf[0].enabled && !ch->envProf[1].enabled && !ch->envProf[2].enabled)
                                   : (ch->condMode == COND_SHELL_ONLY);
            if (ui_button(dl, mp, clicked, ix, iy, halfW, 22.0f,
                          isShellOnly ? "Light: OFF (Dummy Shell)" : "Dummy Shell (Light OFF)",
                          isShellOnly ? IM_COL32(132, 92, 34, 255) : IM_COL32(38, 46, 56, 255),
                          isShellOnly ? IM_COL32(168, 118, 46, 255) : IM_COL32(58, 72, 86, 255))) {
                if (g_uiChannel == CH_IR) {
                    if (isShellOnly) ch->envProf[STROBE_ENV_NIGHT_NVG].enabled = true;
                    else ch->envProf[0].enabled = ch->envProf[1].enabled = ch->envProf[2].enabled = false;
                    sync_ir_legacy_from_nvg(ch);
                } else {
                    ch->condMode = isShellOnly ? COND_ALWAYS : COND_SHELL_ONLY;
                }
                scratchModified = true;
                if (!editingUnit || unitCustomized) save_settings_ini();
            }
            if (ui_button(dl, mp, clicked, ix + halfW + 8.0f, iy, halfW, 22.0f,
                          "Replica Defaults", IM_COL32(42, 96, 128, 255), IM_COL32(58, 124, 162, 255))) {
                bool isIrMode = (g_uiChannel == CH_IR) ? (g_uiStrobeEnv == STROBE_ENV_NIGHT_NVG) : (ch->condMode == COND_NIGHT_NVG);
                StrobeLightProfile* dst = (g_uiChannel == CH_IR) ? &ch->envProf[g_uiStrobeEnv] : NULL;
                int*   dPat  = dst ? &dst->pattern : &ch->pattern;
                float* dFreq = dst ? &dst->freqHz  : &ch->freqHz;
                int*   dR    = dst ? &dst->colorR  : &ch->colorR;
                int*   dG    = dst ? &dst->colorG  : &ch->colorG;
                int*   dB    = dst ? &dst->colorB  : &ch->colorB;
                get_default_shell_light_shape(editPhys.shellModel, &editPhys.shape, &editPhys.shapeAspect);
                editPhys.shapeAngleDeg = 0.0f;
                editPhys.shellScale = get_default_shell_scale(editPhys.shellModel);
                if (editPhys.shellModel == SHELL_MS2000) {
                    editPhys.shellColorR = 94; editPhys.shellColorG = 104; editPhys.shellColorB = 72;
                    *dPat = PATTERN_SINGLE_BLINK; *dFreq = 0.83f; *dR = 218; *dG = 246; *dB = 255;
                } else {
                    editPhys.shellColorR = 142; editPhys.shellColorG = 126; editPhys.shellColorB = 102;
                    if (isIrMode) { *dR = 218; *dG = 246; *dB = 255; *dPat = PATTERN_DOUBLE_PULSE; *dFreq = 0.68f; }
                    else          { *dR = 95;  *dG = 255; *dB = 115; *dPat = PATTERN_STEADY; }
                }
                if (g_uiChannel == CH_IR) sync_ir_legacy_from_nvg(ch);
                physModified = true;
                scratchModified = true;
                if (!editingUnit || unitCustomized) save_settings_ini();
            }
            iy += 30.0f;

            ui_text(dl, ix, iy, IM_COL32(150, 220, 185, 255), "Housing Color (click swatch for Color Picker):");
            if (clicked && pt_in_rect(mp, ix + iw - 44.0f, iy - 1.0f, ix + iw, iy + 13.0f)) g_uiAdvGear = !g_uiAdvGear;
            ui_rect_filled(dl, ix + iw - 44.0f, iy - 1.0f, ix + iw, iy + 13.0f,
                           IM_COL32(editPhys.shellColorR, editPhys.shellColorG, editPhys.shellColorB, 255), 3.0f);
            ui_rect(dl, ix + iw - 44.0f, iy - 1.0f, ix + iw, iy + 13.0f, IM_COL32(255, 255, 255, 195), 3.0f, 1.0f);
            iy += 18.0f;

            static const struct { const char* name; int r, g, b; } k_bcol[6] = {
                { "Tan",    152, 136, 112 }, { "OD Grn",  94, 104,  72 }, { "RgrGrn", 104, 108,  94 },
                { "Black",   38,  40,  44 }, { "Grey",   116, 122, 128 }, { "MC Tan", 168, 152, 120 }
            };
            float bw = (iw - 20.0f) / 6.0f;
            for (int p = 0; p < 6; ++p) {
                if (ui_button(dl, mp, clicked, ix + p * (bw + 4.0f), iy, bw, 21.0f, k_bcol[p].name,
                              IM_COL32(36, 44, 54, 255), IM_COL32(58, 72, 86, 255))) {
                    editPhys.shellColorR = k_bcol[p].r;
                    editPhys.shellColorG = k_bcol[p].g;
                    editPhys.shellColorB = k_bcol[p].b;
                    physModified = true;
                }
            }
            iy += 29.0f;

            if (g_uiChannel == CH_IR) {
                if (ui_checkbox(dl, mp, clicked, ix, iy, iw, "Auto-skip 3D shell if helmet already has built-in strobe", &g_optAutoSkipBuiltIn)) {
                    save_settings_ini();
                }
                iy += 25.0f;
            }

            if (ui_button(dl, mp, clicked, ix, iy, iw, 21.0f,
                          g_uiAdvGear ? "v  Hide Color Picker & Scale" : ">  Color Picker, Body RGB & Scale",
                          IM_COL32(30, 38, 48, 245), IM_COL32(46, 58, 72, 255))) {
                g_uiAdvGear = !g_uiAdvGear;
            }
            iy += 25.0f;
            if (g_uiAdvGear) {
                if (ui_color_picker_hsv(dl, mp, lmbDown, clicked, 64, ix, iy, iw, 74.0f,
                                        &editPhys.shellColorR, &editPhys.shellColorG, &editPhys.shellColorB)) {
                    physModified = true;
                }
                iy += 80.0f;
                float srf = (float)editPhys.shellColorR, sgf = (float)editPhys.shellColorG, sbf = (float)editPhys.shellColorB;
                snprintf(buf, sizeof(buf), "%d", editPhys.shellColorR);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 30, ix, iy, thirdW, "Body R", buf, &srf, 0.0f, 255.0f)) { editPhys.shellColorR = (int)lroundf(srf); physModified = true; }
                snprintf(buf, sizeof(buf), "%d", editPhys.shellColorG);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 31, ix + thirdW + 8.0f, iy, thirdW, "Body G", buf, &sgf, 0.0f, 255.0f)) { editPhys.shellColorG = (int)lroundf(sgf); physModified = true; }
                snprintf(buf, sizeof(buf), "%d", editPhys.shellColorB);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 32, ix + (thirdW + 8.0f) * 2.0f, iy, thirdW, "Body B", buf, &sbf, 0.0f, 255.0f)) { editPhys.shellColorB = (int)lroundf(sbf); physModified = true; }
                iy += 32.0f;
                snprintf(buf, sizeof(buf), "%.2fx", editPhys.shellScale);
                if (ui_slider_float(dl, mp, lmbDown, clicked, 33, ix, iy, iw, "Scale", buf, &editPhys.shellScale, 0.40f, 2.50f)) physModified = true;
                if (editPhys.shellModel == SHELL_NONE) {
                    iy += 31.0f;
                    ui_text(dl, ix, iy + 2.0f, IM_COL32(150, 220, 185, 255), "Glow Shape:");
                    if (ui_button(dl, mp, clicked, ix + 86.0f, iy - 1.0f, iw - 86.0f, 20.0f,
                                  k_shapeNames[editPhys.shape], IM_COL32(38, 46, 56, 255), IM_COL32(58, 72, 86, 255))) {
                        editPhys.shape = (editPhys.shape + 1) % SHAPE_COUNT;
                        physModified = true;
                    }
                }
            }
        }

    /* =====================================================================
     * TAB 1: LIGHT & COLOR (Clean Essentials + Collapsible Advanced!)
     * ===================================================================== */
    } else if (g_uiTab == 1) {
        StrobeLightProfile* ep = (g_uiChannel == CH_IR) ? &ch->envProf[g_uiStrobeEnv] : NULL;
        int*   pPattern  = ep ? &ep->pattern           : &ch->pattern;
        int*   pSync     = ep ? &ep->syncMode          : &ch->syncMode;
        float* pFreq     = ep ? &ep->freqHz            : &ch->freqHz;
        float* pDuty     = ep ? &ep->dutyPct           : &ch->dutyPct;
        float* pTrail    = ep ? &ep->afterglowPct      : &ch->afterglowPct;
        int*   pColR     = ep ? &ep->colorR            : &ch->colorR;
        int*   pColG     = ep ? &ep->colorG            : &ch->colorG;
        int*   pColB     = ep ? &ep->colorB            : &ch->colorB;
        float* pCoreInt  = ep ? &ep->coreIntensityPct  : &ch->coreIntensityPct;
        float* pGlowInt  = ep ? &ep->glowIntensityPct  : &ch->glowIntensityPct;
        float* pFlareInt = ep ? &ep->flareIntensityPct : &ch->flareIntensityPct;
        float* pMasterBr = ep ? &ep->masterBrightPct   : &ch->masterBrightPct;

        float ix = cx + 8.0f, iw = cw - 16.0f;
        float halfW  = (iw - 10.0f) * 0.5f;
        float thirdW = (iw - 16.0f) / 3.0f;

        /* Card 1: When Active, Pattern & Color Presets */
        float c1H = (g_uiChannel == CH_IR) ? 184.0f : 158.0f;
        ui_card_box(dl, cx, y, cw, c1H, "1. Light Mode, Pattern & Color",
                    (g_uiChannel == CH_IR) ? k_strobeEnvNames[g_liveStrobeEnv] : k_channelShortNames[g_uiChannel]);
        float iy = y + 27.0f;

        if (g_uiChannel == CH_IR) {
            float ew = (iw - 8.0f) / 3.0f;
            for (int e = 0; e < STROBE_ENV_COUNT; ++e) {
                const StrobeLightProfile* p = &ch->envProf[e];
                bool selE  = (g_uiStrobeEnv == e);
                bool liveE = (g_liveStrobeEnv == e);
                snprintf(buf, sizeof(buf), "%s%s [%s]", liveE ? "*" : "", k_strobeEnvShortNames[e], p->enabled ? "ON" : "OFF");
                float ex = ix + e * (ew + 4.0f);
                if (ui_button(dl, mp, clicked, ex, iy, ew, 21.0f, buf,
                              selE ? IM_COL32(44, 118, 84, 255) : IM_COL32(30, 38, 46, 245),
                              selE ? IM_COL32(60, 148, 106, 255) : IM_COL32(48, 62, 74, 250))) {
                    g_uiStrobeEnv = e;
                    ep = &ch->envProf[g_uiStrobeEnv];
                }
                if (liveE) ui_rect(dl, ex, iy, ex + ew, iy + 21.0f, IM_COL32(130, 225, 255, 200), 3.0f, 1.0f);
            }
            iy += 25.0f;
            snprintf(buf, sizeof(buf), "Emit Light in %s", k_strobeEnvNames[g_uiStrobeEnv]);
            if (ui_checkbox(dl, mp, clicked, ix, iy, iw * 0.62f, buf, &ep->enabled)) {
                scratchModified = true;
                sync_ir_legacy_from_nvg(ch);
                if (!editingUnit || unitCustomized) save_settings_ini();
            }
            if (ui_button(dl, mp, clicked, ix + iw * 0.64f, iy - 1.0f, iw * 0.36f, 20.0f,
                          "Copy -> All 3", IM_COL32(38, 48, 60, 255), IM_COL32(58, 74, 92, 255))) {
                StrobeLightProfile src = *ep;
                for (int e = 0; e < STROBE_ENV_COUNT; ++e) {
                    if (e == g_uiStrobeEnv) continue;
                    bool keepOn = ch->envProf[e].enabled;
                    ch->envProf[e] = src;
                    ch->envProf[e].enabled = keepOn;
                }
                scratchModified = true;
                sync_ir_legacy_from_nvg(ch);
                if (!editingUnit || unitCustomized) save_settings_ini();
            }
            iy += 24.0f;
        } else {
            ui_text(dl, ix, iy + 2.0f, IM_COL32(150, 220, 185, 255), "When Active:");
            if (ui_button(dl, mp, clicked, ix + 92.0f, iy - 1.0f, iw - 92.0f, 21.0f,
                          k_condNames[ch->condMode], IM_COL32(38, 46, 56, 255), IM_COL32(58, 72, 86, 255))) {
                ch->condMode = (ch->condMode + 1) % COND_COUNT;
                scratchModified = true;
                if (!editingUnit || unitCustomized) save_settings_ini();
            }
            iy += 26.0f;
        }

        snprintf(buf, sizeof(buf), "Pattern: %s", k_patternNames[*pPattern]);
        if (ui_button(dl, mp, clicked, ix, iy, halfW, 21.0f, buf, IM_COL32(38, 46, 56, 255), IM_COL32(58, 72, 86, 255))) {
            *pPattern = (*pPattern + 1) % PATTERN_COUNT;
            scratchModified = true;
            if (g_uiChannel == CH_IR) sync_ir_legacy_from_nvg(ch);
            if (!editingUnit || unitCustomized) save_settings_ini();
        }
        snprintf(buf, sizeof(buf), "Sync: %s", k_syncModeNames[*pSync]);
        if (ui_button(dl, mp, clicked, ix + halfW + 10.0f, iy, halfW, 21.0f, buf,
                      (*pSync != SYNC_INDEPENDENT) ? IM_COL32(45, 110, 78, 255) : IM_COL32(38, 46, 56, 255),
                      (*pSync != SYNC_INDEPENDENT) ? IM_COL32(62, 145, 102, 255) : IM_COL32(58, 72, 86, 255))) {
            *pSync = (*pSync + 1) % SYNC_MODE_COUNT;
            scratchModified = true;
            if (g_uiChannel == CH_IR) sync_ir_legacy_from_nvg(ch);
            if (!editingUnit || unitCustomized) save_settings_ini();
        }
        iy += 28.0f;

        ui_text(dl, ix, iy, IM_COL32(150, 220, 185, 255), "Color Presets (click swatch for Color Picker):");
        if (clicked && pt_in_rect(mp, ix + iw - 44.0f, iy - 1.0f, ix + iw, iy + 13.0f)) g_uiAdvLight = !g_uiAdvLight;
        ui_rect_filled(dl, ix + iw - 44.0f, iy - 1.0f, ix + iw, iy + 13.0f, IM_COL32(*pColR, *pColG, *pColB, 255), 3.0f);
        ui_rect(dl, ix + iw - 44.0f, iy - 1.0f, ix + iw, iy + 13.0f, IM_COL32(255, 255, 255, 195), 3.0f, 1.0f);
        iy += 18.0f;

        static const struct { const char* name; int r, g, b; } k_lcol[6] = {
            { "Red",   255,  62,  55 }, { "Green",  88, 255, 118 }, { "Blue",   68, 174, 255 },
            { "Yellow",255, 224,  52 }, { "WP IR", 218, 246, 255 }, { "White", 245, 250, 255 }
        };
        float pw = (iw - 20.0f) / 6.0f;
        for (int p = 0; p < 6; ++p) {
            if (ui_button(dl, mp, clicked, ix + p * (pw + 4.0f), iy, pw, 21.0f, k_lcol[p].name,
                          IM_COL32(36, 44, 54, 255), IM_COL32(60, 74, 88, 255))) {
                *pColR = k_lcol[p].r; *pColG = k_lcol[p].g; *pColB = k_lcol[p].b;
                scratchModified = true;
                if (g_uiChannel == CH_IR) sync_ir_legacy_from_nvg(ch);
                if (!editingUnit || unitCustomized) save_settings_ini();
            }
        }
        iy += 28.0f;

        snprintf(buf, sizeof(buf), "%.0f%%", *pMasterBr);
        if (ui_slider_float(dl, mp, lmbDown, clicked, 12, ix, iy, iw, "Master Brightness", buf, pMasterBr, 10.0f, 250.0f)) scratchModified = true;
        y += c1H + 8.0f;

        /* Card 2: Collapsible Advanced Fine-Tuning (RGB, Blink Speed, Core/Glow/Flare) */
        float c2H = (wy + winH - 26.0f) - y;
        if (c2H < 52.0f) c2H = 52.0f;
        ui_card_box(dl, cx, y, cw, c2H, "2. Advanced Light Tuning", g_uiAdvLight ? "Expanded" : "Collapsed");
        iy = y + 27.0f;

        if (ui_button(dl, mp, clicked, ix, iy, iw, 21.0f,
                      g_uiAdvLight ? "v  Hide Color Picker & Advanced"
                                   : ">  Color Picker, RGB, Blink Speed & Glow",
                      IM_COL32(30, 38, 48, 245), IM_COL32(46, 58, 72, 255))) {
            g_uiAdvLight = !g_uiAdvLight;
        }
        iy += 25.0f;

        if (g_uiAdvLight) {
            if (ui_color_picker_hsv(dl, mp, lmbDown, clicked, 66, ix, iy, iw, 74.0f, pColR, pColG, pColB)) {
                scratchModified = true;
                if (g_uiChannel == CH_IR) sync_ir_legacy_from_nvg(ch);
            }
            iy += 80.0f;
            float rf = (float)*pColR, gf = (float)*pColG, bf = (float)*pColB;
            snprintf(buf, sizeof(buf), "%d", *pColR);
            if (ui_slider_float(dl, mp, lmbDown, clicked, 4, ix, iy, thirdW, "Red", buf, &rf, 0.0f, 255.0f)) { *pColR = (int)lroundf(rf); scratchModified = true; }
            snprintf(buf, sizeof(buf), "%d", *pColG);
            if (ui_slider_float(dl, mp, lmbDown, clicked, 5, ix + thirdW + 8.0f, iy, thirdW, "Green", buf, &gf, 0.0f, 255.0f)) { *pColG = (int)lroundf(gf); scratchModified = true; }
            snprintf(buf, sizeof(buf), "%d", *pColB);
            if (ui_slider_float(dl, mp, lmbDown, clicked, 6, ix + (thirdW + 8.0f) * 2.0f, iy, thirdW, "Blue", buf, &bf, 0.0f, 255.0f)) { *pColB = (int)lroundf(bf); scratchModified = true; }
            iy += 31.0f;

            snprintf(buf, sizeof(buf), "%.2fHz", *pFreq);
            if (ui_slider_float(dl, mp, lmbDown, clicked, 1, ix, iy, thirdW, "Speed", buf, pFreq, 0.20f, 5.00f)) scratchModified = true;
            snprintf(buf, sizeof(buf), "%.0f%%", *pDuty);
            if (ui_slider_float(dl, mp, lmbDown, clicked, 2, ix + thirdW + 8.0f, iy, thirdW, "Duty", buf, pDuty, 5.0f, 80.0f)) scratchModified = true;
            snprintf(buf, sizeof(buf), "%.0f%%", *pTrail);
            if (ui_slider_float(dl, mp, lmbDown, clicked, 3, ix + (thirdW + 8.0f) * 2.0f, iy, thirdW, "Afterglow", buf, pTrail, 0.0f, 100.0f)) scratchModified = true;
            iy += 31.0f;

            snprintf(buf, sizeof(buf), "%.0f%%", *pCoreInt);
            if (ui_slider_float(dl, mp, lmbDown, clicked, 7, ix, iy, thirdW, "Core", buf, pCoreInt, 0.0f, 300.0f)) scratchModified = true;
            snprintf(buf, sizeof(buf), "%.0f%%", *pGlowInt);
            if (ui_slider_float(dl, mp, lmbDown, clicked, 8, ix + thirdW + 8.0f, iy, thirdW, "Glow", buf, pGlowInt, 0.0f, 300.0f)) scratchModified = true;
            snprintf(buf, sizeof(buf), "%.0f%%", *pFlareInt);
            if (ui_slider_float(dl, mp, lmbDown, clicked, 9, ix + (thirdW + 8.0f) * 2.0f, iy, thirdW, "Flare", buf, pFlareInt, 0.0f, 250.0f)) scratchModified = true;
        } else {
            ui_text(dl, ix, iy + 6.0f, IM_COL32(142, 166, 182, 255),
                    "Click above (or the color swatch) for the visual Color Picker & strobe tuning.");
        }

        if (scratchModified && g_uiChannel == CH_IR) sync_ir_legacy_from_nvg(ch);

    /* =====================================================================
     * TAB 2: POSITION (Single Clean Home for All 3D Placement & Angles!)
     * ===================================================================== */
    } else if (g_uiTab == 2) {
        float ix = cx + 8.0f, iw = cw - 16.0f;
        float halfW  = (iw - 8.0f) * 0.5f;
        float thirdW = (iw - 16.0f) / 3.0f;

        /* Card 1: Detected Gear & Save Binding */
        float c1H = 74.0f;
        ui_card_box(dl, cx, y, cw, c1H, "1. Save Position To",
                    g_selInfo.hasSelected ? (curSkinKey[0] ? curSkinKey : curSkinBase) : "No Operator");
        float iy = y + 26.0f;

        float btnW = skinCustomized ? (iw - 92.0f) * 0.5f : (iw - 6.0f) * 0.5f;
        snprintf(buf, sizeof(buf), isVestUi ? "This Vest (%s)" : "This Helmet (%s)",
                 hasSelSkin ? shortSkin : "-");
        if (ui_button(dl, mp, clicked, ix, iy, btnW, 21.0f, buf,
                      (g_uiEditSkin && hasSelSkin) ? IM_COL32(138, 92, 34, 255) : IM_COL32(32, 38, 46, 245),
                      hasSelSkin ? IM_COL32(174, 118, 46, 255) : IM_COL32(38, 44, 52, 245))) {
            if (hasSelSkin) g_uiEditSkin = true;
        }
        if (ui_button(dl, mp, clicked, ix + btnW + 6.0f, iy, btnW, 21.0f,
                      isVestUi ? "All Vests (Global)" : "All Helmets (Global)",
                      !g_uiEditSkin ? IM_COL32(46, 128, 86, 255) : IM_COL32(32, 38, 46, 245),
                      !g_uiEditSkin ? IM_COL32(62, 155, 106, 255) : IM_COL32(48, 58, 70, 255))) {
            g_uiEditSkin = false;
        }
        if (skinCustomized) {
            if (ui_button(dl, mp, clicked, ix + btnW * 2.0f + 12.0f, iy, 80.0f, 21.0f, "Revert",
                          IM_COL32(115, 48, 48, 240), IM_COL32(155, 62, 62, 255))) {
                remove_model_override(g_uiChannel, curSkinKey);
                save_settings_ini();
                resolve_physical_module(g_uiChannel, curSkinKey, curSkinBase, &editPhys);
            }
        }
        if (g_selInfo.hasSelected) {
            snprintf(buf, sizeof(buf), "Auto-Scan Surface: Up %+.1f | Side %+.1f | Back %+.1f cm",
                     g_selInfo.scannedAnchor[g_uiChannel].x * 100.0f,
                     g_selInfo.scannedAnchor[g_uiChannel].y * 100.0f,
                     g_selInfo.scannedAnchor[g_uiChannel].z * 100.0f);
            ui_text(dl, ix, iy + 27.0f, IM_COL32(155, 194, 212, 255), buf);
        }
        y += c1H + 8.0f;

        /* Card 2: Move & Rotate */
        float c2H = (wy + winH - 26.0f) - y;
        if (c2H < 210.0f) c2H = 210.0f;
        float offMax = isVestUi ? 45.0f : 35.0f;
        ui_card_box(dl, cx, y, cw, c2H, "2. Position & Rotation", isVestUi ? "+/-45 cm" : "+/-35 cm");
        iy = y + 26.0f;

        if (isVestUi) {
            static const char* const k_vs[6] = { "Back R", "Back L", "Back Ctr", "R Shldr", "L Shldr", "Chest" };
            float vw = (iw - 20.0f) / 6.0f;
            for (int k = 0; k < 6; ++k) {
                if (ui_button(dl, mp, clicked, ix + k * (vw + 4.0f), iy, vw, 21.0f, k_vs[k],
                              IM_COL32(34, 52, 68, 255), IM_COL32(52, 82, 108, 255))) {
                    ui_apply_vest_spot_preset(k, &editPhys);
                    physModified = true;
                }
            }
            iy += 27.0f;
        }

        snprintf(buf, sizeof(buf), "%+.1f cm", editPhys.upCm);
        if (ui_slider_float(dl, mp, lmbDown, clicked, 20, ix, iy, iw, "Up / Down", buf, &editPhys.upCm, -offMax, offMax)) physModified = true;
        iy += 31.0f;

        snprintf(buf, sizeof(buf), "%+.1f cm", editPhys.sideCm);
        if (ui_slider_float(dl, mp, lmbDown, clicked, 21, ix, iy, iw, "Left / Right", buf, &editPhys.sideCm, -offMax, offMax)) physModified = true;
        iy += 31.0f;

        snprintf(buf, sizeof(buf), "%+.1f cm", editPhys.fwdCm);
        if (ui_slider_float(dl, mp, lmbDown, clicked, 22, ix, iy, iw, "Forward / Back", buf, &editPhys.fwdCm, -offMax, offMax)) physModified = true;
        iy += 33.0f;

        snprintf(buf, sizeof(buf), "%+.0fd", editPhys.shellYawDeg);
        if (ui_slider_float(dl, mp, lmbDown, clicked, 23, ix, iy, thirdW, "Yaw", buf, &editPhys.shellYawDeg, -180.0f, 180.0f)) physModified = true;
        snprintf(buf, sizeof(buf), "%+.0fd", editPhys.shellPitchDeg);
        if (ui_slider_float(dl, mp, lmbDown, clicked, 24, ix + thirdW + 8.0f, iy, thirdW, "Tilt", buf, &editPhys.shellPitchDeg, -180.0f, 180.0f)) physModified = true;
        snprintf(buf, sizeof(buf), "%+.0fd", editPhys.shellRollDeg);
        if (ui_slider_float(dl, mp, lmbDown, clicked, 25, ix + (thirdW + 8.0f) * 2.0f, iy, thirdW, "Roll", buf, &editPhys.shellRollDeg, -180.0f, 180.0f)) physModified = true;
        iy += 33.0f;

        if (editPhys.shellModel == SHELL_IR_PATCH) {
            snprintf(buf, sizeof(buf), "%.0f%%", editPhys.patchCurvePct);
            if (ui_slider_float(dl, mp, lmbDown, clicked, 45, ix, iy, iw, "Curve (Bend)", buf, &editPhys.patchCurvePct, -50.0f, 150.0f)) physModified = true;
            iy += 32.0f;
        }

        /* 1-Click Live Surface Scan: Snap flush + Align normal + Auto-Wrap curvature! */
        {
            bool canSnap = g_selInfo.hasSelected &&
                           (isVestUi ? (g_selInfo.vestPartCount > 0) : (g_selInfo.helmPartCount > 0));
            bool canUndo = (g_snapUndoValid && g_snapUndoCh == g_uiChannel);
            float snapW  = canUndo ? (iw - 94.0f) : iw;
            const char* snapLbl = (editPhys.shellModel == SHELL_IR_PATCH)
                                      ? "Snap & Wrap to Surface (Auto-Scan)"
                                      : "Snap & Align to Surface (Auto-Scan)";
            uint32_t snapBg = canSnap ? IM_COL32(38, 128, 92, 255) : IM_COL32(30, 36, 44, 220);
            uint32_t snapHv = canSnap ? IM_COL32(54, 162, 118, 255) : IM_COL32(36, 42, 50, 220);
            if (ui_button(dl, mp, clicked, ix, iy, snapW, 24.0f, snapLbl, snapBg, snapHv)) {
                if (canSnap) {
                    ResolvedPhysicalModule prev = editPhys;
                    if (snap_and_wrap_module_to_surface(g_uiChannel, &editPhys, g_snapStatusMsg, sizeof(g_snapStatusMsg))) {
                        g_snapUndoValid = true;
                        g_snapUndoCh    = g_uiChannel;
                        g_snapUndoUp    = prev.upCm;
                        g_snapUndoSide  = prev.sideCm;
                        g_snapUndoFwd   = prev.fwdCm;
                        g_snapUndoYaw   = prev.shellYawDeg;
                        g_snapUndoPitch = prev.shellPitchDeg;
                        g_snapUndoRoll  = prev.shellRollDeg;
                        g_snapUndoCurve = prev.patchCurvePct;
                        g_snapStatusOk  = true;
                        physModified    = true;
                    } else {
                        g_snapStatusOk  = false;
                    }
                } else {
                    snprintf(g_snapStatusMsg, sizeof(g_snapStatusMsg), "Select an operator with 3D %s mesh first.",
                             isVestUi ? "vest" : "helmet");
                    g_snapStatusOk = false;
                }
            }
            if (canUndo) {
                if (ui_button(dl, mp, clicked, ix + snapW + 6.0f, iy, 88.0f, 24.0f, "Undo Snap",
                              IM_COL32(92, 66, 36, 245), IM_COL32(132, 94, 48, 255))) {
                    editPhys.upCm          = g_snapUndoUp;
                    editPhys.sideCm        = g_snapUndoSide;
                    editPhys.fwdCm         = g_snapUndoFwd;
                    editPhys.shellYawDeg   = g_snapUndoYaw;
                    editPhys.shellPitchDeg = g_snapUndoPitch;
                    editPhys.shellRollDeg  = g_snapUndoRoll;
                    editPhys.patchCurvePct = g_snapUndoCurve;
                    g_snapUndoValid        = false;
                    snprintf(g_snapStatusMsg, sizeof(g_snapStatusMsg), "Restored pre-snap position & angles.");
                    g_snapStatusOk         = true;
                    physModified           = true;
                }
            }
            iy += 28.0f;

            const char* statusTxt = (g_snapStatusMsg[0] != '\0')
                                        ? g_snapStatusMsg
                                        : "Move offsets over gear, then click Snap to flush-align & auto-wrap.";
            uint32_t statusCol = (g_snapStatusMsg[0] == '\0')
                                     ? IM_COL32(138, 162, 178, 255)
                                     : (g_snapStatusOk ? IM_COL32(130, 242, 182, 255) : IM_COL32(255, 165, 120, 255));
            ui_text(dl, ix, iy, statusCol, statusTxt);
            iy += 18.0f;
        }

        if (ui_button(dl, mp, clicked, ix, iy, halfW, 21.0f, "Zero Offset (0 cm)",
                      IM_COL32(42, 50, 60, 255), IM_COL32(62, 74, 88, 255))) {
            editPhys.upCm = editPhys.sideCm = editPhys.fwdCm = 0.0f;
            physModified = true;
        }
        if (ui_button(dl, mp, clicked, ix + halfW + 8.0f, iy, halfW, 21.0f, "Zero Angles (0 deg)",
                      IM_COL32(42, 50, 60, 255), IM_COL32(62, 74, 88, 255))) {
            editPhys.shellYawDeg = editPhys.shellPitchDeg = editPhys.shellRollDeg = 0.0f;
            physModified = true;
        }

    /* =====================================================================
     * TAB 3: OPTIONS (Squad Visibility Rules & Hotkeys)
     * ===================================================================== */
    } else {
        float ix = cx + 8.0f, iw = cw - 16.0f;
        float halfW = (iw - 10.0f) * 0.5f;

        float c1H = 152.0f;
        ui_card_box(dl, cx, y, cw, c1H, "1. Squad & Visibility Rules", NULL);
        float iy = y + 26.0f;

        if (ui_checkbox(dl, mp, clicked, ix, iy, halfW, "Start Side Lights ON", &g_optVisStartOn)) {
            g_missionVisOn = g_optVisStartOn;
            save_settings_ini();
        }
        if (ui_checkbox(dl, mp, clicked, ix + halfW + 10.0f, iy, halfW, "Friendly Units Only", &g_optFriendlyOnly)) save_settings_ini();
        iy += 22.0f;

        if (ui_checkbox(dl, mp, clicked, ix, iy, halfW, "Require Helmet Equipped", &g_optRequireHelmet)) save_settings_ini();
        if (ui_checkbox(dl, mp, clicked, ix + halfW + 10.0f, iy, halfW, "Hide in Fog of War", &g_optHideInFow)) save_settings_ini();
        iy += 22.0f;

        if (ui_checkbox(dl, mp, clicked, ix, iy, halfW, "Require Friendly NVG", &g_optRequireNvgEqp)) save_settings_ini();
        if (ui_checkbox(dl, mp, clicked, ix + halfW + 10.0f, iy, halfW, "Block Behind Walls", &g_optOccludeWalls)) save_settings_ini();
        iy += 25.0f;

        ui_text(dl, ix, iy + 2.0f, IM_COL32(150, 220, 185, 255), "Side Light Slots:");
        if (ui_button(dl, mp, clicked, ix + 130.0f, iy - 1.0f, iw - 130.0f, 20.0f,
                      k_visPolicyNames[g_optVisSlotPolicy], IM_COL32(38, 46, 56, 255), IM_COL32(58, 72, 86, 255))) {
            g_optVisSlotPolicy = (g_optVisSlotPolicy + 1) % VIS_POLICY_COUNT;
            save_settings_ini();
        }
        iy += 24.0f;

        ui_text(dl, ix, iy + 2.0f, IM_COL32(150, 220, 185, 255), "Downed / KIA:");
        if (ui_button(dl, mp, clicked, ix + 130.0f, iy - 1.0f, iw - 130.0f, 20.0f,
                      k_deadStrobeModeNames[g_optDeadStrobeMode], IM_COL32(38, 46, 56, 255), IM_COL32(58, 72, 86, 255))) {
            g_optDeadStrobeMode = (g_optDeadStrobeMode + 1) % DEAD_STROBE_MODE_COUNT;
            g_optDisableOnDead = (g_optDeadStrobeMode == 0);
            save_settings_ini();
        }
        y += c1H + 8.0f;

        float c2H = (wy + winH - 26.0f) - y;
        if (c2H < 176.0f) c2H = 176.0f;
        ui_card_box(dl, cx, y, cw, c2H, "2. Hotkeys", "Backspace=Clear | Esc=Cancel");
        iy = y + 26.0f;

        const struct { const char* lbl; int vk; int target; uint32_t bg; uint32_t hv; } k_keys[5] = {
            { "Toggle All Top Strobes",     g_optKeyIrToggle,      1, IM_COL32(38, 46, 56, 255), IM_COL32(58, 72, 86, 255) },
            { "Toggle All Side Lights",     g_optKeyVisToggle,     2, IM_COL32(36, 56, 48, 255), IM_COL32(52, 84, 70, 255) },
            { "Toggle Selected Top Strobe", g_optKeyUnitIrToggle,  3, IM_COL32(38, 46, 56, 255), IM_COL32(58, 72, 86, 255) },
            { "Toggle Selected Side Light", g_optKeyUnitVisToggle, 4, IM_COL32(38, 46, 56, 255), IM_COL32(58, 72, 86, 255) },
            { "Open / Close Live Editor",   g_optKeyEditorToggle,  5, IM_COL32(38, 46, 56, 255), IM_COL32(58, 72, 86, 255) }
        };
        for (int k = 0; k < 5; ++k) {
            char kName[32];
            vk_to_name(k_keys[k].vk, kName, sizeof(kName));
            snprintf(buf, sizeof(buf), "%s:  [ %s ]", k_keys[k].lbl,
                     (g_uiCaptureKeyTarget == k_keys[k].target) ? "Press Key..." : kName);
            if (ui_button(dl, mp, clicked, ix, iy, iw, 21.0f, buf, k_keys[k].bg, k_keys[k].hv)) {
                g_uiCaptureKeyTarget = k_keys[k].target;
            }
            iy += 24.0f;
        }
        iy += 5.0f;
        if (ui_button(dl, mp, clicked, ix, iy, iw, 23.0f, "Reset All Settings to Defaults",
                      IM_COL32(115, 45, 45, 255), IM_COL32(160, 58, 58, 255))) {
            reset_all_defaults();
        }
    }

    /* Commit Physical 3D Module / Offset edits immediately to Helmet/Vest Skin or Global */
    if (physModified) {
        if (editingSkin) {
            set_skin_shell_override(g_uiChannel, curSkinKey, &editPhys);
        } else {
            StrobeChannel* g = &g_ch[g_uiChannel];
            g->shellModel       = editPhys.shellModel;
            g->shellScale       = editPhys.shellScale;
            g->shellLengthScale = editPhys.shellLengthScale;
            g->shellThickScale  = editPhys.shellThickScale;
            g->patchDesign      = editPhys.patchDesign;
            g->patchCurvePct    = editPhys.patchCurvePct;
            g->shellYawDeg      = editPhys.shellYawDeg;
            g->shellPitchDeg    = editPhys.shellPitchDeg;
            g->shellRollDeg     = editPhys.shellRollDeg;
            g->shellColorR      = editPhys.shellColorR;
            g->shellColorG      = editPhys.shellColorG;
            g->shellColorB      = editPhys.shellColorB;
            g->shape            = editPhys.shape;
            g->shapeAspect      = editPhys.shapeAspect;
            g->shapeAngleDeg    = editPhys.shapeAngleDeg;
            g->offsetUpCm       = editPhys.upCm;
            g->offsetSideCm     = editPhys.sideCm;
            g->offsetFwdCm      = editPhys.fwdCm;
        }
        if (g_uiActiveSlider < 0) save_settings_ini();
    }

    /* Auto-promote scratch light edits in Unit Scope into a custom UnitProfile immediately */
    if (editingUnit && !unitCustomized && scratchModified) {
        activeUp = get_or_create_unit_profile(g_selInfo.unitKey, g_selInfo.unitIsPersistent);
        if (activeUp) {
            activeUp->chCfg[g_uiChannel]    = scratchCfg;
            activeUp->chCustom[g_uiChannel] = true;
            if (g_uiActiveSlider < 0) save_settings_ini();
        }
    }

    /* Clean footer bar */
    snprintf(buf, sizeof(buf), "IR: %s | Vis: %s | Patches: %d | Units: %d | Saved Skins: %d",
             (g_ch[CH_IR].enabled && g_missionIrOn) ? "ON" : "OFF",
             ((g_ch[CH_VIS1].enabled || g_ch[CH_VIS2].enabled) && g_missionVisOn) ? "ON" : "OFF",
             get_patch_count(),
             g_unitProfileCount,
             count_total_skin_overrides());
    ui_text(dl, cx, wy + winH - 20.0f, IM_COL32(142, 166, 182, 255), buf);
}

#endif /* FITD_LIVE_EDITOR_H */
