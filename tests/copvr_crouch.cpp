#include "copvr/crouch.hpp"
#include "copvr/navigation_gate.hpp"
#include "copvr/physical_posture.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>

int main()
{
    copvr::NavigationGate gate;
    CopVrNavigation input{};
    gate.update(true, input);
    for (float sign : {-1.f,1.f}) {
        input.moveY=.9f;
        input.moveX=.3f*sign;
        auto stick=gate.update(true,input);
        assert(stick.forwardRun() && stick.x==0 && stick.y==.9f);
        input.moveX=.53f*sign;
        stick=gate.update(true,input);
        assert(stick.forwardRun() && stick.x==input.moveX);
        input.moveY=.25f;
        input.moveX=.91f*sign;
        stick=gate.update(true,input);
        assert(!stick.forwardRun() && stick.x==input.moveX && stick.y==0);
        input.moveY=-.95f;
        assert(!gate.update(true,input).forwardRun());
    }
    input.moveX=input.moveY=0;
    assert(copvr::movementFraction(.85f,true)==1.f && copvr::movementFraction(1.2f,true)==1.f);
    assert(copvr::movementFraction(.5f,false)==.5f && copvr::movementFraction(0.f,true)==0.f);
    input.buttons = COPVR_RSTICK;
    assert(gate.update(true, input).pressed == COPVR_RSTICK);
    for (int i = 0; i < 90; ++i)
        assert(!gate.update(true, input).pressed);
    assert(!gate.update(false, input).pressed);
    assert(!gate.update(true, input).pressed);
    input.buttons = 0;
    assert(!gate.update(true, input).pressed);
    input.buttons = COPVR_RSTICK;
    assert(gate.update(true, input).pressed == COPVR_RSTICK);

    copvr::PhysicalPostureGate physical;
    assert(physical.update(true, -.4f));
    assert(physical.update(true, -.2f));
    assert(!physical.update(true, -.1f));

    const auto check = [](float camera, float delta, float expected) {
        float eye = copvr::crouchCameraBase(1.70f, camera, delta, 0.f, 1.f) + delta;
        assert(std::fabs(eye - expected) < .00001f);
    };
    check(1.70f, -.4f, 1.30f);
    check(1.05f, 0.f, 1.05f);
    check(1.05f, -.4f, 1.05f);
    check(1.05f, -.8f, .90f);
    check(1.05f, .05f, 1.10f);
    for (int cm = 105; cm <= 170; ++cm)
    {
        const float camera = cm / 100.f;
        check(camera, -.4f, std::min(camera, 1.30f));
        check(camera, 0.f, camera);
    }
    const auto near = [](float a, float b) { assert(std::fabs(a-b)<.00001f); };
    near(copvr::crouchEyeTarget(1.65f, 1.38f), 1.15f);
    near(copvr::crouchEyeTarget(1.65f, 1.104f), 1.104f);
    near(copvr::crouchEyeTarget(1.656f, 1.38f), 1.156f); // seated
    near(copvr::crouchEyeTarget(1.20f, 1.38f), .816f);
    near(copvr::crouchEyeTarget(1.40f, 1.38f), .952f);
    near(copvr::crouchEyeTarget(2.f, 1.38f), 1.38f);

    // At 90 degrees the eyes move 18 cm down just from neck rotation.
    // Check both R3 transitions across a range of physical crouch depths.
    for (int degrees=0; degrees<=90; ++degrees)
    {
        const float pitch=degrees*3.14159265f/180.f;
        const float forwardY=-std::sin(pitch), upY=std::cos(pitch);
        const float nod=.10f - (.10f*upY + .08f*forwardY);
        for (float body : {0.f, .20f, .50f, .70f})
        {
            const float tracked=-nod-body;
            for (int cm=0; cm<=50; ++cm)
            {
                const float buttonDrop=cm*.01f;
                const float base=copvr::crouchCameraBase(1.65f,1.65f-buttonDrop,tracked,forwardY,upY);
                near(base+tracked, 1.65f-nod-std::max(body,buttonDrop));
            }
        }
    }
    for (int hz : {36,72,80,90,120})
    {
        float eye=1.65f;
        for(int i=0; i<hz/2; ++i)
        {
            const float next=eye+(1.15f-eye)*copvr::crouchBlend(1.f/hz);
            assert(next<eye && next>=1.15f);
            eye=next;
        }
        near(eye,1.15f+.50f*std::exp(-3.5f));
        for(int i=0; i<hz; ++i)
        {
            const float next=eye+(1.65f-eye)*copvr::crouchBlend(1.f/hz);
            assert(next>eye && next<=1.65f);
            eye=next;
        }
        assert(eye>1.649f);
    }
    near(copvr::crouchBlend(0.f),0.f);
    assert(copvr::crouchBlend(2.f)<=1.f);
    std::puts("PASS: R3, seated and standing, pitch 0-90, physical overlap, 36-120 Hz, stand-up");
}
