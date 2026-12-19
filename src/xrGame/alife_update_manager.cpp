////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_update_manager.h
//	Created 	: 25.12.2002
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife Simulator update manager
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "copvr/game_cpu_profile.hpp"
#include "alife_update_manager.h"
#include "alife_simulator_header.h"
#include "alife_time_manager.h"
#include "alife_graph_registry.h"
#include "alife_schedule_registry.h"
#include "alife_spawn_registry.h"
#include "alife_object_registry.h"
#include "ef_storage.h"
#include "xrServer.h"
#include "Level.h"
#include "xrAICore/Navigation/graph_engine.h"
#include "restriction_space.h"
#include "xrEngine/profiler.h"
#include "mt_config.h"
#include "xrNetServer/NET_Messages.h"

using namespace ALife;

extern string_path g_last_saved_game;

class CSwitchPredicate
{
private:
    CALifeSwitchManager* m_switch_manager;

public:
    IC CSwitchPredicate(CALifeSwitchManager* switch_manager) { m_switch_manager = switch_manager; }
    IC bool operator()(CALifeLevelRegistry::_iterator& i, u64 cycle_count, bool mark) const
    {
        if ((*i).second->m_switch_counter == cycle_count)
            return (false);

        if (mark)
            (*i).second->m_switch_counter = cycle_count;
        return (true);
    }

    IC void operator()(CALifeLevelRegistry::_iterator& i, u64 cycle_count) const
    {
        m_switch_manager->switch_object((*i).second);
    }
};

CALifeUpdateManager::CALifeUpdateManager(IPureServer* server, LPCSTR section)
    : CALifeSimulatorBase(server, section), CALifeSwitchManager(server, section),
      CALifeSurgeManager(server, section), CALifeStorageManager(server, section)
{
    shedule.t_min = pSettings->r_s32(section, "schedule_min");
    shedule.t_max = pSettings->r_s32(section, "schedule_max");
    shedule_register();

    m_max_process_time = pSettings->r_s32(section, "process_time");
    m_update_monster_factor = pSettings->r_float(section, "update_monster_factor");
    m_objects_per_update = pSettings->r_u32(section, "objects_per_update");
    if (strstr(Core.Params, "-copvr"))
    {
        // Spread A-Life online switches (e.g. 30 NPCs at Skadovsk) across frames to avoid VR hitches
        m_objects_per_update = _min(m_objects_per_update, u32(2));
        m_max_process_time = _min(m_max_process_time, s64(200));
    }
    m_changing_level = false;
    m_first_time = true;
    m_vr_slice_mode = strstr(Core.Params, "-copvr") && !strstr(Core.Params, "-copvr_legacy_alife");
    copvr::profileEvent("alife_budget", "mode", m_vr_slice_mode ?
        "mode=sliced_vr units=seconds corrected=1 snapshot=keys scheduled_cadence=unchanged fallback=legacy_full" :
        "mode=legacy units=historical corrected=0 snapshot=none scheduled_cadence=unchanged");
}

CALifeUpdateManager::~CALifeUpdateManager()
{
    if (m_slice_registered)
        Device.seqFrame.Remove(this);
    shedule_unregister();
    Device.remove_from_seq_parallel(fastdelegate::FastDelegate0<>(this, &CALifeUpdateManager::update));
}

void CALifeUpdateManager::destroy()
{
    reset_slice_state();
    CALifeSimulatorBase::destroy();
}

float CALifeUpdateManager::shedule_Scale() const
{
    return (.5f); // (schedule_min + schedule_max)*0.5f
}

void CALifeUpdateManager::update_switch()
{
    // Server SLS_Default can call this public entry point outside our queued
    // update. Do not mix an old iterator pass with an open sliced cycle.
    const bool externalSliceCall = m_vr_slice_mode && !m_slice_updating;
    if (externalSliceCall)
    {
        reset_slice_state();
        graph().level().set_process_time(float(m_process_microseconds) -
            float(m_process_microseconds) * update_monster_factor() / 1000000.f);
    }
    init_ef_storage();

    START_PROFILE("ALife/switch");
    graph().level().update(CSwitchPredicate(this), Device.dwPrecacheFrame > 0);
    STOP_PROFILE
    if (externalSliceCall)
        set_process_time(m_process_microseconds);
}

void CALifeUpdateManager::update_scheduled(bool init_ef)
{
    if (init_ef)
        init_ef_storage();

    START_PROFILE("ALife/scheduled");
    scheduled().update();
    STOP_PROFILE
}

void CALifeUpdateManager::update()
{
    copvr::GameCpuSpan cpuAlife("alife.update_total",Device.dwFrame);
    if (m_vr_slice_mode)
    {
        // A queued task may outlive a precache/mode/level transition in FrameMove.
        if (!initialized() || m_changing_level)
        {
            stop_slice_pump();
            m_slice_due = false;
            return;
        }
        if (!g_mt_config.test(mtALife) || Device.dwPrecacheFrame)
        {
            stop_slice_pump();
            m_slice_full = true;
            if (!m_slice_due)
                return;
        }
        if (Device.Paused())
            return;
        VERIFY(!m_slice_updating);
        if (m_slice_updating)
            return;
        m_slice_updating = true;
        if (m_slice_due)
        {
            if (m_slice_full || !m_slice_primed)
                update_full();
            else
            {
                // Scheduled callbacks retain their old cadence and switch-before-
                // scheduled ordering. Never queue another overdue logical cycle.
                update_sliced_switch(true, true);
                { copvr::GameCpuSpan timing("detail.alife.scheduled",Device.dwFrame,true);update_scheduled(); }
            }
            m_slice_due = false;
            if (g_mt_config.test(mtALife) && !m_changing_level && !Device.dwPrecacheFrame)
                begin_switch_cycle();
        }
        else if (m_slice_primed && !Device.Paused())
            update_sliced_switch(m_slice_budget.deadline());
        m_slice_updating = false;
        return;
    }
    { copvr::GameCpuSpan cpuSwitch("detail.alife.switch",Device.dwFrame,true);update_switch(); }
    { copvr::GameCpuSpan cpuScheduled("detail.alife.scheduled",Device.dwFrame,true);update_scheduled(false); }
}

void CALifeUpdateManager::shedule_Update(u32 dt)
{
    ScheduledBase::shedule_Update(dt);

    if (!initialized())
        return;

    if (m_vr_slice_mode)
    {
        const bool slicing = g_mt_config.test(mtALife) && !Device.dwPrecacheFrame && !m_changing_level;
        if (!slicing)
            stop_slice_pump();
        else if (!m_slice_registered)
        {
            Device.seqFrame.Add(this, REG_PRIORITY_LOW - 1000);
            m_slice_registered = true;
        }
        m_slice_full = !slicing || m_first_time || !m_slice_primed;
        m_slice_due = true;
        if (!m_first_time && g_mt_config.test(mtALife))
            queue_slice_update();
        else
        {
            m_first_time = false;
            m_slice_queued_frame = Device.dwFrame;
            update();
        }
        return;
    }

    if (!m_first_time && g_mt_config.test(mtALife))
    {
        Device.seqParallel.push_back(fastdelegate::FastDelegate0<>(this, &CALifeUpdateManager::update));
        return;
    }

    m_first_time = false;

    START_PROFILE("ALife/update")
    update();
    STOP_PROFILE
}

void CALifeUpdateManager::set_process_time(int microseconds)
{
    m_process_microseconds = microseconds;
    // Keep the historical expression for flat/legacy/!mtALife controlled A/B.
    const float seconds = m_vr_slice_mode && g_mt_config.test(mtALife) ?
        float(copvr::AlifeSliceBudget::switchSeconds(microseconds, update_monster_factor())) :
        float(microseconds) - float(microseconds) * update_monster_factor() / 1000000.f;
    graph().set_process_time(seconds);
}

double CALifeUpdateManager::switch_period_ms() const
{
    // Same interval formula as the existing scheduler (scale is exactly .5).
    const u32 minimum = _max(u32(30), shedule.t_min);
    const u32 maximum = (1000 + shedule.t_max) / 2;
    u32 period = minimum + iFloor(float(maximum - minimum) * .5f);
    clamp(period, u32(_max(minimum, u32(20))), maximum);
    return period;
}

void CALifeUpdateManager::queue_slice_update()
{
    if (m_slice_queued_frame == Device.dwFrame)
        return;
    m_slice_queued_frame = Device.dwFrame;
    Device.seqParallel.push_back(fastdelegate::FastDelegate0<>(this, &CALifeUpdateManager::update));
}

void CALifeUpdateManager::stop_slice_pump()
{
    const bool hadCycle = m_slice_primed;
    if (m_slice_registered)
    {
        Device.seqFrame.Remove(this);
        m_slice_registered = false;
    }
    m_slice_primed = false;
    m_slice_last_completed = 0.;
    if (initialized() && hadCycle)
        graph().level().cancel_slice_cycle();
}

void CALifeUpdateManager::reset_slice_state()
{
    if (!m_vr_slice_mode)
        return;
    stop_slice_pump();
    m_slice_due = false;
    m_slice_full = false;
    m_first_time = true;
    // Keep an already queued delegate unique even if reload is requested twice
    // in the same frame; its initialized/due guards make obsolete work a no-op.
    m_slice_budget = copvr::AlifeSliceBudget();
}

void CALifeUpdateManager::OnFrame()
{
    const bool active = initialized() && !Device.Paused() && Device.b_is_Active &&
        !Device.dwPrecacheFrame && !m_changing_level;
    m_slice_budget.frame(copvr::profileClockMs(), active);
    if (!active)
        return;
    if (!g_mt_config.test(mtALife))
    {
        stop_slice_pump();
        return;
    }
    if (m_slice_due || (m_slice_primed && graph().level().slice_pending()))
        queue_slice_update();
}

void CALifeUpdateManager::update_full()
{
    // First load, precache, level transitions and synchronous fallback retain
    // the historical full pass, regardless of the corrected sliced budget.
    const float oldBudget = float(m_process_microseconds) -
        float(m_process_microseconds) * update_monster_factor() / 1000000.f;
    graph().level().set_process_time(oldBudget);
    const double began = copvr::profileClockMs();
    { copvr::GameCpuSpan timing("detail.alife.switch",Device.dwFrame,true);update_switch(); }
    m_slice_budget.seed(copvr::profileClockMs() - began);
    set_process_time(m_process_microseconds);
    { copvr::GameCpuSpan timing("detail.alife.scheduled",Device.dwFrame,true);update_scheduled(false); }
}

void CALifeUpdateManager::begin_switch_cycle()
{
    ++m_slice_cycle_id;
    m_slice_budget.begin(switch_period_ms());
    m_slice_count = m_slice_callbacks = m_slice_retries = 0;
    m_slice_max_overrun = 0.;
    const double began = copvr::profileClockMs();
    {
        copvr::GameCpuSpan timing("alife.switch_prepare", Device.dwFrame);
        graph().level().begin_slice_cycle();
    }
    m_slice_budget.addWork(copvr::profileClockMs() - began);
    m_slice_primed = true;
}

void CALifeUpdateManager::update_sliced_switch(bool force, bool close_cycle)
{
    auto& registry = graph().level();
    if (!registry.slice_pending() && !close_cycle)
        return;
    const bool forcedWork = force && registry.slice_pending();
    if (close_cycle)
        registry.seal_slice_cycle();
    init_ef_storage();
    const double budgetMs = m_slice_budget.budgetMs(
        copvr::AlifeSliceBudget::switchSeconds(m_process_microseconds, update_monster_factor()) * 1000.,
        registry.slice_remaining(), registry.slice_size());
    const double began = copvr::profileClockMs();
    CALifeLevelRegistry::SliceResult result;
    {
        copvr::GameCpuSpan timing("alife.switch_slice", Device.dwFrame);
        result = registry.update_slice(CSwitchPredicate(this), float(budgetMs / 1000.), force);
    }
    const double elapsed = copvr::profileClockMs() - began;
    if (!force)
        m_slice_max_overrun = _max(m_slice_max_overrun, _max(0., elapsed - budgetMs));
    m_slice_budget.addWork(elapsed);
    ++m_slice_count;
    m_slice_callbacks += result.callbacks;
    m_slice_retries += result.retry_next_cycle;
    if (close_cycle || elapsed > budgetMs + 2.)
    {
        char detail[640];
        xr_sprintf(detail, "frame=%u cycle_id=%llu scheduled_due=%d sealed=%d cycle_complete=%d age_ms=%.3f period_ms=%.3f work_ms=%.3f demand_ms=%.3f "
            "snapshot_and_admissions=%u admissions=%u remaining=%u callbacks=%u deferred_retry=%u slices=%u forced=%d slice_ms=%.3f "
            "budget_ms=%.3f callback_overrun_ms=%.3f completion_period_ms=%.3f backlog_cycles=0",
            Device.dwFrame, static_cast<unsigned long long>(m_slice_cycle_id), int(close_cycle), int(!registry.slice_cycle_open()),
            int(close_cycle && result.complete), m_slice_budget.ageMs(), m_slice_budget.periodMs(),
            m_slice_budget.spentMs(), m_slice_budget.estimatedMs(), u32(registry.slice_size()), u32(registry.slice_admissions()),
            u32(registry.slice_remaining()), m_slice_callbacks, m_slice_retries, m_slice_count,
            int(forcedWork), elapsed, budgetMs, m_slice_max_overrun,
            m_slice_last_completed > 0. ? m_slice_budget.activeMs() - m_slice_last_completed : 0.);
        copvr::profileEvent("alife_budget", close_cycle ? "cycle_complete" : "callback_overrun", detail);
    }
    if (close_cycle)
    {
        m_slice_last_completed = m_slice_budget.activeMs();
        m_slice_budget.completed();
    }
}

void CALifeUpdateManager::objects_per_update(const u32& objects_per_update)
{
    scheduled().objects_per_update(objects_per_update);
}

void CALifeUpdateManager::init_ef_storage() const { ai().ef_storage().alife_evaluation(true); }
namespace copvr_game { void settleMagazinesForSave(); }

bool CALifeUpdateManager::change_level(NET_Packet& net_packet)
{
    if (m_changing_level)
        return (false);

    luabind::functor<void> funct;
    if (GEnv.ScriptEngine->functor("_G.CALifeUpdateManager__on_before_change_level", funct))
        funct(&net_packet);

    //	prepare_objects_for_save		();
    // we couldn't use prepare_objects_for_save since we need
    // get updates from client
    // then change actor server entity
    // then call client net_Save
    // then restore actor server entity
    if (strstr(Core.Params,"-copvr")) copvr_game::settleMagazinesForSave();
    Level().ClientSend();

    m_changing_level = true;
    if (m_vr_slice_mode)
        stop_slice_pump();

    GameGraph::_GRAPH_ID safe_graph_vertex_id = graph().actor()->m_tGraphID;
    u32 safe_level_vertex_id = graph().actor()->m_tNodeID;
    Fvector safe_position = graph().actor()->o_Position;
    Fvector safe_angles = graph().actor()->o_Angle;
    SRotation safe_torso = graph().actor()->o_torso;

    GameGraph::_GRAPH_ID holder_safe_graph_vertex_id = GameGraph::_GRAPH_ID(-1);
    u32 holder_safe_level_vertex_id = u32(-1);
    Fvector holder_safe_position = Fvector().set(flt_max, flt_max, flt_max);
    Fvector holder_safe_angles = Fvector().set(flt_max, flt_max, flt_max);
    CSE_ALifeObject* holder = 0;

    net_packet.r(&graph().actor()->m_tGraphID, sizeof(graph().actor()->m_tGraphID));
    net_packet.r(&graph().actor()->m_tNodeID, sizeof(graph().actor()->m_tNodeID));
    net_packet.r_vec3(graph().actor()->o_Position);
    net_packet.r_vec3(graph().actor()->o_Angle);

    Level().ClientSave();

    graph().actor()->o_torso.yaw = graph().actor()->o_Angle.y;
    graph().actor()->o_torso.pitch = graph().actor()->o_Angle.x;
    graph().actor()->o_torso.roll = 0.f;

    if (graph().actor()->m_holderID != 0xffff)
    {
        holder = objects().object(graph().actor()->m_holderID);

        holder_safe_graph_vertex_id = holder->m_tGraphID;
        holder_safe_level_vertex_id = holder->m_tNodeID;
        holder_safe_position = holder->o_Position;
        holder_safe_angles = holder->o_Angle;

        holder->m_tGraphID = graph().actor()->m_tGraphID;
        holder->m_tNodeID = graph().actor()->m_tNodeID;
        holder->o_Position = graph().actor()->o_Position;
        holder->o_Angle = graph().actor()->o_Angle;
    }

    string256 autoave_name;
    strconcat(sizeof(autoave_name), autoave_name, Core.UserName, " - ", "autosave");
    LPCSTR temp0 = strchr(m_server_command_line->c_str(), '/');
    VERIFY(temp0);
    string256 temp;
    *m_server_command_line = strconcat(sizeof(temp), temp, autoave_name, temp0);

    save(autoave_name);

    graph().actor()->m_tGraphID = safe_graph_vertex_id;
    graph().actor()->m_tNodeID = safe_level_vertex_id;
    graph().actor()->o_Position = safe_position;
    graph().actor()->o_Angle = safe_angles;
    graph().actor()->o_torso = safe_torso;

    if (graph().actor()->m_holderID != 0xffff)
    {
        VERIFY(holder);
        holder->m_tGraphID = holder_safe_graph_vertex_id;
        holder->m_tNodeID = holder_safe_level_vertex_id;
        holder->o_Position = holder_safe_position;
        holder->o_Angle = holder_safe_angles;
    }

    return (true);
}

#include "xrEngine/IGame_Persistent.h"
void CALifeUpdateManager::new_game(LPCSTR save_name)
{
    reset_slice_state();
    g_pGamePersistent->LoadTitle("st_creating_new_game");
    Msg("* Creating new game...");

    unload();
    reload(m_section);
    spawns().load(save_name);
    graph().on_load();
    server().PerformIDgen(0x0000);
    time_manager().init(m_section);
    VERIFY(can_register_objects());

    can_register_objects(false);
    spawn_new_objects();
    can_register_objects(true);

    CALifeObjectRegistry::OBJECT_REGISTRY::iterator I = objects().objects().begin();
    CALifeObjectRegistry::OBJECT_REGISTRY::iterator E = objects().objects().end();
    for (; I != E; ++I)
        (*I).second->on_register();

#ifdef DEBUG
    save(save_name);
#endif // #ifdef DEBUG

    Msg("* New game is successfully created!");
}

void CALifeUpdateManager::load(LPCSTR game_name, bool no_assert, bool new_only)
{
    reset_slice_state();
    m_changing_level = false;
    g_pGamePersistent->LoadTitle("st_loading_alife_simulator");

#ifdef DEBUG
    Memory.mem_compact();
    u32 memory_usage = Memory.mem_usage();
#endif

    xr_strcpy(g_last_saved_game, game_name);

    if (new_only || !CALifeStorageManager::load(game_name))
    {
        R_ASSERT3(new_only || (no_assert && xr_strlen(game_name)), "Cannot find the specified saved game ", game_name);
        new_game(game_name);
    }

    if (g_pGameLevel)
        Level().OnAlifeSimulatorLoaded();

#ifdef DEBUG
    Msg("* Loading alife simulator is successfully completed (%7.3f Mb)",
        float(Memory.mem_usage() - memory_usage) / 1048576.0);
#endif
    g_pGamePersistent->LoadTitle("st_server_connecting", true, g_pGameLevel->name());
}

void CALifeUpdateManager::reload(LPCSTR section)
{
    reset_slice_state();
    CALifeSimulatorBase::reload(section);
    set_process_time((int)m_max_process_time);
    objects_per_update(m_objects_per_update);
}

bool CALifeUpdateManager::load_game(LPCSTR game_name, bool no_assert)
{
    {
        string_path temp, file_name;
        strconcat(sizeof(temp), temp, game_name, SAVE_EXTENSION);
        FS.update_path(file_name, "$game_saves$", temp);
        if (!FS.exist(file_name))
        {
            strconcat(sizeof(temp), temp, game_name, SAVE_EXTENSION_LEGACY);
            FS.update_path(file_name, "$game_saves$", temp);
            if (!FS.exist(file_name))
            {
                R_ASSERT3(no_assert, "There is no saved game ", game_name);
                return (false);
            }
        }
    }

    string512 S, S1;
    xr_strcpy(S, m_server_command_line->c_str());
    pstr temp = strchr(S, '/');
    R_ASSERT2(temp, "Invalid server options!");
    strconcat(sizeof(S1), S1, game_name, temp);
    *m_server_command_line = S1;
    return (true);
}

void CALifeUpdateManager::set_switch_online(ALife::_OBJECT_ID id, bool value)
{
    CSE_ALifeDynamicObject* object = objects().object(id);
    VERIFY(object);
    object->can_switch_online(value);
}

void CALifeUpdateManager::set_switch_offline(ALife::_OBJECT_ID id, bool value)
{
    CSE_ALifeDynamicObject* object = objects().object(id);
    VERIFY(object);
    object->can_switch_offline(value);
}

void CALifeUpdateManager::set_interactive(ALife::_OBJECT_ID id, bool value)
{
    CSE_ALifeDynamicObject* object = objects().object(id);
    VERIFY(object);
    object->interactive(value);
}

void CALifeUpdateManager::jump_to_level(LPCSTR level_name) const
{
    const CGameGraph::SLevel& level = ai().game_graph().header().level(level_name);
    GameGraph::_GRAPH_ID dest = GameGraph::_GRAPH_ID(-1);
    GraphEngineSpace::CGameLevelParams evaluator(level.id());
    bool failed = !ai().graph_engine().search(
        ai().game_graph(), graph().actor()->m_tGraphID, GameGraph::_GRAPH_ID(-1), 0, evaluator);
    if (failed)
    {
#ifndef MASTER_GOLD
        Msg("! Cannot build path via game graph from the current level to the level %s!", level_name);
#endif // #ifndef MASTER_GOLD
        float min_dist = flt_max;
        Fvector current = ai().game_graph().vertex(graph().actor()->m_tGraphID)->game_point();
        GameGraph::_GRAPH_ID n = ai().game_graph().header().vertex_count();
        for (GameGraph::_GRAPH_ID i = 0; i < n; ++i)
            if (ai().game_graph().vertex(i)->level_id() == level.id())
            {
                float distance = ai().game_graph().vertex(i)->game_point().distance_to_sqr(current);
                if (distance < min_dist)
                {
                    min_dist = distance;
                    dest = i;
                }
            }
        if (!ai().game_graph().vertex(dest))
        {
            Msg("! There is no game vertices on the level %s, cannot jump to the specified level", level_name);
            return;
        }
    }
    else
        dest = (GameGraph::_GRAPH_ID)evaluator.selected_vertex_id();
    NET_Packet net_packet;
    net_packet.w_begin(M_CHANGE_LEVEL);
    net_packet.w(&dest, sizeof(dest));

    u32 vertex_id = ai().game_graph().vertex(dest)->level_vertex_id();
    net_packet.w(&vertex_id, sizeof(vertex_id));

    Fvector level_point = ai().game_graph().vertex(dest)->level_point();
    net_packet.w(&level_point, sizeof(level_point));
    net_packet.w_vec3(Fvector().set(0.f, 0.f, 0.f));
    Level().Send(net_packet, net_flags(TRUE));
}

void CALifeUpdateManager::teleport_object(
    ALife::_OBJECT_ID id, GameGraph::_GRAPH_ID game_vertex_id, u32 level_vertex_id, const Fvector& position)
{
    CSE_ALifeDynamicObject* object = objects().object(id, true);
    if (!object)
    {
        Msg("! cannot teleport entity with id %d", id);
        return;
    }

#ifdef DEBUG
    if (psAI_Flags.test(aiALife))
    {
        Msg("[LSS] teleporting object [%s][%s][%d] from level [%s], position [%f][%f][%f] to level [%s], position "
            "[%f][%f][%f]",
            object->name_replace(), object->s_name.c_str(), object->ID,
            ai().game_graph().header().level(ai().game_graph().vertex(object->m_tGraphID)->level_id()).name().c_str(),
            VPUSH(ai().game_graph().vertex(object->m_tGraphID)->level_point()),
            ai().game_graph().header().level(ai().game_graph().vertex(game_vertex_id)->level_id()).name().c_str(),
            VPUSH(ai().game_graph().vertex(game_vertex_id)->level_point()));
    }
#endif

    if (object->m_bOnline)
        switch_offline(object);
    graph().change(object, object->m_tGraphID, game_vertex_id);
    object->m_tNodeID = level_vertex_id;
    object->o_Position = position;
    CSE_ALifeMonsterAbstract* monster_abstract = smart_cast<CSE_ALifeMonsterAbstract*>(object);
    if (monster_abstract)
        monster_abstract->m_tNextGraphID = object->m_tGraphID;
}

void CALifeUpdateManager::add_restriction(
    ALife::_OBJECT_ID id, ALife::_OBJECT_ID restriction_id, const RestrictionSpace::ERestrictorTypes& restriction_type)
{
    CSE_ALifeDynamicObject* object = objects().object(id, true);
    if (!object)
    {
        Msg("! cannot add restriction with id %d to the entity with id %d, because there is no creature with the "
            "specified "
            "id",
            restriction_id, id);
        return;
    }

    CSE_ALifeDynamicObject* object_restrictor = objects().object(restriction_id, true);
    if (!object_restrictor)
    {
        Msg("! cannot add restriction with id %d to the entity with id %d, because there is no space restrictor with "
            "the "
            "specified id",
            restriction_id, id);
        return;
    }

    CSE_ALifeCreatureAbstract* creature = smart_cast<CSE_ALifeCreatureAbstract*>(object);
    if (!creature)
    {
        Msg("! cannot add restriction with id %d to the entity with id %d, because there is an object with the "
            "specified "
            "id, but it is not a creature",
            restriction_id, id);
        return;
    }

    CSE_ALifeSpaceRestrictor* restrictor = smart_cast<CSE_ALifeSpaceRestrictor*>(object_restrictor);
    if (!restrictor)
    {
        Msg("! cannot add restriction with id %d to the entity with id %d, because there is an object with the "
            "specified "
            "id, but it is not a space restrictor",
            restriction_id, id);
        return;
    }

    switch (restriction_type)
    {
    case RestrictionSpace::eRestrictorTypeOut: {
#ifdef DEBUG
        if (std::find(creature->m_dynamic_out_restrictions.begin(), creature->m_dynamic_out_restrictions.end(),
                restriction_id) != creature->m_dynamic_out_restrictions.end())
        {
            Msg("! cannot add out-restriction with id %d, name %s to the entity with id %d, name %s, because it is "
                "already "
                "added",
                restriction_id, restrictor->name_replace(), id, creature->name_replace());
            return;
        }
#endif

        creature->m_dynamic_out_restrictions.push_back(restriction_id);

        break;
    }
    case RestrictionSpace::eRestrictorTypeIn: {
#ifdef DEBUG
        if (std::find(creature->m_dynamic_in_restrictions.begin(), creature->m_dynamic_in_restrictions.end(),
                restriction_id) != creature->m_dynamic_in_restrictions.end())
        {
            xrDebug::LogStackTrace("cannot add in-restriction stack trace");
            Msg("! cannot add in-restriction with id %d, name %s to the entity with id %d, name %s, because it is "
                "already "
                "added",
                restriction_id, restrictor->name_replace(), id, creature->name_replace());
            Msg("! Please report this log file to Lain");
            return;
        }
#endif

        creature->m_dynamic_in_restrictions.push_back(restriction_id);

        break;
    }
    default:
    {
        Msg("! Invalid restriction type!");
        return;
    }
    }
}

void CALifeUpdateManager::remove_restriction(
    ALife::_OBJECT_ID id, ALife::_OBJECT_ID restriction_id, const RestrictionSpace::ERestrictorTypes& restriction_type)
{
    CSE_ALifeDynamicObject* object = objects().object(id, true);
    if (!object)
    {
        Msg("! cannot remove restriction with id %d to the entity with id %d, because there is no creature with the "
            "specified id",
            restriction_id, id);
        return;
    }

    CSE_ALifeDynamicObject* object_restrictor = objects().object(restriction_id, true);
    if (!object_restrictor)
    {
        Msg("! cannot remove restriction with id %d to the entity with id %d, because there is no space restrictor "
            "with "
            "the specified id",
            restriction_id, id);
        return;
    }

    CSE_ALifeCreatureAbstract* creature = smart_cast<CSE_ALifeCreatureAbstract*>(object);
    if (!creature)
    {
        Msg("! cannot remove restriction with id %d to the entity with id %d, because there is an object with the "
            "specified id, but it is not a creature",
            restriction_id, id);
        return;
    }

    CSE_ALifeSpaceRestrictor* restrictor = smart_cast<CSE_ALifeSpaceRestrictor*>(object_restrictor);
    if (!restrictor)
    {
        Msg("! cannot remove restriction with id %d to the entity with id %d, because there is an object with the "
            "specified id, but it is not a space restrictor",
            restriction_id, id);
        return;
    }

    switch (restriction_type)
    {
    case RestrictionSpace::eRestrictorTypeOut:
    {
        xr_vector<ALife::_OBJECT_ID>::iterator I = std::find(
            creature->m_dynamic_out_restrictions.begin(), creature->m_dynamic_out_restrictions.end(), restriction_id);
        if (I == creature->m_dynamic_out_restrictions.end())
        {
            Msg("~ cannot remove restriction with id [%d][%s] to the entity with id [%d][%s], because it is not added",
                restriction_id, object_restrictor->name_replace(), id, object->name_replace());
            return;
        }

        creature->m_dynamic_out_restrictions.erase(I);

        break;
    }
    case RestrictionSpace::eRestrictorTypeIn:
    {
        xr_vector<ALife::_OBJECT_ID>::iterator I = std::find(
            creature->m_dynamic_in_restrictions.begin(), creature->m_dynamic_in_restrictions.end(), restriction_id);
        if (I == creature->m_dynamic_in_restrictions.end())
        {
            Msg("~ cannot remove restriction with id [%d][%s] to the entity with id [%d][%s], because it is not added",
                restriction_id, object_restrictor->name_replace(), id, object->name_replace());
            return;
        }

        creature->m_dynamic_in_restrictions.erase(I);

        break;
    }
    default:
    {
        Msg("! Invalid restriction type!");
        return;
    }
    }
}

void CALifeUpdateManager::remove_all_restrictions(
    ALife::_OBJECT_ID id, const RestrictionSpace::ERestrictorTypes& restriction_type)
{
    CSE_ALifeDynamicObject* object = objects().object(id, true);
    if (!object)
    {
        Msg("! cannot remove restrictions to the entity with id %d, because there is no creature with the specified id",
            id);
        return;
    }

    CSE_ALifeCreatureAbstract* creature = smart_cast<CSE_ALifeCreatureAbstract*>(object);
    if (!creature)
    {
        Msg("! cannot remove restriction to the entity with id %d, because there is an object with the specified id, "
            "but "
            "it is not a creature",
            id);
        return;
    }

    switch (restriction_type)
    {
    case RestrictionSpace::eRestrictorTypeOut:
    {
        creature->m_dynamic_out_restrictions.clear();
        break;
    }
    case RestrictionSpace::eRestrictorTypeIn:
    {
        creature->m_dynamic_in_restrictions.clear();
        break;
    }
    default: NODEFAULT;
    }
}
