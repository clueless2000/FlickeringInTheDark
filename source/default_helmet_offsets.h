/*
 * default_helmet_offsets.h
 * Built-in calibrated default helmet offsets & orientations for Flickering in the Dark.
 * Auto-generated from local calibrated realistic_helmet_ir.ini.
 */
#ifndef DEFAULT_HELMET_OFFSETS_H
#define DEFAULT_HELMET_OFFSETS_H

typedef struct DefaultHelmetOffsetSeed {
    int         ch;
    const char* key;
    float       upCm, sideCm, fwdCm;
    int         shellModel;
    float       shellScale;
    float       yawDeg, pitchDeg, rollDeg;
    int         colorR, colorG, colorB;
    int         shape;
    float       shapeAspect, shapeAngleDeg;
} DefaultHelmetOffsetSeed;

static const DefaultHelmetOffsetSeed k_defaultHelmetOffsets[] = {
    { 0, "balistic_helmet_covered_ngf.khm", -0.24f, 0.00f, -0.10f, 2, 0.96f, 0.0f, -2.0f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "balistic_helmet_ngf.khm", -0.24f, 0.00f, -0.10f, 2, 0.96f, 0.0f, -2.0f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "balistic_helmet_on_gasmask_ngf.khm", -0.17f, 0.00f, -0.13f, 2, 0.96f, 0.0f, -1.2f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "balistic_helmet_vdv_ngf.khm", -0.03f, 0.00f, 0.22f, 2, 0.96f, 0.0f, 2.1f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "ballistic_helmet_vdv_02_ngf.khm", -0.30f, 0.00f, -0.10f, 2, 0.96f, 0.0f, -3.1f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "cia_ballistic_helmet.khm", -0.32f, 0.00f, -0.60f, 2, 0.96f, 0.0f, -6.1f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "fbc_hrt.khm", -0.20f, 0.00f, -0.12f, 2, 0.96f, 0.0f, -2.7f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "fths_gbrs.khm", -0.26f, 0.00f, -0.17f, 2, 0.96f, 0.0f, -1.6f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "fths_hourglass.khm", -0.26f, 0.00f, -0.17f, 2, 0.96f, 0.0f, -1.6f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "helmet_altyn_ngf.khm", -0.32f, 0.00f, -0.13f, 2, 0.96f, 0.0f, 0.2f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "helmet_amp_hrt.khm", -0.22f, 0.00f, -0.16f, 2, 0.96f, 0.0f, -2.8f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "helmet_fast_bump_hrt.khm", -0.27f, 0.00f, -0.14f, 2, 0.96f, 0.0f, -4.0f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "helmet_lwh_covered_ngf.khm", -0.36f, 0.00f, -0.48f, 2, 0.96f, 0.0f, -4.7f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "helmet_nws_srt_ngf.khm", -0.25f, 0.00f, -0.15f, 2, 0.96f, 0.0f, -2.4f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "helmet_pasgt_ngf.khm", -0.36f, 0.00f, -0.48f, 2, 0.96f, 0.0f, -4.7f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "helmet_sentry_hrt.khm", -0.31f, 0.00f, -0.11f, 2, 0.96f, 0.0f, -2.7f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "helmet_twe_hrt.khm", -0.28f, 0.00f, -0.15f, 2, 0.96f, 0.0f, -2.2f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "helmet_twr_hrt.khm", -0.28f, 0.00f, -0.15f, 2, 0.96f, 0.0f, -2.2f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "jsoc_helmet_gunfighter.khm", -0.20f, 0.00f, -0.16f, 2, 0.96f, 0.0f, -2.5f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "jsoc_helmet_xp_2.khm", -0.43f, 0.00f, -0.96f, 2, 0.96f, 0.0f, -6.5f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "maska_helmet_close_ngf.khm", -0.07f, 0.00f, 0.23f, 2, 0.96f, 0.0f, -1.0f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "maska_helmet_ngf.khm", -0.21f, 0.00f, -0.61f, 2, 0.96f, 0.0f, -3.8f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "mfg_low_cut_swat_helmet.khm", -0.25f, 0.00f, -0.15f, 2, 0.96f, 0.0f, -2.4f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "mich_helmet_ngf.khm", 0.01f, 0.00f, 0.78f, 2, 0.96f, 0.0f, 0.6f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "mich_helmet_on_gasmask_ngf.khm", -0.23f, 0.00f, -0.15f, 2, 0.96f, 0.0f, -1.7f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "msoc_helmet_airframe.khm", 0.08f, 0.00f, 0.72f, 2, 0.96f, 0.0f, 3.3f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "mt_blackbeard.khm", 0.02f, 0.00f, 0.75f, 2, 0.96f, 0.0f, 0.7f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "mt_roughneck.khm", 0.02f, 0.00f, 0.75f, 2, 0.96f, 0.0f, 0.7f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "n+_bump_helmet_no_mount.khm", -0.12f, 0.00f, 0.79f, 2, 0.96f, 0.0f, 0.0f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "nghs_sparta.khm", -0.39f, 0.00f, -0.58f, 2, 0.96f, 0.0f, -4.3f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "nghs_swift.khm", -0.26f, 0.00f, -0.17f, 2, 0.96f, 0.0f, -1.6f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "ranger_grenadier_helmet.khm", -0.28f, 0.00f, -0.63f, 2, 0.96f, 0.0f, -15.1f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "ranger_marksman_helmet.khm", -0.26f, 0.00f, -0.15f, 2, 0.96f, 0.0f, -3.9f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "ranger_medic_helmet.khm", -0.26f, 0.00f, -0.15f, 2, 0.96f, 0.0f, -3.9f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "ranger_support_helmet.khm", -0.10f, 0.00f, 0.26f, 2, 0.96f, 0.0f, 1.2f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "sf_gbrs.khm", -0.10f, 0.00f, 0.28f, 2, 0.96f, 0.0f, 2.3f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "swat_helmet.khm", -0.69f, 0.00f, -1.05f, 2, 0.96f, 0.0f, -5.5f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "swat_sapper_helmet.khm", -0.26f, 0.00f, -0.15f, 2, 0.96f, 0.0f, -3.9f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "team_wendy_exfil_hrt.khm", -0.20f, 0.00f, -0.14f, 2, 0.96f, 0.0f, -1.4f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 0, "usf_helmet_pasgt.khm", -0.24f, 0.00f, -0.11f, 2, 0.96f, 0.0f, -3.0f, 0.0f, 132, 118, 96, 0, 2.20f, 0.0f },
    { 1, "fths_gbrs.khm", -0.57f, 0.01f, -2.24f, 1, 0.84f, -3.0f, 2.3f, 3.2f, 152, 136, 112, 1, 2.65f, 0.0f },
    { 2, "fths_gbrs.khm", -0.57f, -0.01f, -2.24f, 1, 0.84f, 3.0f, 2.3f, -3.2f, 152, 136, 112, 1, 2.65f, 0.0f },
};

#endif /* DEFAULT_HELMET_OFFSETS_H */
