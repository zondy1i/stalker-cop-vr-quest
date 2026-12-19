#include "StdAfx.h"
#include "player_hud.h"
#include "copvr/game_vr_controls.hpp"
#include "copvr/game_vr_projectile_muzzle.hpp"
#include "copvr/game_vr_optics_pass.hpp"
#include "copvr/game_vr_arms.hpp"
#include "HudItem.h"
#include "xrUICore/ui_base.h"
#include "Actor.h"
#include "physic_item.h"
#include "static_cast_checked.hpp"
#include "ActorEffector.h"
#include "WeaponKnife.h"
#include "WeaponMagazinedWGrenade.h" // XXX: move somewhere
#include "GamePersistent.h"
#include "copvr/game_vr_belt_render.hpp"
#include "copvr/game_vr_grenade_render.hpp"
#include "copvr/game_vr_weapon_parts.hpp"
#if defined(XR_PLATFORM_ANDROID)
#include "copvr/temporal_api.hpp"
#endif

player_hud* g_player_hud = nullptr;
extern ENGINE_API shared_str current_player_hud_sect;

// --#SM+# Begin--
constexpr float PITCH_OFFSET_R    = 0.0f;   // Насколько сильно ствол смещается вбок (влево) при вертикальных поворотах камеры
constexpr float PITCH_OFFSET_N    = 0.0f;   // Насколько сильно ствол поднимается\опускается при вертикальных поворотах камеры
constexpr float PITCH_OFFSET_D    = 0.02f;  // Насколько сильно ствол приближается\отдаляется при вертикальных поворотах камеры
constexpr float PITCH_LOW_LIMIT   = -PI;    // Минимальное значение pitch при использовании совместно с PITCH_OFFSET_N
constexpr float ORIGIN_OFFSET     = -0.05f; // Фактор влияния инерции на положение ствола (чем меньше, тем масштабней инерция)
constexpr float ORIGIN_OFFSET_AIM = -0.03f; // (Для прицеливания)
constexpr float TENDTO_SPEED      = 5.f;    // Скорость нормализации положения ствола
constexpr float TENDTO_SPEED_AIM  = 8.f;    // (Для прицеливания)
// --#SM+# End--

float CalcMotionSpeed(const shared_str& anim_name, const float anim_speed)
{
    // Apply custom animation speeds / configuration only for singleplayer games.
    // Fast reloading / showing / hiding animation does not seem fair.
    if (IsGameTypeSingle())
        return anim_speed;
    else
        return (anim_name == "anm_show" || anim_name == "anm_hide") ? 2.0f : 1.0f;
}

const player_hud_motion* player_hud_motion_container::find_motion(const shared_str& name) const
{
    const auto it = m_anims.find(name);
    return it != m_anims.end() ? &it->second : nullptr;
}

void player_hud_motion_container::load(IKinematicsAnimated* model, const shared_str& sect)
{
    const CInifile::Sect& _sect = pSettings->r_section(sect);

    for (const auto& [name, anm] : _sect.Data)
    {
        if (0 == strncmp(name.c_str(), "anm_",  sizeof("anm_")  - 1) ||
            0 == strncmp(name.c_str(), "anim_", sizeof("anim_") - 1))
        {
            player_hud_motion pm;

            if (_GetItemCount(anm.c_str()) == 1)
            {
                pm.m_base_name = anm;
                pm.m_additional_name = anm;
                pm.m_anim_speed = 1.f;
            }
            else
            {
                R_ASSERT2(_GetItemCount(anm.c_str()) <= 3, anm.c_str());
                string512 str_item;
                _GetItem(anm.c_str(), 0, str_item);
                pm.m_base_name = str_item;

                _GetItem(anm.c_str(), 1, str_item);
                pm.m_additional_name = xr_strlen(str_item) > 0 ? str_item : pm.m_base_name;

                _GetItem(anm.c_str(), 2, str_item);
                pm.m_anim_speed = xr_strlen(str_item) > 0 ? atof(str_item) : 1.f;
            }

            // and load all motions for it
            for (u32 i = 0; i <= 8; ++i)
            {
                string512 buff;
                if (i == 0)
                    xr_strcpy(buff, pm.m_base_name.c_str());
                else
                    xr_sprintf(buff, "%s%d", pm.m_base_name.c_str(), i);

                MotionID motion_ID = model->ID_Cycle_Safe(buff);
                if (motion_ID.valid())
                {
                    pm.m_animations.emplace_back(motion_descr{ std::move(motion_ID), buff });
#ifdef DEBUG
//					Msg(" alias=[%s] base=[%s] name=[%s]",pm.m_alias_name.c_str(), pm.m_base_name.c_str(), buff);
#endif // #ifdef DEBUG
                }
            }
            R_ASSERT2(!pm.m_animations.empty(), make_string("motion not found [%s]", pm.m_base_name.c_str()).c_str());

            m_anims.emplace(name, std::move(pm));
        }
    }
}

Fvector& attachable_hud_item::hands_attach_pos() { return m_measures.m_hands_attach[0]; }
Fvector& attachable_hud_item::hands_attach_rot() { return m_measures.m_hands_attach[1]; }

Fvector& attachable_hud_item::hands_offset_pos()
{
    const u8 idx = m_parent_hud_item->GetCurrentHudOffsetIdx();
    return m_measures.m_hands_offset[0][idx];
}

Fvector& attachable_hud_item::hands_offset_rot()
{
    u8 idx = m_parent_hud_item->GetCurrentHudOffsetIdx();
    return m_measures.m_hands_offset[1][idx];
}

void attachable_hud_item::set_bone_visible(const shared_str& bone_name, BOOL bVisibility, BOOL bSilent)
{
    const u16 bone_id = m_model->LL_BoneID(bone_name);
    if (bone_id == BI_NONE)
    {
        if (bSilent)
            return;
        R_ASSERT2(false, make_string("model [%s] has no bone [%s]", m_visual_name.c_str(), bone_name.c_str()).c_str());
    }
    const BOOL bVisibleNow = m_model->LL_GetBoneVisible(bone_id);
    if (bVisibleNow != bVisibility)
        m_model->LL_SetBoneVisible(bone_id, bVisibility, TRUE);
}

void attachable_hud_item::update(bool bForce)
{
    if (!bForce && m_upd_firedeps_frame == Device.dwFrame)
        return;

    const bool is_16x9 = UICore::is_widescreen();

    if (m_measures.m_prop_flags.test(hud_item_measures::e_16x9_mode_now) != is_16x9)
    {
        reload_measures();
    }

    if (GamePersistent().GetHudTuner().is_active())
        m_measures.update(m_attach_offset);

    m_parent->calc_transform(m_attach_place_idx, m_attach_offset, m_item_transform);
    m_upd_firedeps_frame = Device.dwFrame;

    if (IKinematicsAnimated* ka = m_model->dcast_PKinematicsAnimated())
    {
        ka->UpdateTracks();
        ka->dcast_PKinematics()->CalculateBones_Invalidate();
        ka->dcast_PKinematics()->CalculateBones(TRUE);
    }
}

void attachable_hud_item::update_hud_additional(Fmatrix& trans) const
{
    if (m_parent_hud_item)
    {
        m_parent_hud_item->UpdateHudAdditonal(trans);
    }
}

void attachable_hud_item::setup_firedeps(firedeps& fd)
{
    update(false);
    // fire point&direction
    if (m_measures.m_prop_flags.test(hud_item_measures::e_fire_point))
    {
        Fmatrix& fire_mat = m_model->LL_GetTransform(m_measures.m_fire_bone);
        fire_mat.transform_tiny(fd.vLastFP, m_measures.m_fire_point_offset);
        m_item_transform.transform_tiny(fd.vLastFP);

        fd.vLastFD.set(0.f, 0.f, 1.f);
        m_item_transform.transform_dir(fd.vLastFD);
        VERIFY(_valid(fd.vLastFD));
        VERIFY(_valid(fd.vLastFD));

        fd.m_FireParticlesXForm.identity();
        fd.m_FireParticlesXForm.k.set(fd.vLastFD);
        Fvector::generate_orthonormal_basis_normalized(
            fd.m_FireParticlesXForm.k, fd.m_FireParticlesXForm.j, fd.m_FireParticlesXForm.i);
        VERIFY(_valid(fd.m_FireParticlesXForm));
    }

    if (m_measures.m_prop_flags.test(hud_item_measures::e_fire_point2))
    {
        Fmatrix& fire_mat = m_model->LL_GetTransform(m_measures.m_fire_bone2);
        fire_mat.transform_tiny(fd.vLastFP2, m_measures.m_fire_point2_offset);
        m_item_transform.transform_tiny(fd.vLastFP2);
        VERIFY(_valid(fd.vLastFP2));
        VERIFY(_valid(fd.vLastFP2));
    }

    if (m_measures.m_prop_flags.test(hud_item_measures::e_shell_point))
    {
        Fmatrix& fire_mat = m_model->LL_GetTransform(m_measures.m_shell_bone);
        fire_mat.transform_tiny(fd.vLastSP, m_measures.m_shell_point_offset);
        m_item_transform.transform_tiny(fd.vLastSP);
        VERIFY(_valid(fd.vLastSP));
        VERIFY(_valid(fd.vLastSP));
    }
}

bool attachable_hud_item::need_renderable() const { return m_parent_hud_item->need_renderable(); }

void attachable_hud_item::render(u32 context_id, IRenderable* root)
{
#if defined(XR_PLATFORM_ANDROID)
    copvr_temporal_local(Device.dwFrame, m_model->dcast_RenderVisual());
#endif
    GEnv.Render->add_Visual(context_id, root, m_model->dcast_RenderVisual(), m_item_transform);
    m_parent_hud_item->render_hud_mode();
}

bool attachable_hud_item::render_item_ui_query() const { return m_parent_hud_item->render_item_3d_ui_query(); }
void attachable_hud_item::render_item_ui() const { m_parent_hud_item->render_item_3d_ui(); }

Fmatrix hud_item_measures::load(const shared_str& sect_name, IKinematics* K)
{
    const bool is_16x9 = UICore::is_widescreen();
    string64 _prefix;
    xr_sprintf(_prefix, "%s", is_16x9 ? "_16x9" : "");
    string128 val_name;

    strconcat(val_name, "hands_position", _prefix);
    m_hands_attach[0] = pSettings->r_fvector3(sect_name, val_name);
    strconcat(val_name, "hands_orientation", _prefix);
    m_hands_attach[1] = pSettings->r_fvector3(sect_name, val_name);

    m_item_attach[0] = pSettings->r_fvector3(sect_name, "item_position");
    m_item_attach[1] = pSettings->r_fvector3(sect_name, "item_orientation");

    Fmatrix attach_offset;
    update(attach_offset);

    shared_str bone_name;
    m_prop_flags.set(e_fire_point, pSettings->line_exist(sect_name, "fire_bone"));
    if (m_prop_flags.test(e_fire_point))
    {
        bone_name = pSettings->r_string(sect_name, "fire_bone");
        m_fire_bone = K->LL_BoneID(bone_name);
        m_fire_point_offset = pSettings->r_fvector3(sect_name, "fire_point");
    }
    else
        m_fire_point_offset = {};

    m_prop_flags.set(e_fire_point2, pSettings->line_exist(sect_name, "fire_bone2"));
    if (m_prop_flags.test(e_fire_point2))
    {
        bone_name = pSettings->r_string(sect_name, "fire_bone2");
        m_fire_bone2 = K->LL_BoneID(bone_name);
        m_fire_point2_offset = pSettings->r_fvector3(sect_name, "fire_point2");
    }
    else
        m_fire_point2_offset = {};

    m_prop_flags.set(e_shell_point, pSettings->line_exist(sect_name, "shell_bone"));
    if (m_prop_flags.test(e_shell_point))
    {
        bone_name = pSettings->r_string(sect_name, "shell_bone");
        m_shell_bone = K->LL_BoneID(bone_name);
        m_shell_point_offset = pSettings->r_fvector3(sect_name, "shell_point");
    }
    else
        m_shell_point_offset = {};

    m_hands_offset[0][0] = {};
    m_hands_offset[1][0] = {};

    strconcat(val_name, "aim_hud_offset_pos", _prefix);
    m_hands_offset[0][1] = pSettings->r_fvector3(sect_name, val_name);
    strconcat(val_name, "aim_hud_offset_rot", _prefix);
    m_hands_offset[1][1] = pSettings->r_fvector3(sect_name, val_name);

    strconcat(val_name, "gl_hud_offset_pos", _prefix);
    m_hands_offset[0][2] = pSettings->r_fvector3(sect_name, val_name);
    strconcat(val_name, "gl_hud_offset_rot", _prefix);
    m_hands_offset[1][2] = pSettings->r_fvector3(sect_name, val_name);

    R_ASSERT2(pSettings->line_exist(sect_name, "fire_point") == pSettings->line_exist(sect_name, "fire_bone"),
        sect_name.c_str());
    R_ASSERT2(pSettings->line_exist(sect_name, "fire_point2") == pSettings->line_exist(sect_name, "fire_bone2"),
        sect_name.c_str());
    R_ASSERT2(pSettings->line_exist(sect_name, "shell_point") == pSettings->line_exist(sect_name, "shell_bone"),
        sect_name.c_str());

    load_inertion_params(sect_name);
    m_prop_flags.set(e_16x9_mode_now, is_16x9);

    return attach_offset;
}

Fmatrix hud_item_measures::load_monolithic(const shared_str& sect_name, IKinematics* K, CHudItem* owner)
{
    m_item_attach[0] = pSettings->r_fvector3(sect_name, "position");
    m_item_attach[1] = pSettings->r_fvector3(sect_name, "orientation");

    Fmatrix attach_offset;
    update(attach_offset);

    // fire bone
    if (auto* wpn = smart_cast<CWeapon*>(owner))
    {
        cpcstr fire_bone = pSettings->r_string(sect_name, "fire_bone");
        m_fire_bone = K->LL_BoneID(fire_bone);
        if (m_fire_bone >= K->LL_BoneCount())
            xrDebug::Fatal(DEBUG_INFO, "There is no '%s' bone for weapon '%s'.", fire_bone, sect_name.c_str());
        m_fire_bone2 = m_fire_bone;
        m_shell_bone = m_fire_bone;

        m_fire_point_offset = pSettings->r_fvector3(sect_name, "fire_point");
        m_fire_point2_offset = pSettings->read_if_exists<Fvector3>(sect_name, "fire_point2", m_fire_point_offset);

        if (pSettings->line_exist(owner->object().cNameSect(), "shell_particles"))
            m_shell_point_offset = pSettings->r_fvector3(sect_name, "shell_point");
        else
            m_shell_point_offset.set(0, 0, 0);

        m_hands_offset[0][0] = {};
        m_hands_offset[1][0] = {};

        if (wpn->IsZoomEnabled())
        {
            const auto load_zoom_offsets = [&](pcstr prefix, Fvector3& position, Fvector3& rotation)
            {
                string256 full_name;
                position = pSettings->r_fvector3(sect_name, strconcat(full_name, prefix, "zoom_offset"));
                rotation.x = pSettings->r_float(sect_name, strconcat(full_name, prefix, "zoom_rotate_x"));
                rotation.y = pSettings->r_float(sect_name, strconcat(full_name, prefix, "zoom_rotate_y"));
                rotation.z = pSettings->read_if_exists<float>(sect_name, strconcat(full_name, prefix, "zoom_rotate_z"), 0.f);
            };
            load_zoom_offsets("", m_hands_offset[0][1], m_hands_offset[1][1]);
            if (smart_cast<CWeaponMagazinedWGrenade*>(wpn))
            {
                load_zoom_offsets("grenade_", m_hands_offset[0][2], m_hands_offset[1][2]);
                if (wpn->GrenadeLauncherAttachable())
                    load_zoom_offsets("grenade_normal_", m_hands_offset[0][1], m_hands_offset[1][1]);
            }
        }
    }
    else
    {
        m_fire_bone  = BI_NONE;
        m_fire_bone2 = BI_NONE;
        m_shell_bone = BI_NONE;

        m_fire_point_offset  = {};
        m_fire_point2_offset = {};
        m_shell_point_offset = {};
    }

    load_inertion_params(sect_name);
    m_prop_flags.set(e_16x9_mode_now, UICore::is_widescreen());

    return attach_offset;
}

void hud_item_measures::load_inertion_params(const shared_str& sect_name)
{
    //Загрузка параметров инерции --#SM+# Begin--
    m_inertion_params.m_pitch_offset_r = READ_IF_EXISTS(pSettings, r_float, sect_name, "pitch_offset_right", PITCH_OFFSET_R);
    m_inertion_params.m_pitch_offset_n = READ_IF_EXISTS(pSettings, r_float, sect_name, "pitch_offset_up", PITCH_OFFSET_N);
    m_inertion_params.m_pitch_offset_d = READ_IF_EXISTS(pSettings, r_float, sect_name, "pitch_offset_forward", PITCH_OFFSET_D);
    m_inertion_params.m_pitch_low_limit = READ_IF_EXISTS(pSettings, r_float, sect_name, "pitch_offset_up_low_limit", PITCH_LOW_LIMIT);

    m_inertion_params.m_origin_offset = READ_IF_EXISTS(pSettings, r_float, sect_name, "inertion_origin_offset", ORIGIN_OFFSET);
    m_inertion_params.m_origin_offset_aim = READ_IF_EXISTS(pSettings, r_float, sect_name, "inertion_origin_aim_offset", ORIGIN_OFFSET_AIM);
    m_inertion_params.m_tendto_speed = READ_IF_EXISTS(pSettings, r_float, sect_name, "inertion_tendto_speed", TENDTO_SPEED);
    m_inertion_params.m_tendto_speed_aim = READ_IF_EXISTS(pSettings, r_float, sect_name, "inertion_tendto_aim_speed", TENDTO_SPEED_AIM);
    //--#SM+# End--
}

void hud_item_measures::update(Fmatrix& attach_offset)
{
    Fvector ypr = m_item_attach[1];
    ypr.mul(PI / 180.f);
    attach_offset.setHPB(ypr.x, ypr.y, ypr.z);
    attach_offset.translate_over(m_item_attach[0]);
}

namespace
{
// The Quest LR300 mesh reuses an animated channel for a manually tracked
// attachment. Ignore the old clip's local rotation and translation, even on
// repeated skeleton evaluations during a shot. The transient hand override
// in applyWeaponHandle temporarily replaces and restores this callback.
void followLr300HudBody(CBoneInstance* bone)
{
    auto* model = static_cast<IKinematics*>(bone->callback_param());
    const auto& data = model->GetBoneData(model->LL_BoneID("zatvor"));
    bone->mTransform.mul_43(model->LL_GetTransform(data.GetParentID()), data.get_bind_transform());
}

void bindLr300HudPose(IKinematics* model, const shared_str& section, bool attach)
{
    if (!model || section != "wpn_lr300_hud" || !strstr(Core.Params, "-copvr"))
        return;

    const u16 id = model->LL_BoneID("zatvor");
    if (id == BI_NONE || model->GetBoneData(id).GetParentID() == BI_NONE)
        return;

    auto& bone = model->LL_GetBoneInstance(id);
    if (attach && !bone.callback() && !bone.callback_overwrite())
        bone.set_callback(bone.callback_type(), followLr300HudBody, model, TRUE);
    else if (!attach && bone.callback() == followLr300HudBody && bone.callback_param() == model)
        bone.reset_callback();
    else
        return;

    model->CalculateBones_Invalidate();
}
} // namespace

attachable_hud_item::~attachable_hud_item()
{
    bindLr300HudPose(m_model, m_sect_name, false);
    IRenderVisual* v = m_model->dcast_RenderVisual();
    GEnv.Render->model_Delete(v);
}

attachable_hud_item::attachable_hud_item(player_hud* parent, const shared_str& sect_name, IKinematicsAnimated* hands_model)
    : m_parent(parent), m_sect_name(sect_name)
{
    // Visual
    if (pSettings->line_exist(m_sect_name, "item_visual"))
    {
        m_monolithic = false;
        m_visual_name = pSettings->r_string(m_sect_name, "item_visual");
    }
    else if (pSettings->line_exist(m_sect_name, "visual"))
    {
        m_monolithic = true;
        m_visual_name = pSettings->r_string(m_sect_name, "visual");
    }
    R_ASSERT3(!m_visual_name.empty(), "Missing 'item_visual' from weapon hud section.", m_sect_name.c_str());

    m_model = smart_cast<IKinematics*>(GEnv.Render->model_Create(m_visual_name.c_str()));

    m_attach_place_idx = pSettings->read_if_exists<u16>(m_sect_name, "attach_place_idx", 0);

    IKinematicsAnimated* animatedHudItem;
    if (!m_monolithic && hands_model)
        animatedHudItem = hands_model;
    else
        animatedHudItem = smart_cast<IKinematicsAnimated*>(m_model);

    m_hand_motions.load(animatedHudItem, m_sect_name);
    reload_measures();
    bindLr300HudPose(m_model, m_sect_name, true);
}

void attachable_hud_item::reload_measures()
{
    if (m_monolithic)
        m_attach_offset = m_measures.load_monolithic(m_sect_name, m_model, m_parent_hud_item);
    else
        m_attach_offset = m_measures.load(m_sect_name, m_model);
}

u32 attachable_hud_item::anim_play(const shared_str& anm_name_b, BOOL bMixIn, const CMotionDef*& md, u8& rnd_idx)
{
    string256 anim_name_r;
    const bool is_16x9 = UICore::is_widescreen();
    xr_sprintf(anim_name_r, "%s%s", anm_name_b.c_str(), m_attach_place_idx == 1 && is_16x9 ? "_16x9" : "");

    const player_hud_motion* anm = m_hand_motions.find_motion(anim_name_r);
    R_ASSERT2(anm, make_string("model [%s] has no motion alias defined [%s]", m_sect_name.c_str(), anim_name_r).c_str());
    R_ASSERT2(anm->m_animations.size(), make_string("model [%s] has no motion defined in motion_alias [%s]",
                                            m_visual_name.c_str(), anim_name_r)
                                            .c_str());

    const float speed = CalcMotionSpeed(anm->m_base_name, anm->m_anim_speed);
    const bool vrIdle=strstr(Core.Params,"-copvr") && strstr(anm_name_b.c_str(),"idle");

    rnd_idx = (u8)Random.randI(anm->m_animations.size());
    const motion_descr& M = anm->m_animations[rnd_idx];

    IKinematicsAnimated* ka = smart_cast<IKinematicsAnimated*>(m_model);
    const float startFraction=_max(0.f,_min(.98f,m_copvrStartFraction));m_copvrStartFraction=0;
    const u32 ret = m_parent->anim_play(m_attach_place_idx, M.mid, bMixIn, md, vrIdle?0.f:speed, m_monolithic ? ka : nullptr,startFraction);

    if (ka)
    {
        shared_str item_anm_name;
        if (anm->m_base_name != anm->m_additional_name)
            item_anm_name = anm->m_additional_name;
        else
            item_anm_name = M.name;

        MotionID M2 = ka->ID_Cycle_Safe(item_anm_name);
        if (!M2.valid())
            M2 = ka->ID_Cycle_Safe("idle");
        else if (bDebug)
            Msg("playing item animation [%s]", item_anm_name.c_str());

        R_ASSERT3(M2.valid(), "model has no motion [idle] ", m_visual_name.c_str());

        if (!m_monolithic)
        {
            const u16 root_id = m_model->LL_GetBoneRoot();
            CBoneInstance& root_binst = m_model->LL_GetBoneInstance(root_id);
            root_binst.set_callback_overwrite(TRUE);
            root_binst.mTransform.identity();
        }

        const u16 pc = ka->partitions().count();
        for (u16 pid = 0; pid < pc; ++pid)
        {
            CBlend* B = ka->PlayCycle(pid, M2, bMixIn);
            R_ASSERT(B);
            B->speed = vrIdle?0.f:B->speed*speed;
            B->timeCurrent=B->timeTotal*startFraction;
        }

        m_model->CalculateBones_Invalidate();
    }

    R_ASSERT2(m_parent_hud_item, "parent hud item is NULL");
    CPhysicItem& parent_object = m_parent_hud_item->object();
    // R_ASSERT2		(parent_object, "object has no parent actor");
    // IGameObject*		parent_object = static_cast_checked<IGameObject*>(&m_parent_hud_item->object());

    if (!strstr(Core.Params,"-copvr") && IsGameTypeSingle() && parent_object.H_Parent() == Level().CurrentControlEntity())
    {
        CActor* current_actor = static_cast_checked<CActor*>(Level().CurrentControlEntity());
        VERIFY(current_actor);

        string_path ce_path;
        string_path anm_name;
        strconcat(anm_name, "camera_effects" DELIMITER "weapon" DELIMITER, M.name.c_str(), ".anm");
        if (FS.exist(ce_path, "$game_anims$", anm_name))
        {
            CEffectorCam* ec = current_actor->Cameras().GetCamEffector(eCEWeaponAction);
            if (ec)
                current_actor->Cameras().RemoveCamEffector(eCEWeaponAction);

            CAnimatorCamEffector* e = xr_new<CAnimatorCamEffector>();
            e->SetType(eCEWeaponAction);
            e->SetHudAffect(false);
            e->SetCyclic(false);
            e->Start(anm_name);
            current_actor->Cameras().AddCamEffector(e);
        }
    }
    return ret;
}

player_hud::~player_hud()
{
    copvr_game::clearHandRigMetadataCache();
    copvr_game::clearMagazineVisuals();
    copvr_game::clearGrenadeVisuals();
    if (m_model)
    {
        IRenderVisual* v = m_model->dcast_RenderVisual();
        GEnv.Render->model_Delete(v);
    }

    for (auto& [name, item] : m_pool)
    {
        xr_delete(item);
    }
    m_pool.clear();
}

void player_hud::load(const shared_str& player_hud_sect)
{
    if (player_hud_sect == m_sect_name)
        return;

    m_sect_name = player_hud_sect;

    copvr_game::clearHandRigMetadataCache();
    const bool b_reload = m_model != nullptr;
    if (m_model)
    {
        IRenderVisual* v = m_model->dcast_RenderVisual();
        GEnv.Render->model_Delete(v);
    }

    if (!pSettings->section_exist(m_sect_name))
    {
        if (b_reload)
        {
            if (m_attached_items[1])
                m_attached_items[1]->m_parent_hud_item->on_a_hud_attach();

            if (m_attached_items[0])
                m_attached_items[0]->m_parent_hud_item->on_a_hud_attach();
        }

        return;
    }

    const shared_str& model_name = pSettings->r_string(m_sect_name, "visual");
    m_model = smart_cast<IKinematicsAnimated*>(GEnv.Render->model_Create(model_name.c_str()));
    m_copvrBoneVisibility=m_model->dcast_PKinematics()->LL_GetBonesVisible();
    load_ancors();
    if(strstr(Core.Params,"-copvr")) {
        auto k=m_model->dcast_PKinematics();
        Msg("* CoPVR: arm skeleton %s anchors=%u bones=%u",model_name.c_str(),u32(m_ancors.size()),k->LL_BoneCount());
        for(u32 slot=0;slot<m_ancors.size();++slot) {
            auto wrist=copvr_game::wristBone(k,slot==0?1:0,m_ancors[slot]); if(wrist==BI_NONE) continue;
            auto elbow=k->GetBoneData(wrist).GetParentID();
            auto shoulder=elbow==BI_NONE?BI_NONE:k->GetBoneData(elbow).GetParentID();
            Msg("* CoPVR: arm slot=%u wrist=%s elbow=%s shoulder=%s",slot,k->LL_BoneName_dbg(wrist),
                elbow==BI_NONE?"missing":k->LL_BoneName_dbg(elbow),shoulder==BI_NONE?"missing":k->LL_BoneName_dbg(shoulder));
        }
    }
    // Msg("hands visual changed to [%s] [%s] [%s]", model_name.c_str(), b_reload ? "R" : "", m_attached_items[0] ? "Y" : "");

    if (!b_reload)
    {
        m_model->PlayCycle("hand_idle_doun");
    }
    else
    {
        if (m_attached_items[1])
            m_attached_items[1]->m_parent_hud_item->on_a_hud_attach();

        if (m_attached_items[0])
            m_attached_items[0]->m_parent_hud_item->on_a_hud_attach();
    }
    m_model->dcast_PKinematics()->CalculateBones_Invalidate();
    m_model->dcast_PKinematics()->CalculateBones(TRUE);
}

void player_hud::load_ancors()
{
    m_ancors.clear();
    const CInifile::Sect& _sect = pSettings->r_section(m_sect_name);
    for (const auto& [name, bone] : _sect.Data)
    {
        if (0 == strncmp(name.c_str(), "ancor_", sizeof("ancor_") - 1))
        {
            m_ancors.emplace_back(m_model->dcast_PKinematics()->LL_BoneID(bone));
        }
    }
}

bool player_hud::render_item_ui_query() const
{
    bool res = false;
    if (m_attached_items[0])
        res |= m_attached_items[0]->render_item_ui_query();

    if (m_attached_items[1])
        res |= m_attached_items[1]->render_item_ui_query();

    return res;
}

void player_hud::render_item_ui() const
{
    if (m_attached_items[0])
        m_attached_items[0]->render_item_ui();

    if (m_attached_items[1])
        m_attached_items[1]->render_item_ui();
}

void player_hud::render_hud(u32 context_id, IRenderable* root)
{
    if(copvr_game::opticsPass()) return;
    const bool vr=strstr(Core.Params,"-copvr")!=nullptr;
    CopVrControls controls{};
    if(vr)
    {
        if(!copvr_game::sample(controls)||!controls.active||(!controls.hands[0].valid&&!controls.hands[1].valid)) return;
        const auto& pose=copvr_game::hudPoseReady();
        if(pose.owner!=this||!pose.ready) return;
    }
    attachable_hud_item* item0 = m_attached_items[0];
    attachable_hud_item* item1 = m_attached_items[1];

    if (!vr && !item0 && !item1)
        return;

    const bool b_r0 = item0 && item0->need_renderable();
    const bool b_r1 = item1 && item1->need_renderable();

    if (!vr && !b_r0 && !b_r1)
        return;

    if(vr) {
        copvr_game::enforceMagazineVisibility(item0);
        copvr_game::applyInternalWeaponPose(item0);
        copvr_game::applyWeaponHandle(item0);
        // A shot may invalidate the rig after update(). Rebuild its tracked palette
        // immediately before every normal and muzzle-light shadow submission.
        auto actor=smart_cast<CActor*>(Level().CurrentViewEntity());
        copvr_game::grenadeDraw()={};
        if(actor&&m_model) {
            Fmatrix camera;actor->Cameras().camera_Matrix(camera);
            copvr_game::prepareGrenadeDraw(item0,controls,camera);
            m_model->dcast_PKinematics()->CalculateBones_Invalidate();
            m_model->dcast_PKinematics()->CalculateBones(TRUE);
            copvr_game::arms(m_model->dcast_PKinematics(),m_transform,camera,controls,
                m_ancors.size()>0?m_ancors[0]:BI_NONE,m_ancors.size()>1?m_ancors[1]:BI_NONE);
        }
    }
    if (m_model)
        GEnv.Render->add_Visual(context_id, root, m_model->dcast_RenderVisual(), m_transform);

    if(vr) copvr_game::drawGrenadeParts(context_id,root);
    if(vr&&copvr_game::grenadeDraw().bodyVisible)
        item0->m_parent_hud_item->render_hud_mode();
    else if (item0 && (!vr || controls.hands[copvr_game::primaryHand()].valid))
        item0->render(context_id, root);

    if (item1 && (!vr || controls.hands[copvr_game::secondaryHand()].valid))
        item1->render(context_id, root);
    if(vr) {
        auto& extra=copvr_game::extraWeapon();
        if(extra.weapon&&extra.poseValid&&extra.weapon->Visual()) {
#if defined(XR_PLATFORM_ANDROID)
            copvr_temporal_local(Device.dwFrame, extra.weapon->Visual());
#endif
            auto visual=extra.weapon->Visual();
            if(auto skeleton=visual->dcast_PKinematics()) skeleton->CalculateBones(TRUE);
            GEnv.Render->add_Visual(context_id,root,visual,extra.pose);
            extra.weapon->render_hud_mode();
        }
        if(extra.tool&&extra.poseValid&&extra.tool->Visual()) {
#if defined(XR_PLATFORM_ANDROID)
            copvr_temporal_local(Device.dwFrame, extra.tool->Visual());
#endif
            auto visual=extra.tool->Visual();
            if(auto skeleton=visual->dcast_PKinematics()) skeleton->CalculateBones(TRUE);
            GEnv.Render->add_Visual(context_id,root,visual,extra.pose);
        }
        auto actor=smart_cast<CActor*>(Level().CurrentViewEntity());
        if(actor) { Fmatrix camera; actor->Cameras().camera_Matrix(camera); copvr_game::renderBodyEquipment(*actor,camera,context_id,root); }
    }
}

#include "xrCore/Animation/Motion.hpp"

u32 player_hud::motion_length(const shared_str& anim_name, const shared_str& hud_name, const CMotionDef*& md)
{
    const float speed = CalcMotionSpeed(anim_name, 1.0f);
    attachable_hud_item* pi = create_hud_item(hud_name);
    const player_hud_motion* pm = pi->m_hand_motions.find_motion(anim_name);

    if (!pm)
        return 100; // ms TEMPORARY
    R_ASSERT2(pm,
        make_string("hudItem model [%s] has no motion with alias [%s]", hud_name.c_str(), anim_name.c_str()).c_str());
    IKinematicsAnimated* model = pi->m_monolithic ? smart_cast<IKinematicsAnimated*>(pi->m_model) : nullptr;
    return motion_length(pm->m_animations[0].mid, md, speed, model);
}

u32 player_hud::motion_length(const MotionID& M, const CMotionDef*& md, float speed, IKinematicsAnimated* itemModel) const
{
    IKinematicsAnimated* model = itemModel ? itemModel : m_model;
    md = model->LL_GetMotionDef(M);
    VERIFY(md);
    if (md->flags & esmStopAtEnd)
    {
        CMotion* motion = model->LL_GetRootMotion(M);
        return iFloor(0.5f + 1000.f * motion->GetLength() / (md->Dequantize(md->speed) * speed));
    }
    return 0;
}

#if defined(XR_PLATFORM_ANDROID)
#include <SDL_video.h>
#include <SDL_timer.h>
#include "copvr/avatar_preload.hpp"
#include "copvr/hud_materials.hpp"
namespace {
void preloadAvatarDuringLoading()
{
    // The usual render_hud path needs tracked hands and a solved pose.
    // These model resources do not. Load them before GL submission begins.
    static copvr::AvatarPreloadWindow window;
    if (!Device.dwPrecacheFrame)
    {
        window.next(0, Device.dwFrame, false);
        return;
    }
    if (!GEnv.Render || !g_pGameLevel || !pSettings || !SDL_GL_GetCurrentContext())
        return;
    auto* actor = smart_cast<CActor*>(Level().CurrentViewEntity());
    const bool ready = actor && actor->g_Alive() && actor->cNameVisual().size();
    static const bool warmHud = strstr(Core.Params, "-copvr_warm_hud") != nullptr;
    const auto asset = window.next(Device.dwPrecacheFrame, Device.dwFrame, ready,
        warmHud && GEnv.RenderFactory && GEnv.UIRender);
    if (asset == copvr::AvatarAsset::none)
        return;

    using namespace copvr_game;
    const auto start = SDL_GetPerformanceCounter();
    using Hud = copvr::HudMaterials<ui_shader>;
    switch (asset)
    {
    case copvr::AvatarAsset::body:
        loadCustomRig();
        if (strstr(Core.Params, "-copvr_fullbody") || vrRigConfig().bodyVisible)
            fullBodyRig().ensure(*actor);
        break;
    case copvr::AvatarAsset::pda:
        if (pdaRigSettings().visible)
        {
            auto& pda = forearmPdaVisual();
            pda.ensureLoaded();
            if (!pda.visual)
                pda.destroy(); // allow the ordinary on-demand retry
        }
        break;
    case copvr::AvatarAsset::belt:
        vrRigPouchVisuals().ensureLoaded();
        break;
    // One link per loading frame, before the GL worker owns the context.
    // No UI draw, XR layer acquisition, canvas update or fake tracking pose.
    case copvr::AvatarAsset::oled: Hud::oled(); break;
    case copvr::AvatarAsset::zones: Hud::zones(); break;
    case copvr::AvatarAsset::watch: Hud::watch(); break;
    case copvr::AvatarAsset::glass: Hud::glass(); break;
    default: return;
    }
    Msg("* CoPVR avatar preload: frame=%u precache=%u asset=%u ms=%.3f", Device.dwFrame,
        Device.dwPrecacheFrame, unsigned(asset), 1000. * (SDL_GetPerformanceCounter() - start) / SDL_GetPerformanceFrequency());
}
}
#endif

void player_hud::update(const Fmatrix& cam_trans)
{
#if defined(XR_PLATFORM_ANDROID)
    static const bool preload = strstr(Core.Params, "-copvr_preload_avatar") != nullptr;
    if (preload && this == g_player_hud)
        preloadAvatarDuringLoading();
#endif
    const bool vr=strstr(Core.Params,"-copvr")!=nullptr;
    if(vr) { copvr_game::hudPoseReady()={this,false}; copvr_game::nativeWrists()[0].valid=false; copvr_game::nativeWrists()[1].valid=false; }
    if(vr&&m_model) m_model->dcast_PKinematics()->LL_SetBonesVisible(m_copvrBoneVisibility);
    Fmatrix trans = cam_trans;
    if (!vr && psHUD_Flags.test(HUD_LEFT_HANDED))
    {
        // faster than multiplication by flip matrix
        trans.m[0][0] = -trans.m[0][0];
        trans.m[0][1] = -trans.m[0][1];
        trans.m[0][2] = -trans.m[0][2];
        trans.m[0][3] = -trans.m[0][3];
    }

    if(!vr) {
        update_inertion(trans);
        update_additional(trans);
    }

    attachable_hud_item* item0 = m_attached_items[0];
    attachable_hud_item* item1 = m_attached_items[1];

    const bool monolithic = item0 && item0->m_monolithic || item1 && item1->m_monolithic;
    if (!m_model || monolithic)
        m_transform = trans;
    else
    {
        Fvector ypr{};
        if (item0)
            ypr = item0->hands_attach_rot();
        else if (item1)
            ypr = item1->hands_attach_rot();

        ypr.mul(PI / 180.f);
        m_attach_offset.setHPB(ypr.x, ypr.y, ypr.z);

        Fvector tmp{};
        if (item0)
            tmp = item0->hands_attach_pos();
        else if (item1)
            tmp = item1->hands_attach_pos();

        m_attach_offset.translate_over(tmp);
        m_transform.mul(trans, m_attach_offset);

        m_model->UpdateTracks();
        m_model->dcast_PKinematics()->CalculateBones_Invalidate();
        m_model->dcast_PKinematics()->CalculateBones(TRUE);
    }

    if (item0)
        item0->update(true);

    if (item1)
        item1->update(true);

    // Weapon remains aligned with the tracked right aim; arm bones are solved
    // independently below instead of moving the whole rig with the gun.
    copvr_game::nativeHeldHands()[copvr_game::primaryHand()]=item0!=nullptr;
    copvr_game::nativeHeldHands()[copvr_game::secondaryHand()]=item1!=nullptr;
    CopVrControls controls{}; Fmatrix aim; Fvector grip;
    auto nativeWeapon=item0?smart_cast<CWeapon*>(item0->m_parent_hud_item):nullptr;
    const bool isFirearm=nativeWeapon&&nativeWeapon->BaseSlot()!=KNIFE_SLOT&&nativeWeapon->BaseSlot()!=BINOCULAR_SLOT;
    if(vr&&!isFirearm) {
        copvr_game::resetSupportGrip(); copvr_game::gripProfile().valid=false;
    }
    if(vr&&m_model&&!monolithic) copvr_game::configurePalms(m_model->dcast_PKinematics());
    if(vr&&item0&&m_model&&!monolithic) {
        auto weapon=smart_cast<CWeapon*>(item0->m_parent_hud_item);
        auto k=m_model->dcast_PKinematics();
        auto rightBone=copvr_game::wristBone(k,1,BI_NONE),leftBone=copvr_game::wristBone(k,0,BI_NONE);
        if(isFirearm&&weapon&&rightBone!=BI_NONE&&leftBone!=BI_NONE) {
            Fmatrix inverseItem,rightWorld,leftWorld,leftLocal;
            inverseItem.invert(item0->m_item_transform);
            rightWorld.mul_43(m_transform,k->LL_GetTransform(rightBone));
            leftWorld.mul_43(m_transform,k->LL_GetTransform(leftBone));
            Fvector rightLocal,rightPalm=rightWorld.c;
            if(copvr_game::palmSockets()[1].valid) rightWorld.transform_tiny(rightPalm,copvr_game::palmSockets()[1].boneLocal);
            inverseItem.transform_tiny(rightLocal,rightPalm);
            leftLocal.mul_43(inverseItem,leftWorld);
            Fmatrix rightSupport=leftLocal;
            const bool mirrored=copvr_game::oppositeWrist(k,leftLocal,0,1,rightSupport);
            const bool firearm=weapon->BaseSlot()!=KNIFE_SLOT&&weapon->BaseSlot()!=BINOCULAR_SLOT;
            const bool isPistol=copvr_game::usesCloseGrip(weapon);
            float supportLift=0.f;
            if(isPistol) {
                const auto section=weapon->HudSection();
                if(section=="wpn_desert_eagle_hud" || section=="wpn_usp_hud") {
                    const float scale=item0->m_item_transform.j.magnitude();
                    if(scale>1e-4f) supportLift=.018f/scale;
                }
            }
            auto& profile=copvr_game::gripProfile();
            const auto& id=weapon->HudSection();
            const int offhand=copvr_game::secondaryHand();
            auto gl=smart_cast<CWeaponMagazinedWGrenade*>(weapon);
            const bool separate=gl && gl->IsGrenadeLauncherAttached() && id!="wpn_groza_hud";
            const bool mirrorModel=copvr::mirrorWeaponsEnabled();
            if(profile.weapon!=weapon || profile.modelMirrored!=mirrorModel || profile.alternateModule!=separate ||
               (profile.fitted && profile.fittedSide!=offhand))
                copvr_game::resetSupportGrip();
            profile.modelMirrored=mirrorModel;
            copvr_game::configureGrip(weapon,rightLocal,leftLocal,rightSupport,mirrored,item1==nullptr&&firearm&&!copvr_game::extraHeld(),isPistol,supportLift);
            // Explicit wrist attachments share the same object-space palm center.
            // Convert through controller calibration instead of a universal 180-degree flip.
            Fmatrix nativeRight,leftPrimary;
            nativeRight.mul_43(inverseItem,rightWorld);
            if(!copvr_game::supportGrip().active()) {
                profile.fitted=nullptr;
                profile.fittedSide=-1;
                profile.hasAlternate=profile.alternateModule=profile.alternateHeld=false;
                profile.supportShift.set(0,0,0);
                profile.rearSupport=id=="wpn_rpg7_hud";
                if(id=="wpn_pkm_hud") {
                    // The carrying handle exists only on the left of the mesh.
                    Fvector handle=profile.foregrip;
                    profile.alternatePoint.set(0,.01f,.367f);
                    if(copvr::weaponModelSide(offhand,mirrorModel)==1)handle=profile.alternatePoint;
                    else profile.hasAlternate=true;
                    profile.supportShift.sub(handle,profile.foregrip);
                    profile.foregrip=handle;
                } else if(separate) {
                    const auto& hand=copvr_game::handRigMetadata(k).sides[offhand];
                    if(hand.basis.valid) {
                        for(const auto& set:copvr::support_pose::profiles) {
                            if(id!=set.hud)continue;
                            copvr_game::fitSupportWrist(profile,set,hand,offhand);
                            break;
                        }
                    }
                    if(!profile.fitted) {
                        profile.alternatePoint.set(0.f,-.038f,.212f);
                        profile.hasAlternate=profile.alternateModule=true;
                    }
                }
            }
            nativeRight=copvr_game::equipmentPose(weapon->cNameSect().c_str(),"right_grip",nativeRight);
            profile.rightPrimary=nativeRight;
            nativeRight.transform_tiny(profile.right,copvr_game::palmSockets()[1].boneLocal);
            profile.primaryMirrored=copvr_game::oppositeWrist(k,nativeRight,1,0,leftPrimary);
            if(profile.primaryMirrored&&copvr_game::palmSockets()[0].valid) {
                // Reflect the contact POSITION as well as its orientation.
                // Keeping the right palm point put the handle on the back of
                // the left glove and shifted the opposite support hand too.
                leftPrimary=copvr_game::equipmentPose(weapon->cNameSect().c_str(),"left_grip",leftPrimary);
                profile.leftPrimary=leftPrimary;
                const int side=copvr_game::primaryHand();
                auto& attachment=side==0?profile.leftPrimary:profile.rightPrimary;
                if(mirrorModel) {
                    // Reflect the opposite glove's calibration back onto the
                    // physical hand. A reflected right palm alone would place
                    // the grip on the back of that glove.
                    const auto& source=side==0?nativeRight:leftPrimary;
                    copvr_game::oppositeWrist(k,source,1-side,side,attachment);
                }
                attachment.transform_tiny(profile.right,copvr_game::palmSockets()[side].boneLocal);
            } else profile.primaryMirrored=false;
        }
    }
    auto trackedWeapon=isFirearm?nativeWeapon:nullptr;
    const bool trackedItem=item0&&copvr_game::sample(controls)&&
        (trackedWeapon?copvr_game::rightHand(controls,cam_trans,aim,grip,trackedWeapon):
            copvr_game::hand(controls,copvr_game::primaryHand(),cam_trans,aim,grip));
    if(trackedItem)
    {
        auto& wristState=copvr_game::nativeWrists()[copvr_game::primaryHand()];
        if(trackedWeapon&&copvr_game::gripProfile().valid&&copvr_game::gripProfile().weapon==trackedWeapon) {
            Fvector offset; aim.transform_dir(offset,copvr_game::gripProfile().right); aim.c.sub(grip,offset);
            auto& profile=copvr_game::gripProfile();
            item0->m_item_transform=copvr::weaponFrame(aim,profile.modelMirrored);
            const auto& id=trackedWeapon->HudSection();
            const bool longOffset=id=="wpn_groza_hud"||id=="wpn_svu_hud";
            profile.rearMagazine=longOffset||id=="wpn_l85_hud"||id=="wpn_fn2000_hud";
            if(profile.rearMagazine) {
                Fvector center; center.set(0,-.07f,longOffset?-.154f:-.125f);
                item0->m_item_transform.transform_tiny(profile.magazineWorld,center);
            }
            auto& hold=copvr_game::weaponHold();
            if(hold.weapon==trackedWeapon) { hold.world=aim; hold.placed=true; }
            if(hold.weapon==trackedWeapon && hold.detached())
                copvr_game::nativeHeldHands()[copvr_game::primaryHand()]=false;
            else {
                wristState.pose=profile.worldPrimary; wristState.valid=true; wristState.source=1;
            }
        } else if(m_model&&!monolithic) {
            // Tools follow the confirmed free-hand frame. Solve the OBJECT
            // around that wrist, rather than forcing a gun's aim frame onto
            // a knife, binocular or bolt and rotating the wrist with it.
            auto k=m_model->dcast_PKinematics(); const int side=copvr_game::primaryHand();
            const auto source=copvr_game::wristBone(k,1,BI_NONE);
            if(source!=BI_NONE&&copvr_game::palmSockets()[side].valid) {
                Fmatrix inverseItem,authored,attachment;
                inverseItem.invert(item0->m_item_transform);
                authored.mul_43(m_transform,k->LL_GetTransform(source)); attachment.mul_43(inverseItem,authored);
                bool valid=true;
                if(side==0) { Fmatrix opposite; valid=copvr_game::oppositeWrist(k,attachment,1,0,opposite); if(valid) attachment=opposite; }
                if(valid) {
                    const bool mirrorKnife=nativeWeapon&&nativeWeapon->BaseSlot()==KNIFE_SLOT&&copvr::mirrorWeaponsEnabled();
                    const auto palm=copvr_game::trackedPalm(aim,grip,side);
                    Fmatrix wrist; wrist.mul_43(aim,copvr_game::palmSockets()[side].wristFromGrip);
                    Fvector offset; wrist.transform_dir(offset,copvr_game::palmSockets()[side].boneLocal); wrist.c.sub(palm,offset);
                    Fmatrix inverseAttachment,object; inverseAttachment.invert(attachment); object.mul_43(wrist,inverseAttachment);
                    item0->m_item_transform=copvr::weaponFrame(object,mirrorKnife);
                    wristState.pose=wrist; wristState.valid=true; wristState.source=1;
                }
            }
        } else {
            grip=copvr_game::trackedPalm(aim,grip,copvr_game::primaryHand()); aim.c=grip; item0->m_item_transform=aim;
        }
    }
    if(vr&&!monolithic&&copvr_game::sample(controls)) {
        if(item1&&m_model&&m_ancors.size()>1&&copvr_game::hand(controls,copvr_game::secondaryHand(),cam_trans,aim,grip)) {
            const int side=copvr_game::secondaryHand();
            grip=copvr_game::trackedPalm(aim,grip,side);
            Fmatrix inverseItem,anchor,attachment; inverseItem.invert(item1->m_item_transform);
            auto skeleton=m_model->dcast_PKinematics();
            const auto wristBone=copvr_game::wristBone(skeleton,0,m_ancors[1]);
            anchor.mul_43(m_transform,skeleton->LL_GetTransform(wristBone)); attachment.mul_43(inverseItem,anchor);
            bool valid=true;
            if(side==1) { Fmatrix opposite; valid=copvr_game::oppositeWrist(skeleton,attachment,0,1,opposite); if(valid) attachment=opposite; }
            if(valid&&copvr_game::palmSockets()[side].valid) {
                Fvector palm,offset; attachment.transform_tiny(palm,copvr_game::palmSockets()[side].boneLocal);
                aim.transform_dir(offset,palm); aim.c.sub(grip,offset); item1->m_item_transform=aim;
                auto& trackedWrist=copvr_game::nativeWrists()[side];
                trackedWrist.pose.mul_43(aim,attachment); trackedWrist.valid=true; trackedWrist.source=0;
            }
        }
        copvr_game::enforceMagazineVisibility(item0);
        copvr_game::applyInternalWeaponPose(item0);
        copvr_game::applyWeaponHandle(item0);
        copvr_game::rememberProjectileWeaponPose(item0);
        copvr_game::prepareGrenadeDraw(item0,controls,cam_trans);
        if(m_model) copvr_game::hudPoseReady().ready=copvr_game::arms(m_model->dcast_PKinematics(),m_transform,cam_trans,controls,
            m_ancors.size()>0?m_ancors[0]:BI_NONE,m_ancors.size()>1?m_ancors[1]:BI_NONE);
    }
    if(vr&&item0) if(auto knife=smart_cast<CWeaponKnife*>(item0->m_parent_hud_item))
        knife->UpdateVRMelee(item0->m_item_transform,cam_trans,item0->m_model,copvr_game::hudPoseReady().ready);
}

u32 player_hud::anim_play(u16 part, const MotionID& M, BOOL bMixIn, const CMotionDef*& md, float speed, IKinematicsAnimated* itemModel,float startFraction)
{
    if (!itemModel && m_model)
    {
        u16 part_id = u16(-1);
        if (attached_item(0) && attached_item(1))
            part_id = m_model->partitions().part_id((part == 0) ? "right_hand" : "left_hand");

        const u16 pc = m_model->partitions().count();
        for (u16 pid = 0; pid < pc; ++pid)
        {
            if (pid == 0 || pid == part_id || part_id == u16(-1))
            {
                CBlend* B = m_model->PlayCycle(pid, M, bMixIn);
                R_ASSERT(B);
                B->speed *= speed;
                B->timeCurrent=B->timeTotal*startFraction;
            }
        }
        m_model->dcast_PKinematics()->CalculateBones_Invalidate();
    }

    return u32(motion_length(M, md, speed>0.f?speed:1.f, itemModel)*(1.f-startFraction));
}

void player_hud::update_additional(Fmatrix& trans) const
{
    if (m_attached_items[0])
        m_attached_items[0]->update_hud_additional(trans);

    if (m_attached_items[1])
        m_attached_items[1]->update_hud_additional(trans);
}

void player_hud::update_inertion(Fmatrix& trans) const
{
    if (inertion_allowed())
    {
        attachable_hud_item* pMainHud = m_attached_items[0];

        Fmatrix xform;
        Fvector& origin = trans.c;
        xform = trans;

        static Fvector st_last_dir = {0, 0, 0};

        // load params
        hud_item_measures::inertion_params inertion_data;
        if (pMainHud != NULL)
        { // Загружаем параметры инерции из основного худа
            inertion_data.m_pitch_offset_r = pMainHud->m_measures.m_inertion_params.m_pitch_offset_r;
            inertion_data.m_pitch_offset_n = pMainHud->m_measures.m_inertion_params.m_pitch_offset_n;
            inertion_data.m_pitch_offset_d = pMainHud->m_measures.m_inertion_params.m_pitch_offset_d;
            inertion_data.m_pitch_low_limit = pMainHud->m_measures.m_inertion_params.m_pitch_low_limit;
            inertion_data.m_origin_offset = pMainHud->m_measures.m_inertion_params.m_origin_offset;
            inertion_data.m_origin_offset_aim = pMainHud->m_measures.m_inertion_params.m_origin_offset_aim;
            inertion_data.m_tendto_speed = pMainHud->m_measures.m_inertion_params.m_tendto_speed;
            inertion_data.m_tendto_speed_aim = pMainHud->m_measures.m_inertion_params.m_tendto_speed_aim;
        }
        else
        { // Загружаем дефолтные параметры инерции
            inertion_data.m_pitch_offset_r = PITCH_OFFSET_R;
            inertion_data.m_pitch_offset_n = PITCH_OFFSET_N;
            inertion_data.m_pitch_offset_d = PITCH_OFFSET_D;
            inertion_data.m_pitch_low_limit = PITCH_LOW_LIMIT;
            inertion_data.m_origin_offset = ORIGIN_OFFSET;
            inertion_data.m_origin_offset_aim = ORIGIN_OFFSET_AIM;
            inertion_data.m_tendto_speed = TENDTO_SPEED;
            inertion_data.m_tendto_speed_aim = TENDTO_SPEED_AIM;
        }

        // calc difference
        Fvector diff_dir;
        diff_dir.sub(xform.k, st_last_dir);

        // clamp by PI_DIV_2
        Fvector last;
        last.normalize_safe(st_last_dir);
        float dot = last.dotproduct(xform.k);
        if (dot < EPS)
        {
            Fvector v0;
            v0.crossproduct(st_last_dir, xform.k);
            st_last_dir.crossproduct(xform.k, v0);
            diff_dir.sub(xform.k, st_last_dir);
        }

        // tend to forward
        float _tendto_speed, _origin_offset;
        if (pMainHud != NULL && pMainHud->m_parent_hud_item->GetCurrentHudOffsetIdx() > 0)
        { // Худ в режиме "Прицеливание"
            float factor = pMainHud->m_parent_hud_item->GetInertionFactor();
            _tendto_speed = inertion_data.m_tendto_speed_aim - (inertion_data.m_tendto_speed_aim - inertion_data.m_tendto_speed) * factor;
            _origin_offset =
                inertion_data.m_origin_offset_aim - (inertion_data.m_origin_offset_aim - inertion_data.m_origin_offset) * factor;
        }
        else
        { // Худ в режиме "От бедра"
            _tendto_speed = inertion_data.m_tendto_speed;
            _origin_offset = inertion_data.m_origin_offset;
        }

        // Фактор силы инерции
        if (pMainHud != NULL)
        {
            float power_factor = pMainHud->m_parent_hud_item->GetInertionPowerFactor();
            _tendto_speed *= power_factor;
            _origin_offset *= power_factor;
        }

        st_last_dir.mad(diff_dir, _tendto_speed * Device.fTimeDelta);
        origin.mad(diff_dir, _origin_offset);

        // pitch compensation
        float pitch = angle_normalize_signed(xform.k.getP());

        if (pMainHud != NULL)
            pitch *= pMainHud->m_parent_hud_item->GetInertionFactor();

        // Отдаление\приближение
        origin.mad(xform.k, -pitch * inertion_data.m_pitch_offset_d);

        // Сдвиг в противоположную часть экрана
        origin.mad(xform.i, -pitch * inertion_data.m_pitch_offset_r);

        // Подьём\опускание
        clamp(pitch, inertion_data.m_pitch_low_limit, PI);
        origin.mad(xform.j, -pitch * inertion_data.m_pitch_offset_n);
    }
}

attachable_hud_item* player_hud::create_hud_item(const shared_str& sect)
{
    current_player_hud_sect = sect;
    auto& item = m_pool[sect];

    if (!item)
        item = xr_new<attachable_hud_item>(this, sect, m_model);

    return item;
}

bool player_hud::allow_activation(CHudItem* item) const
{
    if (m_attached_items[1])
        return m_attached_items[1]->m_parent_hud_item->CheckCompatibility(item);
    else
        return true;
}

void player_hud::attach_item(CHudItem* item)
{
    if (item->HudSection().empty())
        return; // No hud section – no attach

    attachable_hud_item* pi = create_hud_item(item->HudSection());
    const int item_idx = pi->m_attach_place_idx;

    if (m_attached_items[item_idx] != pi || pi->m_parent_hud_item != item)
    {
        if (m_attached_items[item_idx])
            m_attached_items[item_idx]->m_parent_hud_item->on_b_hud_detach();

        m_attached_items[item_idx] = pi;
        pi->m_parent_hud_item = item;
        pi->reload_measures();

        if (item_idx == 0 && m_attached_items[1])
            m_attached_items[1]->m_parent_hud_item->CheckCompatibility(item);

        item->on_a_hud_attach();
    }
    pi->m_parent_hud_item = item;
}

void player_hud::detach_item_idx(u16 idx)
{
    if (nullptr == attached_item(idx))
        return;

    m_attached_items[idx]->m_parent_hud_item->on_b_hud_detach();

    m_attached_items[idx]->m_parent_hud_item = nullptr;
    m_attached_items[idx] = nullptr;

    if (idx == 1 && attached_item(0))
    {
        u16 part_idR = m_model->partitions().part_id("right_hand");
        u32 bc = m_model->LL_PartBlendsCount(part_idR);
        for (u32 bidx = 0; bidx < bc; ++bidx)
        {
            CBlend* BR = m_model->LL_PartBlend(part_idR, bidx);
            if (!BR)
                continue;

            MotionID M = BR->motionID;

            u16 pc = m_model->partitions().count();
            for (u16 pid = 0; pid < pc; ++pid)
            {
                if (pid != part_idR)
                {
                    CBlend* B = m_model->PlayCycle(pid, M, TRUE); // this can destroy BR calling UpdateTracks !
                    if (BR->blend_state() != CBlend::eFREE_SLOT)
                    {
                        u16 bop = B->bone_or_part;
                        *B = *BR;
                        B->bone_or_part = bop;
                    }
                }
            }
        }
    }
    else if (idx == 0 && attached_item(1))
    {
        OnMovementChanged(mcAnyMove);
    }
}

void player_hud::detach_item(CHudItem* item)
{
    if (nullptr == item->HudItemData())
        return;

    const u16 item_idx = item->HudItemData()->m_attach_place_idx;

    if (m_attached_items[item_idx] == item->HudItemData())
    {
        detach_item_idx(item_idx);
    }
}

void player_hud::calc_transform(u16 attach_slot_idx, const Fmatrix& offset, Fmatrix& result) const
{
    const attachable_hud_item* item = m_attached_items[attach_slot_idx];
    if (item && !item->m_monolithic)
    {
        IKinematics* k = smart_cast<IKinematics*>(m_model);
        const Fmatrix ancor_m = k->LL_GetTransform(m_ancors[attach_slot_idx]);
        result.mul(m_transform, ancor_m);
        result.mulB_43(offset);
    }
    else
    {
        result.mul(m_transform, offset);
        VERIFY(!fis_zero(DET(result)));
    }
}

bool player_hud::inertion_allowed() const
{
    if (const attachable_hud_item* hi = m_attached_items[0])
    {
        return hi->m_parent_hud_item->HudInertionEnabled() && hi->m_parent_hud_item->HudInertionAllowed();
    }
    return true;
}

void player_hud::OnMovementChanged(ACTOR_DEFS::EMoveCommand cmd) const
{
    CHudItem* hudItem0 = m_attached_items[0] ? m_attached_items[0]->m_parent_hud_item : nullptr;
    CHudItem* hudItem1 = m_attached_items[1] ? m_attached_items[1]->m_parent_hud_item : nullptr;

    if (cmd == 0)
    {
        if (hudItem0 && hudItem0->GetState() == CHUDState::eIdle)
            hudItem0->PlayAnimIdle();

        if (hudItem1 && hudItem1->GetState() == CHUDState::eIdle)
            hudItem1->PlayAnimIdle();
    }
    else
    {
        if (hudItem0)
            hudItem0->OnMovementChanged(cmd);

        if (hudItem1)
            hudItem1->OnMovementChanged(cmd);
    }
}

// Called immediately before renderer skinning, including every point-light shadow pass.
#if defined(XR_PLATFORM_WINDOWS)
extern "C" __declspec(dllexport) int copvr_get_tracked_hand_palette(const void* owner,Fmatrix* output,u32 count)
#else
extern "C" int copvr_get_tracked_hand_palette(const void* owner,Fmatrix* output,u32 count)
#endif
{
    const auto& palette=copvr_game::trackedHandPalette();
    if(palette.owner!=owner)return 0;
    if(Device.dwFrame-palette.frame>1)return -1;
    if(!output)return 1;
    if(count!=palette.matrices.size())return -1;
    for(u32 bone=0;bone<count;++bone)output[bone]=palette.matrices[bone];return 1;
}
