#pragma once

namespace copvr {
enum class AvatarAsset { none, body, pda, belt, oled, zones, watch, glass };
class AvatarPreloadWindow {
    unsigned previous_{}, lastFrame_{}, step_{};
    bool consumed_{};
public:
    // Called only during the level precache countdown. The model owners retain
    // their standard teardown and may still replace the suit on a later frame.
    AvatarAsset next(unsigned remaining,unsigned frame,bool ready,bool warmHud=false) {
        if(!remaining || remaining>previous_ || (consumed_ && frame<lastFrame_)){
            step_=0;
            consumed_=false;
        }
        previous_=remaining;
        const auto limit=warmHud ? AvatarAsset::glass : AvatarAsset::belt;
        if(!remaining||!ready||step_>=unsigned(limit)||(consumed_&&lastFrame_==frame))return AvatarAsset::none;
        lastFrame_=frame;
        consumed_=true;
        return static_cast<AvatarAsset>(++step_);
    }
};
}
