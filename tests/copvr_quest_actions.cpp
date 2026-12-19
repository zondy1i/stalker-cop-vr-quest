#include "copvr/death_controls.hpp"
#include "copvr/magazine_pickup.hpp"
#include <cassert>
#include <limits>
#include <initializer_list>

int main()
{
    using namespace copvr;
    for (bool left : {false,true})
    {
        const auto load = left ? COPVR_X : COPVR_A;
        DeathControls d;
        d.canLoad = true;
        assert(d.update(true,load,left)==DeathChoice::None);
        d.update(true,0,left);
        assert(d.update(true,left?COPVR_A:COPVR_X,left)==DeathChoice::None);
        assert(d.update(true,load,left)==DeathChoice::Load);
        assert(d.update(true,load,left)==DeathChoice::None);
        d.update(false,0,left);
        assert(d.update(true,COPVR_B,left)==DeathChoice::None);
        d.update(true,0,left);
        d.canLoad = false;
        assert(d.update(true,load,left)==DeathChoice::None);
        assert(d.update(true,COPVR_B,left)==DeathChoice::Menu);
        assert(d.update(true,COPVR_MENU,left)==DeathChoice::Menu);
    }
    assert(magazinePickRank(.1f,-.1f,false)<magazinePickRank(.14f,.14f,true));
    assert(magazinePickRank(1.5f,1.5f,true)<3.f);
    assert(magazinePickRank(1.51f,1.51f,true)==3.f);
    assert(magazinePickRank(.4f,.4f,false)==3.f);
    assert(magazinePickRank(.4f,.36f,true)==3.f);
    assert(magazinePickRank(NAN,0,true)==3.f);
    MagazineRelease release;
    assert(!release.released(.1f,0));
    assert(!release.released(.7f,30));
    assert(!release.released(.1f,40));
    assert(!release.released(.1f,260));
    assert(!release.released(.1f,310));
    assert(!release.released(std::numeric_limits<float>::quiet_NaN(),325));
    assert(!release.released(.1f,340));
    assert(!release.released(.1f,400));
    assert(release.released(.1f,460));
    assert(!release.released(.8f,480));
    assert(!release.released(.1f,495));
    assert(release.released(.1f,520));
}
