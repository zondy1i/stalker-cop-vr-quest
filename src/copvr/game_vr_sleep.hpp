#pragma once
#include "xrGame/ui/UIGameTutorial.h"
#include "use_hint.hpp"
extern CUISequencer* g_tutorial;
extern CUISequencer* g_tutorial2;
namespace copvr_game {
inline copvr::hint::Icon activeTutorialIcon() {
    for(auto tutorial:{g_tutorial,g_tutorial2}) {
        if(!tutorial || !tutorial->IsActive()) continue;
        const auto icon=copvr::hint::tutorialIcon(tutorial->GetTutorName());
        if(icon!=copvr::hint::Icon::Hidden) return icon;
    }
    return copvr::hint::Icon::Hidden;
}
inline CUISequencer* sleepTutorial() {
    for(auto tutorial:{g_tutorial,g_tutorial2})
        if(tutorial && tutorial->IsActive() &&
           copvr::hint::tutorialIcon(tutorial->GetTutorName())==copvr::hint::Icon::Sleep) return tutorial;
    return nullptr;
}
}
