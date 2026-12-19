package org.openxray;

import java.util.LinkedHashMap;
import java.util.Map;

/** The three tester profiles. Only comfort controls are read from user preferences. */
final class QuestProfile {
    static final int PRESET_PERF = 0, PRESET_BALANCED = 1, PRESET_ULTRA = 2;
    private final boolean mIsQuest2;

    QuestProfile(boolean quest2) {
        mIsQuest2 = quest2;
    }

    static int preset(int saved) {
        // Includes migration from the old fourth "Balance+" preset.
        return saved == PRESET_PERF || saved == PRESET_ULTRA ? saved : PRESET_BALANCED;
    }

    static int refresh(int saved) {
        return saved == 90 ? 90 : 72;
    }

    // Keep the 3/3S native build's pacing choices independent of prior AppSW builds.
    // A rollback still sees the original preferences. Quest 2 keeps its defaults.
    String refreshKey() { return mIsQuest2 ? "vr_refresh_hz" : "native_vr_refresh_hz"; }
    String warpKey() { return mIsQuest2 ? "app_warp" : "native_app_warp"; }
    boolean defaultWarp() { return mIsQuest2; }

    int eyeSize(int preset) {
        switch (preset) {
            case PRESET_PERF: return mIsQuest2 ? 1024 : 1184;
            case PRESET_ULTRA: return mIsQuest2 ? 1280 : 1536;
            default: return mIsQuest2 ? 1152 : 1376;
        }
    }

    String arguments(int preset, int hz, boolean smoothTurn, boolean warp, boolean russian) {
        int eye = eyeSize(preset);
        return "-copvr -no_occq -copvr_eye " + eye + "x" + eye + " -copvr_hz " + refresh(hz)
            + " -copvr_max_local_shadows " + getMaxLocalShadows(preset)
            + (russian ? " -copvr_lang_rus" : " -copvr_lang_eng")
            + (smoothTurn ? " -copvr_smooth_turn" : "")
            + (warp ? " -copvr_appsw" : "")
            + " -copvr_stable_aa -copvr_fused_aa -copvr_masks -copvr_relief -copvr_contacts -copvr_fullbody"
            + " -copvr_skip_base_camera_work -copvr_shadow_face_cull -nointro -nogameintro"
            + " -copvr_stereo_views -copvr_joint_static_tree -copvr_gc_prefetch -copvr_thread_submit -copvr_oled_regions"
            + " -copvr_warm_gear -copvr_preload_avatar -copvr_gc_compact -copvr_tree_upload"
            + " -copvr_grass_rows -copvr_leaf_reuse -copvr_gc_remark"
            + (!mIsQuest2 ? " -copvr_warm_hud -copvr_particle_pool -copvr_voice_lookup" : "")
            + (!mIsQuest2 && !warp ? " -copvr_grass_pairs" : "")
            + (!mIsQuest2 && !warp && preset == PRESET_BALANCED
                ? " -copvr_native_light -copvr_world_leaves -copvr_leaf_cones -copvr_tile_post"
                    + " -copvr_cloud_pairs -copvr_terrain_pairs"
                    + (refresh(hz) == 72 ? " -copvr_queue_resources -copvr_terrain_occlusion" : "") : "")
            + " -copvr_dual_frame -copvr_ahead -copvr_pace_stats"
            + (mIsQuest2 ? " -copvr_quest2 -copvr_no_meta_sharp" : "")
            + (!mIsQuest2 && preset == PRESET_BALANCED ? " -copvr_light_resolve" : "");
    }

    private int getMaxLocalShadows(int preset)
    {
        if (mIsQuest2)
        {
            switch (preset)
            {
                case PRESET_PERF:
                    return 0;
                case PRESET_ULTRA:
                    return 4;
                case PRESET_BALANCED:
                default:
                    return 2;
            }
        }
        switch (preset)
        {
            case PRESET_PERF:
                return 0;
            case PRESET_ULTRA:
                return 36;
            case PRESET_BALANCED:
            default:
                return 24;
        }
    }

    Map<String, String> cvars(int preset)
    {
        Map<String, String> cvars = new LinkedHashMap<>();
        cvars.put("renderer", "renderer_rgl");
        cvars.put("rs_fps", "off");
        // Common verified Quest 3 / GLES invariants
        cvars.put("r2_aa", "off"); // GLES NAA final pass includes spatial FXAA; legacy r2_aa selects another shader.
        cvars.put("r2_mt_calculate", "0");
        cvars.put("r2_mt_render", "0");
        cvars.put("r2_sun", "on");
        cvars.put("r2_sun_quality", "st_opt_medium");
        cvars.put("r2_sun_focus", "on");
        cvars.put("r2_sun_tsm", "on");
        cvars.put("r2_sun_shafts", "st_opt_off");
        cvars.put("r2_ls_bloom_fast", "on");
        cvars.put("r2_ls_bloom_threshold", "0.85");
        cvars.put("r2_tf_mipbias", "0.");
        cvars.put("r1_tf_mipbias", "0.");
        cvars.put("rs_c_brightness", "1.");
        cvars.put("rs_c_contrast", "1.");
        cvars.put("rs_c_gamma", "1.");
        cvars.put("r2_ssao", "st_opt_off");
        cvars.put("r2_ssao_mode", "disabled");
        cvars.put("r2_dof_enable", "off");
        cvars.put("r2_gi", "off");
        cvars.put("r2_mblur", "0.");
        cvars.put("r2_volumetric_lights", "off");
        cvars.put("r3_dynamic_wet_surfaces", "off");
        cvars.put("r3_volumetric_smoke", "off");
        cvars.put("r2_soft_water", "off");
        cvars.put("r3_water_refl", "st_opt_off");
        cvars.put("r3_water_refl_half_depth", "off");
        cvars.put("r3_water_refl_jitter", "off");
        cvars.put("r3_msaa", "st_opt_off");
        cvars.put("r3_msaa_alphatest", "st_opt_off");
        cvars.put("r2_steep_parallax", "off");
        cvars.put("lua_gc_method", "gc_timeout");
        cvars.put("lua_gc_timeout", "800");
        cvars.put("r__actor_shadow", "off");
        cvars.put("rs_v_sync", "off");
        cvars.put("copvr_show_interaction_zones", "off");

        if (mIsQuest2)
        {
            putQuest2PresetCvars(cvars, preset);
        }
        else if (preset == PRESET_PERF)
        {
            cvars.put("r2_smap_size", "1024");
            cvars.put("r2_sun_far", "70.");
            cvars.put("r2_sun_near", "16.");
            cvars.put("r2_slight_fade", "0.45");
            cvars.put("r2_ls_bloom_kernel_scale", "0.0");
            cvars.put("r2_detail_bump", "off");
            cvars.put("r2_soft_particles", "off");
            cvars.put("r__detail_radius", "64");
            cvars.put("r__detail_density", "0.68");
            cvars.put("r__geometry_lod", "0.9");
            cvars.put("r2_ssa_lod_a", "52.");
            cvars.put("r2_ssa_lod_b", "30.");
            cvars.put("r__tf_aniso", "8");
            cvars.put("rs_vis_distance", "1.0");
            cvars.put("texture_lod", "0");
        }
        else if (preset == PRESET_ULTRA)
        {
            cvars.put("r2_smap_size", "1536");
            cvars.put("r2_sun_far", "105.");
            cvars.put("r2_sun_near", "18.");
            cvars.put("r2_slight_fade", "1.0");
            cvars.put("r2_ls_bloom_kernel_scale", "0.0");
            cvars.put("r2_detail_bump", "on");
            cvars.put("r2_soft_particles", "off");
            cvars.put("r__detail_radius", "80");
            cvars.put("r__detail_density", "0.46");
            cvars.put("r__geometry_lod", "1.2");
            cvars.put("r2_ssa_lod_a", "36.");
            cvars.put("r2_ssa_lod_b", "18.");
            cvars.put("r__tf_aniso", "16");
            cvars.put("rs_vis_distance", "1.35");
            cvars.put("texture_lod", "0");
        }
        else
        {
            // Former Balance+ geometry and foliage settings.
            cvars.put("r2_smap_size", "1536");
            cvars.put("r2_sun_far", "85.");
            cvars.put("r2_sun_near", "16.");
            cvars.put("r2_slight_fade", "0.85");
            cvars.put("r2_ls_bloom_kernel_scale", "0.0");
            cvars.put("r2_detail_bump", "on");
            cvars.put("r2_soft_particles", "off");
            cvars.put("r__detail_radius", "64");
            cvars.put("r__detail_density", "0.46");
            cvars.put("r__geometry_lod", "1.12");
            cvars.put("r2_ssa_lod_a", "40.");
            cvars.put("r2_ssa_lod_b", "21.");
            cvars.put("r__tf_aniso", "16");
            cvars.put("rs_vis_distance", "1.2");
            cvars.put("texture_lod", "0");
        }
        return cvars;
    }

    /**
     * Quest 2 tables. texture_lod 2 = skip the top mip of every mipmapped world texture
     * (honored by the GLES loader), which keeps the ~750 MB texture set near ~200 MB.
     * r2_sun_quality stays st_opt_medium: st_opt_low leaves SUN_QUALITY undefined in GLSL (#if error on GLES).
     * Higher r__detail_density = sparser grass (fewer CPU-side grass instances per eye).
     */
    private void putQuest2PresetCvars(Map<String, String> cvars, int preset)
    {
        cvars.put("r2_smap_size", "1024");
        cvars.put("r2_ls_bloom_kernel_scale", "0.0");
        cvars.put("r2_soft_particles", "off");
        cvars.put("r2_sun_details", "off");
        cvars.put("r2_steep_parallax", "off");
        cvars.put("r__detail_radius", "49");
        if (preset == PRESET_PERF)
        {
            cvars.put("r2_sun_quality", "st_opt_medium");
            cvars.put("r2_sun_far", "55.");
            cvars.put("r2_sun_near", "12.");
            cvars.put("r2_slight_fade", "0.35");
            cvars.put("r2_detail_bump", "off");
            cvars.put("r__detail_density", "0.85");
            cvars.put("r__geometry_lod", "0.75");
            cvars.put("r2_ssa_lod_a", "64.");
            cvars.put("r2_ssa_lod_b", "40.");
            cvars.put("r__tf_aniso", "4");
            cvars.put("rs_vis_distance", "0.85");
            cvars.put("texture_lod", "2");
        }
        else if (preset == PRESET_ULTRA)
        {
            cvars.put("r2_sun_quality", "st_opt_medium");
            cvars.put("r2_sun_far", "80.");
            cvars.put("r2_sun_near", "16.");
            cvars.put("r2_slight_fade", "0.85");
            cvars.put("r2_detail_bump", "on");
            cvars.put("r__detail_density", "0.62");
            cvars.put("r__geometry_lod", "1.0");
            cvars.put("r2_ssa_lod_a", "48.");
            cvars.put("r2_ssa_lod_b", "26.");
            cvars.put("r__tf_aniso", "8");
            cvars.put("rs_vis_distance", "1.1");
            cvars.put("texture_lod", "0");
        }
        else
        {
            cvars.put("r2_sun_quality", "st_opt_medium");
            cvars.put("r2_sun_far", "65.");
            cvars.put("r2_sun_near", "14.");
            cvars.put("r2_slight_fade", "0.40");
            cvars.put("r2_detail_bump", "off");
            cvars.put("r__detail_density", "0.72");
            cvars.put("r__geometry_lod", "0.85");
            cvars.put("r2_ssa_lod_a", "56.");
            cvars.put("r2_ssa_lod_b", "32.");
            cvars.put("r__tf_aniso", "8");
            cvars.put("rs_vis_distance", "0.95");
            cvars.put("texture_lod", "2");
        }
    }
}
