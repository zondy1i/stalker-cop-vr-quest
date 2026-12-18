#pragma once

namespace copvr {
enum class AvatarAsset { none, body, pda, belt };
class AvatarPreloadWindow {
    unsigned previous_{}, lastFrame_{}, step_{};
    bool consumed_{};
public:
    // Called only during the level precache countdown. The model owners retain
    // their standard teardown and may still replace the suit on a later frame.
    AvatarAsset next(unsigned remaining,unsigned frame,bool ready) {
        if(!remaining || remaining>previous_ || (consumed_ && frame<lastFrame_)){
            step_=0;
            consumed_=false;
        }
        previous_=remaining;
        if(!remaining||!ready||step_==3||(consumed_&&lastFrame_==frame))return AvatarAsset::none;
        lastFrame_=frame;
        consumed_=true;
        switch(++step_){
        case 1:return AvatarAsset::body;
        case 2:return AvatarAsset::pda;
        default:return AvatarAsset::belt;
        }
    }
};
}
