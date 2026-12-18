#include "../consumable_interaction.hpp"
#include "../discarded_prop_lifetime.hpp"
#include "../discarded_prop_damping.hpp"
#include <cassert>
#include <limits>
#include <cstdio>
#include <vector>

using namespace copvr;
struct SaveBuffer {
    std::vector<std::uint8_t> data;
    std::size_t cursor=0;
    std::size_t elapsed() const { return data.size()-cursor; }
    std::size_t tell() const { return cursor; }
    void seek(std::size_t value) { assert(value<=data.size());cursor=value; }
    void w_u8(std::uint8_t v) { data.push_back(v); }
    void w_u32(std::uint32_t v) { for(int i=0;i<4;++i)data.push_back(static_cast<std::uint8_t>(v>>(8*i))); }
    void w_float(float v) { std::uint32_t bits;std::memcpy(&bits,&v,4);w_u32(bits); }
    std::uint8_t r_u8() { assert(elapsed()>=1);return data[cursor++]; }
    std::uint32_t r_u32() { assert(elapsed()>=4);std::uint32_t v=0;for(int i=0;i<4;++i)v|=std::uint32_t(data[cursor++])<<(8*i);return v; }
    float r_float() { auto bits=r_u32();float v;std::memcpy(&v,&bits,4);return v; }
};
int main() {
    FastConsumableState can;can.kind=ConsumableProp::Conserva;
    CanKnifeGesture knife;
    knife.update(can,false,0);
    knife.update(can,true,.05f);assert(can.stage==CanStage::Cut);
    for(int i=0;i<30;++i)knife.update(can,true,.05f+i*.001f);
    assert(can.stage==CanStage::Cut); // first stab, even while lifting, cannot open
    knife.update(can,false,0);knife.update(can,true,.05f);
    knife.update(can,true,.054f);assert(can.stage==CanStage::Cut);
    knife.update(can,true,.057f);assert(can.stage==CanStage::Open);
    FastConsumableState deepCan;deepCan.kind=ConsumableProp::Conserva;CanKnifeGesture deepKnife;
    deepKnife.update(deepCan,false,.1f,true);deepKnife.update(deepCan,true,.04f,false);
    deepKnife.update(deepCan,false,0,false); // tip passes below the lid between frames
    deepKnife.update(deepCan,true,.04f,false);deepKnife.update(deepCan,true,.06f,false);
    assert(deepCan.stage==CanStage::Cut); // same withdrawal still cannot become the second stab

    FastConsumableState bottle;bottle.kind=ConsumableProp::Bottle;
    CapTwistGesture twist;
    twist.update(bottle,0);twist.update(bottle,.4f);twist.update(bottle,.2f);
    assert(std::fabs(bottle.capRadians-.2f)<.00001f); // reverse motion does not accumulate
    for(int i=0;i<8;++i) { twist.update(bottle,.4f);twist.update(bottle,.2f); }
    assert(std::fabs(bottle.capRadians-.2f)<.00001f);
    twist.release();twist.update(bottle,-2.8f);assert(std::fabs(bottle.capRadians-.2f)<.00001f);
    float angle=-2.8f;
    for(int i=0;i<5;++i) { angle+=.3f;twist.update(bottle,angle); }
    const float saved=bottle.capRadians;
    twist.release();angle=2.8f;twist.update(bottle,angle);
    assert(std::fabs(bottle.capRadians-saved)<.00001f); // regrip preserves progress
    for(int i=0;i<20&&bottle.stage!=CanStage::Open;++i) {
        angle+=.3f;if(angle>3.141592654f)angle-=6.283185307f;
        twist.update(bottle,angle);
    }
    assert(bottle.stage==CanStage::Open&&bottle.capRadians==fastCapRadians);

    // Mirrored physical wrist motion must produce the same opening progress,
    // including reverse motion, angle wrap, and a release/regrip at another angle.
    FastConsumableState mirrored[2];CapTwistGesture mirroredTwist[2];
    for(int side=0;side<2;++side)mirrored[side].kind=ConsumableProp::Bottle;
    float inward=2.8f;
    for(int side=0;side<2;++side)mirroredTwist[side].update(mirrored[side],bottleOpeningAngle(bottleOpeningSign(side)*inward,side));
    for(float motion:{.3f,.3f,-.2f,.3f,.3f}) {
        inward+=motion;
        for(int side=0;side<2;++side) {
            float measured=bottleOpeningSign(side)*inward;
            while(measured>3.141592654f)measured-=6.283185307f;
            while(measured<-3.141592654f)measured+=6.283185307f;
            mirroredTwist[side].update(mirrored[side],bottleOpeningAngle(measured,side));
        }
        assert(std::fabs(mirrored[0].capRadians-mirrored[1].capRadians)<.00001f);
    }
    const float prior=mirrored[0].capRadians;inward=-2.6f;
    for(int side=0;side<2;++side) {
        mirroredTwist[side].release();mirroredTwist[side].update(mirrored[side],bottleOpeningAngle(bottleOpeningSign(side)*inward,side));
        assert(std::fabs(mirrored[side].capRadians-prior)<.00001f);
    }
    for(int i=0;i<14;++i) {
        inward+=.3f;
        for(int side=0;side<2;++side)mirroredTwist[side].update(mirrored[side],bottleOpeningAngle(bottleOpeningSign(side)*inward,side));
    }
    assert(mirrored[0].stage==CanStage::Open&&mirrored[1].stage==CanStage::Open);
    assert(bottleOpeningSign(0)*mirrored[0].capRadians<0.f&&bottleOpeningSign(1)*mirrored[1].capRadians>0.f);
    assert(bottleCapHeight(mirrored[0].capRadians)==bottleCapHeight(mirrored[1].capRadians));

    // The opening hand is opposite the owner. Exercise the live gain after
    // angle unwrapping, including a regrip and a rejected tracking jump.
    for(int owner=0;owner<2;owner++) {
        FastConsumableState drink;drink.kind=ConsumableProp::Bottle;
        CapTwistGesture cap;
        float wrist=3.f;
        auto turn=[&](float angle){
            const float wrapped=std::atan2(std::sin(angle),std::cos(angle));
            return cap.update(drink,bottleOpeningAngle(wrapped,owner),owner);
        };
        assert(!turn(wrist)&&!turn(wrist+1.25f)&&drink.capRadians==0.f);
        assert(!turn(wrist));
        const int degrees=owner==1?80:240;
        for(int i=1;i<=degrees;i++) {
            if(i==32){cap.release();wrist=-2.9f;assert(!turn(wrist));}
            wrist+=bottleOpeningSign(owner)*.01745329252f;
            assert(turn(wrist)==(i==degrees));
        }
        assert(drink.stage==CanStage::Open && std::fabs(drink.capRadians-fastCapRadians)<=.0001f);
    }

    FastConsumableState tracking;tracking.kind=ConsumableProp::Bottle;
    CapTwistGesture discontinuity;discontinuity.update(tracking,0);discontinuity.update(tracking,1.2f);
    assert(tracking.capRadians==0); // tracking jump does not unscrew the lid
    discontinuity.update(tracking,-1.7f);assert(tracking.capRadians==0);

    FastConsumableState drink;drink.kind=ConsumableProp::Energy;
    assert(!advanceFastDrink(drink,true,true,.02f));assert(drink.drinkSeconds==0);
    drink.stage=CanStage::Open;
    for(int i=0;i<40;++i)assert(!advanceFastDrink(drink,true,true,.02f));
    const float half=drink.drinkSeconds;
    assert(!advanceFastDrink(drink,false,true,.02f));assert(drink.drinkSeconds==half);
    assert(!advanceFastDrink(drink,true,false,.02f));assert(drink.drinkSeconds==half);
    assert(!advanceFastDrink(drink,true,true,1.f));assert(drink.drinkSeconds==half);
    bool complete=false;for(int i=0;i<41&&!complete;++i)complete=advanceFastDrink(drink,true,true,.02f);
    assert(complete&&drink.drinkSeconds<=fastDrinkSeconds);

    FastConsumableState corrupt;corrupt.capRadians=std::numeric_limits<float>::quiet_NaN();
    corrupt.drinkSeconds=std::numeric_limits<float>::infinity();corrupt.sanitize();
    assert(corrupt.capRadians==0&&corrupt.drinkSeconds==0);
    assert(consumableSection("medkit")==ConsumableProp::None);
    assert(consumableSection("antirad")==ConsumableProp::None);
    assert(consumableSection("conserva")==ConsumableProp::Conserva);
    assert(consumableSection("vodka")==ConsumableProp::Bottle);
    assert(consumableSection("energy_drink")==ConsumableProp::Energy);
    SaveBuffer current;
    FastConsumableState snapshot;snapshot.kind=ConsumableProp::Bottle;snapshot.stage=CanStage::Open;
    snapshot.capRadians=fastCapRadians;snapshot.drinkSeconds=.8f;
    writeConsumableSaveTail(current,snapshot);current.w_u32(0x12345678);
    FastConsumableState loaded;loaded.kind=ConsumableProp::Bottle;
    assert(readConsumableSaveTail(current,loaded));assert(loaded.stage==CanStage::Open&&loaded.drinkSeconds==.8f);
    assert(current.r_u32()==0x12345678); // following fields remain intact
    SaveBuffer legacy;legacy.data.resize(32,0x55);
    FastConsumableState old;old.kind=ConsumableProp::Conserva;
    assert(!readConsumableSaveTail(legacy,old));assert(legacy.tell()==0&&old.stage==CanStage::Closed);
    SaveBuffer shortLegacy;shortLegacy.data.resize(1,1);
    assert(!readConsumableSaveTail(shortLegacy,old)&&shortLegacy.tell()==0);
    SaveBuffer future;future.w_u32(consumableSaveMagic);future.w_u8(2);future.data.resize(32);
    assert(!readConsumableSaveTail(future,old)&&future.tell()==0);
    SaveBuffer medicine;FastConsumableState none;writeConsumableSaveTail(medicine,none);assert(medicine.data.empty());
    const std::uint32_t droppedAt=800;
    const auto bodyUntil=droppedAt+discardedPropLifetimeMs;
    const auto capUntil=droppedAt+discardedCapLifetimeMs;
    assert(!discardedPropExpired(droppedAt,bodyUntil));
    assert(!discardedPropExpired(bodyUntil-1,bodyUntil)&&discardedPropExpired(bodyUntil,bodyUntil));
    assert(!discardedPropExpired(capUntil-1,capUntil)&&discardedPropExpired(capUntil,capUntil));
    const std::uint32_t nearWrap=0xfffff000u;
    const auto wrappedUntil=nearWrap+discardedPropLifetimeMs;
    assert(!discardedPropExpired(nearWrap,wrappedUntil));
    assert(!discardedPropExpired(wrappedUntil-1,wrappedUntil));
    assert(discardedPropExpired(wrappedUntil,wrappedUntil)&&discardedPropExpired(wrappedUntil+50,wrappedUntil));
    assert(std::fabs(bottleCapHeight(fastCapRadians)-bottleCapHeight(0)-.010f)<.00001f);
    float lastHeight=bottleCapHeight(0);
    for(int i=1;i<=240;++i) {
        const float height=bottleCapHeight(fastCapRadians*i/240.f);
        assert(height>lastHeight);lastHeight=height;
    }
    assert(bottleCapHeight(-1.f)==bottleCapHeight(0.f));
    assert(bottleCapHeight(10.f)==bottleCapHeight(fastCapRadians));
    assert(bottleCapSeatBlend(0.f)==0.f&&bottleCapSeatBlend(bottleCapSeatSeconds)==1.f);
    assert(std::fabs(bottleCapSeatBlend(bottleCapSeatSeconds*.5f)-.5f)<.000001f);
    float lastBlend=0.f;
    for(int i=1;i<=180;++i) {
        const float blend=bottleCapSeatBlend(i*.001f);
        assert(blend>=lastBlend&&blend<=1.f);lastBlend=blend;
    }
    constexpr float halfPi=1.570796327f;
    // At 105 degrees the folded lid's free end has crossed the centre.
    // Its horizontal direction must be opposite for the two holding hands.
    const float leftLidX=std::sin(consumableGripYaw(ConsumableProp::Conserva,halfPi,0))*std::cos(105.f*halfPi/90.f);
    const float rightLidX=std::sin(consumableGripYaw(ConsumableProp::Conserva,halfPi,1))*std::cos(105.f*halfPi/90.f);
    assert(leftLidX<0.f&&rightLidX>0.f&&std::fabs(leftLidX+rightLidX)<.000001f);
    for(auto kind:{ConsumableProp::Bottle,ConsumableProp::Energy})
        assert(consumableGripYaw(kind,halfPi,0)==consumableGripYaw(kind,halfPi,1));
    // Reproduce the old torque instability on the energy can's axial inertia.
    // New damping must dissipate spin for light caps/tins and every world step,
    // with the same one-second decay at 50/100/200 Hz.
    const float canInertia=.5f*.035f*.037794f*.037794f;
    assert(std::fabs(1.f-.05f*.01f/canInertia)>1.f);
    for(float step:{.005f,.01f,.02f}) {
        float spin=8.f;
        for(int i=0;i<static_cast<int>(std::round(1.f/step));++i) {
            const float previousSpin=spin;spin/=discardedPropAngularScale(step);
            assert(spin>0.f&&spin<previousSpin);
        }
        assert(std::fabs(spin-8.f*std::exp(-4.f))<.00001f);
    }
    std::puts("PASS: two contacts, regrips, reverse/wrap/tracking, pause/resume drinking, tagged save roundtrip and legacy saves");
    std::puts("PASS: 20-second disposable lifetime, 12-second cap lifetime, exact expiry and clock wraparound, cap thread travel");
    std::puts("PASS: mirrored inward cap twists in both hands, equal progress/regrips/reverse/wrap, mirrored visual angle and equal thread height");
    std::puts("PASS: lightweight spin damping dissipates energy at 50/100/200 Hz; mirrored can lids; continuous 10mm cap rise and seated-cap transition");
}
