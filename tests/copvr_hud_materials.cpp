#include "copvr/avatar_preload.hpp"
#include "copvr/hud_materials.hpp"
#include <cassert>
#include <string>

struct Shader {
    int creates=0;
    bool ready=false;
    std::string name,tex;
    Shader* operator->(){return this;}
    bool inited(){return ready;}
    void create(const char* n,const char* t){ name=n;tex=t;ready=true;++creates; }
};
int main(){
    using namespace copvr;
    using H=HudMaterials<Shader>;
    AvatarPreloadWindow w;
    for(unsigned n=0;n<100;n++){
        const unsigned delay=n%60;
        const bool warm=(n%2)!=0;
        unsigned loaded=0;
        for(unsigned i=0;i<60;i++){
            const unsigned f=100*n+i;
            auto next=w.next(60-i,f,i>=delay,warm);
            if(i<delay || loaded==(warm?7u:3u))assert(next==AvatarAsset::none);
            else {++loaded;assert(unsigned(next)==loaded);}
            assert(w.next(60-i,f,i>=delay,warm)==AvatarAsset::none);
        }
        assert(w.next(0,n*100+61,true,warm)==AvatarAsset::none);
    }
    assert(w.next(1,100,true,true)==AvatarAsset::body);
    assert(w.next(30,101,true,true)==AvatarAsset::body);
    assert(w.next(29,1,true,true)==AvatarAsset::body);
    assert(H::oled().name=="copvr_wrist" && H::oled().tex=="$user$copvr_watch_oled");
    assert(H::zones().name=="copvr_zones" && H::zones().tex=="$null");
    assert(H::watch().name=="copvr_watch" && H::glass().name=="copvr_watch_ui");
    assert(H::pda().tex=="$user$copvr_wrist1" && &H::pda()!=&H::oled());
    for(unsigned i=0;i<1000;i++)
        for(auto* s:{&H::pda(),&H::watch(),&H::zones(),&H::glass(),&H::oled()})assert(s->creates==1);
    H::zones().ready=false;
    assert(H::zones().creates==2 && H::oled().creates==1);
}
