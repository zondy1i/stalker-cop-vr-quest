#pragma once
#include "vr_profile.hpp"
#include "benchmark_environment_clock.hpp"
#include "benchmark_frame_eligibility.hpp"
#include "xrEngine/Environment.h"
#include "xrGame/Actor.h"
#include "xrGame/Level.h"
#include "xrGame/GamePersistent.h"
#include "xrGame/UIGameCustom.h"
#include "xrUICore/Static/UIStatic.h"
#include <cmath>
#include <cctype>
#include <string>
#include "xrCore/LocatorAPI.h"

namespace copvr_game {
// Session-only measurement scenario. No save/load, ALife clock, graphics,
// physics or AI settings are changed. Ordinary launches do not instantiate it.
inline bool benchmarkRequested() {
    static const bool enabled=[] {
        const char* at=Core.Params;
        constexpr char flag[]="-copvr_benchmark";
        while((at=std::strstr(at,flag))) {
            const char after=at[sizeof(flag)-1];
            if((at==Core.Params||std::isspace(static_cast<unsigned char>(at[-1])))&&
               (!after||std::isspace(static_cast<unsigned char>(after))))return true;
            ++at;
        }
        return false;
    }();
    return enabled;
}
inline bool benchmarkStorageIsolated() {
    FS_Path* appData=nullptr;
    if(!FS.get_path("$app_data_root$",&appData)||!appData||!appData->m_Path)return false;
    const auto normalize=[](const char* path) {
        std::string result=path?path:"";
        for(auto& letter:result) {
            if(letter=='\\')letter='/';
            letter=static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
        }
        if(result.empty()||result.back()!='/')result+='/';
        return result;
    };
    const auto userRoot=normalize(appData->m_Path);
    const auto profileRoot=normalize(std::getenv("COPVR_PROFILE_DIR"));
    if(userRoot.find("/_copvr_benchmarks/")==std::string::npos||
       userRoot.find("/../")!=std::string::npos||profileRoot.find("/../")!=std::string::npos)return false;
    return profileRoot.compare(0,userRoot.size(),userRoot)==0;
}

struct VrBenchmarkScenario {
    enum class Phase { Waiting, Warmup, Normal, Night, Rain, Done };
    static constexpr double warmupSeconds=20.0, sampleSeconds=60.0;
    CActor* owner=nullptr;
    CLevel* level=nullptr;
    Phase phase=Phase::Waiting;
    bool wasAllowed=false, waitingWfx=false, snapshot=false, restorePending=false, effectivePending=false;
    bool storageChecked=false;
    double previousClockMs=0.0, elapsed=0.0;
    u32 stageFrame=0;
    u64 originalTime=0, selectedTime=0;
    float originalFactor=1.f;
    shared_str originalCycle, dryCycle, rainCycle, selectedCycle;
    float rainClock=12.f*3600.f;

    static const char* name(Phase value) {
        switch(value) {
        case Phase::Waiting:return "waiting";
        case Phase::Warmup:return "warmup";
        case Phase::Normal:return "normal";
        case Phase::Night:return "night";
        case Phase::Rain:return "rain";
        default:return "done";
        }
    }
    void event(const char* type,const char* reason="") const {
        string1024 detail;
        xr_sprintf(detail,"frame=%u stage=%s active_seconds=%.3f owner=%u reason=%s",Device.dwFrame,
            name(phase),elapsed,owner?owner->ID():u16(-1),reason);
        copvr::profileEvent("benchmark_status",type,detail);
        if(!std::strcmp(type,"stage_begin"))copvr::profileEvent("benchmark",name(phase),detail);
        else if(!std::strcmp(type,"complete"))copvr::profileEvent("benchmark","done",detail);
        else if(!std::strcmp(type,"cancelled"))copvr::profileEvent("benchmark","cancel",detail);
    }
    static void hint(const char* text) {
        if(auto ui=CurrentGameUI()) {
            // Reuse a shipped static/template; no XML/config/asset changes.
            auto message=ui->AddCustomStatic("item_used",true,15.f);
            if(!message)return;
            message->m_endTime=Device.fTimeGlobal+15.f;
            auto window=message->wnd();window->SetTextComplexMode(true);
            window->SetWndPos(Fvector2().set(100.f,570.f));
            window->SetWndSize(Fvector2().set(820.f,90.f));window->SetText(text);window->Show(true);
        }
    }
    static bool usable(const CEnvironment::EnvVec& descriptors) {
        return descriptors.size()>=2;
    }
    static float rainAt(const CEnvironment::EnvVec& descriptors,float clock) {
        const CEnvDescriptor *before=nullptr,*after=nullptr,*first=nullptr,*last=nullptr;
        for(const auto item:descriptors) {
            if(!item||!std::isfinite(item->exec_time)||!std::isfinite(item->rain_density))continue;
            if(!first||item->exec_time<first->exec_time)first=item;
            if(!last||item->exec_time>last->exec_time)last=item;
            if(item->exec_time<=clock&&(!before||item->exec_time>before->exec_time))before=item;
            if(item->exec_time>=clock&&(!after||item->exec_time<after->exec_time))after=item;
        }
        if(!first||!last)return 0.f;
        if(!before)before=last;
        if(!after)after=first;
        float duration=after->exec_time-before->exec_time;
        if(duration<0.f)duration+=DAY_LENGTH;
        float offset=clock-before->exec_time;if(offset<0.f)offset+=DAY_LENGTH;
        const float weight=duration>.0001f?_max(0.f,_min(1.f,offset/duration)):0.f;
        return before->rain_density+(after->rain_density-before->rain_density)*weight;
    }
    void choosePresets(CEnvironment& environment) {
        dryCycle=nullptr;rainCycle=nullptr;
        float driest=flt_max,wettest=.01f,closestNoon=flt_max;
        const auto current=environment.WeatherCycles.find(environment.CurrentCycleName);
        if(current!=environment.WeatherCycles.end()&&usable(current->second)) {
            dryCycle=current->first;driest=rainAt(current->second,12.f*3600.f);
        }
        for(const auto& entry:environment.WeatherCycles) {
            if(!usable(entry.second))continue;
            const float noonRain=rainAt(entry.second,12.f*3600.f);
            if(noonRain<driest) { driest=noonRain;dryCycle=entry.first; }
            for(const auto descriptor:entry.second) {
                if(!descriptor||!std::isfinite(descriptor->rain_density)||!std::isfinite(descriptor->exec_time))continue;
                const float distance=std::fabs(descriptor->exec_time-12.f*3600.f);
                if(descriptor->rain_density>wettest||
                   (rainCycle.size()&&descriptor->rain_density==wettest&&distance<closestNoon)) {
                    wettest=descriptor->rain_density;closestNoon=distance;
                    rainCycle=entry.first;rainClock=descriptor->exec_time;
                    if(rainClock>=DAY_LENGTH)rainClock-=DAY_LENGTH;
                }
            }
        }
    }
    bool sameLevel() const { return g_pGameLevel&&g_pGamePersistent&&g_pGameLevel==level; }
    void describeEnvironment(const char* type) const {
        if(!sameLevel())return;
        auto& environment=g_pGamePersistent->Environment();
        string1024 detail;
        xr_sprintf(detail,"frame=%u stage=%s cycle=%s weather=%s environment_seconds=%.3f factor=%.3f rain_density=%.4f wfx=%d",
            Device.dwFrame,name(phase),environment.CurrentCycleName.c_str(),environment.CurrentWeatherName.c_str(),
            environment.GetGameTime(),environment.fTimeFactor,environment.CurrentEnv.rain_density,int(environment.bWFX));
        copvr::profileEvent("benchmark_status",type,detail);
    }
    void restore(const char* reason,bool unloading=false) {
        if(!snapshot)return;
        if(!sameLevel()||!Level().game) {
            benchmarkEnvironmentClock().clear(level);
            event("restore_unavailable",reason);snapshot=restorePending=false;return;
        }
        auto& environment=g_pGamePersistent->Environment();
        if(environment.bWFX) {
            // Never invalidate a story effect. Let it continue at the saved
            // visual time rate; restore the old clock/cycle after it ends.
            if(!restorePending)benchmarkEnvironmentClock().set(level,environment.GetGameTime(),originalFactor,Device.fTimeGlobal);
            environment.SetGameTime(environment.GetGameTime(),originalFactor);
            if(unloading) {
                event("restore_deferred_until_level_disposal","story_wfx_preserved; original environment clock belongs to disposed level");
                benchmarkEnvironmentClock().clear(level);snapshot=restorePending=false;
            } else if(!restorePending) {
                restorePending=true;event("restore_deferred","story_wfx_active; original time factor restored");
            }
            return;
        }
        benchmarkEnvironmentClock().clear(level);
        // The true simulation/environment source clock kept progressing
        // naturally throughout the test; reconnect rendering to that source.
        environment.SetGameTime(Level().GetEnvironmentGameDayTimeSec(),Level().GetEnvironmentTimeFactor());
        if(originalCycle.size()&&environment.WeatherCycles.find(originalCycle)!=environment.WeatherCycles.end())
            environment.SetWeather(originalCycle,true);
        snapshot=restorePending=false;
        describeEnvironment("environment_restored");event("restored",reason);
    }
    void cancel(const char* reason,bool unloading=false) {
        if(phase!=Phase::Waiting&&phase!=Phase::Done)event("stage_cancelled",reason);
        if(phase!=Phase::Done) { event("cancelled",reason);phase=Phase::Done; }
        wasAllowed=false;effectivePending=false;restore(reason,unloading);
        if(!unloading)hint("BENCHMARK CANCELLED\nConditions restored when safe; restart the app for another run.");
    }
    void applyConditions() {
        if(!sameLevel()||!selectedCycle.size())return;
        auto& environment=g_pGamePersistent->Environment();
        const float clock=float(selectedTime%86400000ull)/1000.f;
        benchmarkEnvironmentClock().set(level,clock,0.f,Device.fTimeGlobal);
        environment.SetGameTime(clock,0.f);
        environment.SetWeather(selectedCycle,true);
        stageFrame=Device.dwFrame;effectivePending=true;
    }
    bool begin(Phase next) {
        auto& environment=g_pGamePersistent->Environment();
        if(next==Phase::Normal) {
            choosePresets(environment);
            if(!dryCycle.size()) { cancel("no_usable_loaded_weather_cycle");return false; }
            originalTime=Level().GetEnvironmentGameTime();originalFactor=Level().GetEnvironmentTimeFactor();
            originalCycle=environment.CurrentCycleName;snapshot=true;
            describeEnvironment("environment_snapshot");
        }
        phase=next;elapsed=0.0;
        if(next==Phase::Warmup) {
            event("stage_begin","duration_seconds=20; continuous focused gameplay required");
            hint("BENCHMARK WARMUP: 20 s\nStay in one spot; turn slowly and inspect hands/weapon. Menus restart warmup.");
            return true;
        }
        if(next==Phase::Rain&&!rainCycle.size()) {
            event("stage_skipped","no_loaded_weather_descriptor_has_rain_density_above_0.01");
            finish("rain_preset_unavailable");return false;
        }
        selectedCycle=next==Phase::Rain?rainCycle:dryCycle;
        const float clock=next==Phase::Night?2.f*3600.f:(next==Phase::Rain?rainClock:12.f*3600.f);
        selectedTime=originalTime-originalTime%86400000ull+u64(clock*1000.f);
        applyConditions();
        string1024 detail;
        const auto preset=environment.WeatherCycles.find(selectedCycle);
        const float expectedRain=preset==environment.WeatherCycles.end()?0.f:rainAt(preset->second,clock);
        xr_sprintf(detail,"duration_seconds=60; cycle=%s selected_environment_seconds=%.3f selected_rain_density=%.4f; simulation_clock_unchanged",
            selectedCycle.c_str(),clock,expectedRain);event("stage_begin",detail);
        string1024 text;
        xr_sprintf(text,"BENCHMARK %s: 60 s  (rain %.2f, %s)\nStay in the same spot; turn slowly and inspect hands/weapon.",
            next==Phase::Normal?"NORMAL":(next==Phase::Night?"NIGHT":"RAIN"),expectedRain,selectedCycle.c_str());hint(text);
        return true;
    }
    void finish(const char* reason) {
        phase=Phase::Done;wasAllowed=false;effectivePending=false;
        restore(reason);event("complete",reason);
        hint("BENCHMARK DONE: conditions restored\nLogging continues. Restart app in another scene/save for a second run.");
    }
    void update(CActor& actor,bool allowed) {
        if(owner&&owner!=&actor)return;
        if(!owner) { owner=&actor;level=&Level(); }
        if(!storageChecked) {
            storageChecked=true;
            if(!benchmarkStorageIsolated()) {
                cancel("refused_nonisolated_app_data_or_profile_directory");return;
            }
            event("storage_guard_pass","isolated_app_data_and_profile_directory");
        }
        if(restorePending)restore("story_wfx_finished");
        if(phase==Phase::Done)return;
        const double now=copvr::profileClockMs();
        const double delta=previousClockMs>0.0?(now-previousClockMs)/1000.0:0.0;previousClockMs=now;
        if(!sameLevel()||!actor.g_Alive()) { cancel("actor_or_level_unavailable");return; }
        auto& environment=g_pGamePersistent->Environment();
        if(environment.bWFX) {
            if(snapshot) { cancel("story_weather_effect_started");return; }
            if(!waitingWfx) {
                event("waiting","story_weather_effect_active");waitingWfx=true;
                hint("BENCHMARK WAITING: story weather effect\nFinish the event; warmup starts automatically afterwards.");
            }
            elapsed=0.0;wasAllowed=false;return;
        }
        waitingWfx=false;
        if(!allowed) {
            if(wasAllowed)event("paused","menu_pause_loading_or_unfocused_headset");
            if(phase==Phase::Warmup)elapsed=0.0;
            wasAllowed=false;return;
        }
        if(!wasAllowed) {
            wasAllowed=true;
            if(phase==Phase::Waiting)begin(Phase::Warmup);
            else event("resumed","focused_gameplay");
            return;
        }
        // UpdateCL is not called while the app is suspended. Do not count the
        // missing wall-clock interval on resume. The raw profiler still records
        // the full long frame/gap; this only controls scenario stage durations.
        if(delta>1.0||delta<0.0) {
            if(phase==Phase::Warmup)elapsed=0.0;
            event("clock_gap","interval_not_added_to_stage_timer; raw_frame_measurements_preserved");return;
        }
        if(snapshot) {
            if(environment.CurrentCycleName!=selectedCycle||environment.fTimeFactor!=0.f||
               std::fabs(environment.GetGameTime()-float(selectedTime%86400000ull)/1000.f)>.01f) {
                applyConditions();event("conditions_reapplied","non_story_weather_or_visual_clock_changed");
            }
            if(effectivePending&&Device.dwFrame-stageFrame>=2) {
                describeEnvironment("conditions_effective");effectivePending=false;
            }
        }
        elapsed+=delta;
        const double duration=phase==Phase::Warmup?warmupSeconds:sampleSeconds;
        if(elapsed<duration)return;
        event("stage_end","active_interval_complete");
        if(phase==Phase::Warmup)begin(Phase::Normal);
        else if(phase==Phase::Normal)begin(Phase::Night);
        else if(phase==Phase::Night)begin(Phase::Rain);
        else finish("all_available_stages_complete");
    }
};
inline VrBenchmarkScenario& vrBenchmarkScenario() { static VrBenchmarkScenario value;return value; }
inline BenchmarkFrameEligibility<CActor>& benchmarkFrameEligibility() {
    static BenchmarkFrameEligibility<CActor> value;return value;
}
inline void publishVrBenchmark(CActor& actor,bool eligible) {
    if(benchmarkRequested())benchmarkFrameEligibility().publish(actor,Device.dwFrame,eligible);
}
inline void tickVrBenchmarkFrame(bool focused,bool rendering,bool gameplay) {
    if(!benchmarkRequested())return;
    auto& scenario=vrBenchmarkScenario();
    const auto sample=benchmarkFrameEligibility().consume(Device.dwFrame,focused,rendering,gameplay);
    if(sample.actor)scenario.update(*sample.actor,sample.allowed);
    else if(scenario.owner)scenario.update(*scenario.owner,false);
}
inline void stopVrBenchmark(CActor& actor) {
    if(!benchmarkRequested())return;
    // The actor can disappear after publishing but before its first render tick,
    // before the scenario has an owner. Never retain that pending raw pointer.
    benchmarkFrameEligibility().clear(actor);
    auto& scenario=vrBenchmarkScenario();
    if(scenario.owner==&actor) { scenario.cancel("actor_unload",true);scenario.owner=nullptr;scenario.level=nullptr; }
}
}
