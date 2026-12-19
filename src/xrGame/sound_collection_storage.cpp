////////////////////////////////////////////////////////////////////////////
//	Module 		: sound_collection_storage.cpp
//	Created 	: 13.10.2005
//  Modified 	: 13.10.2005
//	Author		: Dmitriy Iassenev
//	Description : sound collection storage
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "sound_collection_storage.h"
#include "copvr/spawn_profile.hpp"
#include "Common/object_broker.h"

CSoundCollectionStorage* g_sound_collection_storage = 0;

class collection_predicate
{
private:
    typedef CSoundCollectionStorage::CSoundCollectionParams CSoundCollectionParams;
    typedef CSoundCollectionStorage::SOUND_COLLECTION_PAIR SOUND_COLLECTION_PAIR;

private:
    const CSoundCollectionParams* m_params;

public:
    IC collection_predicate(const CSoundCollectionParams& params) { m_params = &params; }
    IC bool operator()(const SOUND_COLLECTION_PAIR& pair) const { return (*m_params == pair.first); }
};

CSoundCollectionStorage::~CSoundCollectionStorage() { delete_data(m_objects); }
const CSoundCollectionStorage::SOUND_COLLECTION_PAIR& CSoundCollectionStorage::object(
    const CSoundCollectionParams& params)
{
#if defined(__ANDROID__)
    static const bool indexed=strstr(Core.Params,"-copvr_voice_lookup") ||
        (std::getenv("COPVR_PROFILE_DIR") && strstr(Core.Params,"-copvr_npc_audio_index"));
    if(indexed){
        const auto slot=m_lookup.find(m_objects,params);
        if(slot==m_objects.size())
            return m_objects.emplace_back(params,xr_new<CSoundCollection>(params));
        if(m_objects[slot].first==params)
            return m_objects[slot];
        // An unexpected key mismatch must never select another voice.
    }
#endif
    OBJECTS::const_iterator I = std::find_if(m_objects.begin(), m_objects.end(), collection_predicate(params));
    if (I != m_objects.end())
        return (*I);
    return m_objects.emplace_back(params, xr_new<CSoundCollection>(params));
}


// Resource preparation only: no game objects, bindings, sound IDs or emitters.
#include "copvr/npc_sound_warmup.hpp"
#include "Level.h"
#include "Actor.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "xrServerEntities/specific_character.h"
#include "xrAICore/Navigation/game_graph.h"
#include "xrAICore/Navigation/level_graph.h"
#include "xrScriptEngine/script_engine.hpp"
#if defined(__ANDROID__)
#include "copvr/npc_script_warmup.hpp"
#endif
#include <set>
#include <tuple>
#include <vector>
#include <string>
#include <cmath>

namespace copvr {
namespace {
struct WarmSoundKey {
    std::string clip,voice;
    u32 count,type;
};
struct WarmVoice { std::string voice,community; };
struct NativeWarmKey { const char* field;u32 count;ESoundTypes type; };
// Exact resource keys used by CAI_Stalker::LoadSounds; optional fields are skipped.
constexpr NativeWarmKey nativeWarmKeys[]={
    {"sound_death",100,SOUND_TYPE_MONSTER_DYING},
    {"sound_anomaly_death",100,SOUND_TYPE_MONSTER_DYING},
    {"sound_hit",100,SOUND_TYPE_MONSTER_INJURING},
    {"sound_friendly_fire",100,SOUND_TYPE_MONSTER_INJURING},
    {"sound_panic_human",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_panic_monster",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_grenade_alarm",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_friendly_grenade_alarm",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_tolls",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_wounded",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_alarm",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_attack_no_allies",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_attack_allies_single_enemy",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_attack_allies_several_enemies",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_backup",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_detour",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_search1_no_allies",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_search1_with_allies",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_enemy_lost_no_allies",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_enemy_lost_with_allies",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_humming",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_need_backup",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_running_in_danger",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_kill_wounded",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_enemy_critically_wounded",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_enemy_killed_or_wounded",100,SOUND_TYPE_MONSTER_TALKING},
    {"sound_throw_grenade",100,SOUND_TYPE_MONSTER_TALKING}
};
struct SoundWarmupState {
#if defined(__ANDROID__)
    npc_script::Progress scripts;
#endif
    const CLevel* level=nullptr;
    bool planned=false,done=false;
    std::vector<WarmSoundKey> queue;
    std::set<std::tuple<std::string,std::string,u32,u32>> keys;
    size_t cursor=0,slots=0,profiles=0;
    double started=0.,work=0.,maxAtomic=0.;
    size_t heapBefore=0;
};
SoundWarmupState& warmState() { static SoundWarmupState state;return state; }
bool warmRequested() {
#if defined(XR_PLATFORM_ANDROID)
    return strstr(Core.Params,"-copvr")&&!strstr(Core.Params,"-copvr_no_npc_sound_warmup")&&
        IsGameTypeSingle()&&Engine.Sound.IsSoundEnabled();
#else
    return false;
#endif
}
void finishWarmup(const char* reason) {
    auto& s=warmState();
    Msg("* CoPVR NPC sound warmup: %s frame=%u profiles=%u keys=%u warmed=%u touched_slots=%u work_ms=%.3f max_atomic_ms=%.3f heap_delta=%lld",
        reason,Device.dwFrame,unsigned(s.profiles),unsigned(s.queue.size()),unsigned(s.cursor),unsigned(s.slots),s.work,s.maxAtomic,
        static_cast<long long>(Memory.mem_usage())-static_cast<long long>(s.heapBefore));
    char detail[512];
    xr_sprintf(detail,"frame=%u precache=%u profiles=%u keys=%u warmed=%u touched_slots=%u work_ms=%.3f max_atomic_ms=%.3f",
        Device.dwFrame,Device.dwPrecacheFrame,unsigned(s.profiles),unsigned(s.queue.size()),unsigned(s.cursor),unsigned(s.slots),s.work,s.maxAtomic);
    profileEvent("npc_sound_warmup",reason,detail);
#if defined(__ANDROID__)
    if (s.scripts.cursor)
        Msg("* CoPVR NPC scripts: examined=%u prepared=%u bytes=%u", s.scripts.cursor,
            s.scripts.ready, unsigned(s.scripts.bytes));
#endif
    s.done=true;s.queue.clear();s.keys.clear();
}
int collectWarmKey(lua_State* L) {
    auto& s=*static_cast<SoundWarmupState*>(lua_touserdata(L,lua_upvalueindex(1)));
    if(s.queue.size()>=2048)return 0;
    const char* clip=lua_tostring(L,1);const char* voice=lua_tostring(L,2);
    const lua_Number count=lua_tonumber(L,3),type=lua_tonumber(L,4);
    if(!clip||!voice||!*clip||!std::isfinite(count)||!std::isfinite(type)||
        count<1||count>128||type<0||type>4294967295.0)return 0;
    if(count!=u32(count)||type!=u32(type))return 0;
    if(strlen(clip)+strlen(voice)>220||_GetItemCount(clip)>8)return 0;
    const auto key=std::make_tuple(std::string(clip),std::string(voice),u32(count),u32(type));
    if(s.keys.insert(key).second)s.queue.push_back({clip,voice,u32(count),u32(type)});
    return 0;
}
// Pure table reads. In particular this NEVER calls init_npc or changes its IDs/storage.
constexpr const char warmPlanLua[]=R"LUA(
local collect,profiles=...
local module=rawget(_G,"sound_theme")
local themes=module and rawget(module,"theme")
if type(themes)~="table" or next(themes)==nil then return false end
for _,p in ipairs(profiles) do
    for _,v in pairs(themes) do
        if v.class_id=="npc_sound" and v.init_npc and v.avail_communities[p.community]~=nil then
            local voice=v.prefix==false and "characters_voice\\" or p.voice
            collect(v.path,voice,module.nstl,snd_type.talk)
        end
    end
end
return true
)LUA";
bool buildWarmup(CLevel& level) {
    auto& s=warmState();
    CActor* actor=Actor();
    if(!actor||!ai().get_alife()||!ai().get_level_graph())return false;
    ResourceProfileSpan planSpan("sound.warmup.plan","nearby_assigned_voices",Device.dwFrame);
    struct Candidate { float distance;u16 id;CSE_ALifeHumanStalker* human; };
    std::vector<Candidate> candidates;
    const float radius=_min(250.f,ai().alife().switch_distance()+32.f);
    for(const auto& item:ai().alife().objects().objects()) {
        auto* h=smart_cast<CSE_ALifeHumanStalker*>(item.second);
        if(!h||!h->g_Alive()||!h->m_SpecificCharacter.size()||h->m_community_index==NO_COMMUNITY_INDEX)continue;
        if(!ai().game_graph().valid_vertex_id(h->m_tGraphID)||
            ai().game_graph().vertex(h->m_tGraphID)->level_id()!=ai().level_graph().level_id())continue;
        const float distance=h->o_Position.distance_to_sqr(actor->Position());
        if(distance<=radius*radius)candidates.push_back({distance,h->ID,h});
    }
    std::sort(candidates.begin(),candidates.end(),[](const Candidate& a,const Candidate& b){
        return a.distance!=b.distance?a.distance<b.distance:a.id<b.id;
    });
    std::vector<WarmVoice> voices;
    std::set<std::pair<std::string,std::string>> seen;
    std::set<std::pair<std::string,std::string>> nativeSections;
    size_t examined=0;
    for(const auto& c:candidates) {
        if(++examined>64)break;
        const ITEM_DATA* item=CSpecificCharacter::GetById(c.human->m_SpecificCharacter,true);
        if(!item||!item->_xml)continue;
        const auto node=item->_xml->NavigateToNode(item->_xml->GetRoot(),"specific_character",item->pos_in_file);
        if(!node)continue;
        // Explicit XML roots leave the shared XML cursor and character caches untouched.
        const char* voice=item->_xml->Read(node,"snd_config",0,"");
        const char* community=c.human->CommunityName();
        if(!voice||!*voice||!community||!*community)continue;
        const std::pair<std::string,std::string> signature(voice,community);
        if(seen.find(signature)==seen.end()) {
            if(voices.size()>=8)continue;
            seen.insert(signature);voices.push_back({voice,community});
        }
        nativeSections.emplace(c.human->s_name.c_str(),voice);
    }
    if(voices.empty()) { finishWarmup("no_nearby_assigned_voices");return true; }
    lua_State* L=GEnv.ScriptEngine->lua();const int top=lua_gettop(L);
    if(luaL_loadbuffer(L,warmPlanLua,sizeof(warmPlanLua)-1,"@copvr_sound_warmup")) {
        Msg("! CoPVR NPC sound warmup: plan syntax failed");lua_settop(L,top);finishWarmup("plan_error");return true;
    }
    lua_pushlightuserdata(L,&s);lua_pushcclosure(L,collectWarmKey,1);
    lua_createtable(L,int(voices.size()),0);
    for(size_t i=0;i<voices.size();++i) {
        lua_createtable(L,0,2);lua_pushstring(L,voices[i].voice.c_str());lua_setfield(L,-2,"voice");
        lua_pushstring(L,voices[i].community.c_str());lua_setfield(L,-2,"community");lua_rawseti(L,-2,int(i+1));
    }
    if(lua_pcall(L,2,1,0)) {
        Msg("! CoPVR NPC sound warmup: plan failed: %s",lua_tostring(L,-1));lua_settop(L,top);finishWarmup("plan_error");return true;
    }
    const bool ready=lua_toboolean(L,-1)!=0;lua_settop(L,top);
    if(!ready)return false;
    for(const auto& sectionVoice:nativeSections) {
        for(const auto& native:nativeWarmKeys) {
            if(s.queue.size()>=2048)break;
            if(!pSettings->line_exist(sectionVoice.first.c_str(),native.field))continue;
            const char* clip=pSettings->r_string(sectionVoice.first.c_str(),native.field);
            if(!clip||!*clip||strlen(clip)+sectionVoice.second.size()>220||_GetItemCount(clip)>8)continue;
            const auto key=std::make_tuple(std::string(clip),sectionVoice.second,native.count,u32(native.type));
            if(s.keys.insert(key).second)s.queue.push_back({clip,sectionVoice.second,native.count,u32(native.type)});
        }
    }
    s.profiles=voices.size();s.planned=true;
    Msg("* CoPVR NPC sound warmup: planned profiles=%u keys=%u radius=%.1f",unsigned(s.profiles),unsigned(s.queue.size()),radius);
    return true;
}
}
void resetNpcSoundWarmup() { warmState()=SoundWarmupState{}; }
void tickNpcSoundWarmup(CLevel& level) {
    auto& s=warmState();if(s.done||!warmRequested())return;
    if(Device.dwPrecacheFrame<3||!load_screen_renderer.IsActive())return;
    if(!s.level) { s.level=&level;s.started=profileClockMs();s.heapBefore=Memory.mem_usage(); }
    if(s.level!=&level) { finishWarmup("level_changed");return; }
    if(profileClockMs()-s.started>10000.) { finishWarmup("timeout");return; }
    if(!s.planned&&!buildWarmup(level)) {
        Device.dwPrecacheFrame=_max(Device.dwPrecacheFrame,4u);return;
    }
    if(s.done)return;
    const double tickStart=profileClockMs();
    ResourceProfileSpan tickSpan("sound.warmup.tick","loading_only",Device.dwFrame);
#if defined(__ANDROID__)
    static const bool warmScripts = std::strstr(Core.Params, "-copvr_voice_lookup") != nullptr;
    if (warmScripts && s.scripts.cursor < npc_script::count && GEnv.ScriptEngine)
    {
        npc_script::prepareNext(GEnv.ScriptEngine->lua(), s.scripts);
        if (profileClockMs() - tickStart >= 3. && s.cursor < s.queue.size())
        {
            Device.dwPrecacheFrame = _max(Device.dwPrecacheFrame, 4u);
            return;
        }
    }
#endif
    while(s.cursor<s.queue.size()) {
        const auto& key=s.queue[s.cursor];
        CSoundCollectionStorage::CSoundCollectionParams params;
        params.m_sound_prefix=key.clip.c_str();params.m_sound_player_prefix=key.voice.c_str();
        params.m_max_count=key.count;params.m_type=ESoundTypes(key.type);
        const double start=profileClockMs();
        const auto& collection=sound_collection_storage().object(params);
        const double duration=profileClockMs()-start;
        s.work+=duration;s.maxAtomic=_max(s.maxAtomic,duration);++s.cursor;
        s.slots+=collection.second->m_sounds.size();
        if(s.slots>=8192||s.work>=2000.) { finishWarmup("bounded_limit");return; }
        if(profileClockMs()-tickStart>=3.)break;
    }
    if(s.cursor==s.queue.size())finishWarmup("complete");
    else Device.dwPrecacheFrame=_max(Device.dwPrecacheFrame,4u);
}
}
