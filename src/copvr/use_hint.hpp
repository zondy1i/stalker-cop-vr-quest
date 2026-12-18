#pragma once
#include <cmath>
#include <string_view>

namespace copvr::hint {
enum class Icon { Hidden, Nearby, Door, Search, Talk, Locked, Use, Sleep };
inline constexpr float reach=2.f;
inline bool visible(float distance,float depth) { return distance>=.10f && depth>0.f; }
// Only the single-action "use" prompts in CoP's game_tutorials.xml have
// VR replacements. Story sequences and other tutorials keep their UI.
inline Icon tutorialIcon(const char* name) {
    if(!name) return Icon::Hidden;
    const std::string_view id{name};
    if(id=="tutorial_sleep") return Icon::Sleep;
    if(id=="jup_b9_heli_1" || id=="jup_b8_heli_4" || id=="jup_b10_ufo_tutor" ||
       id=="zat_b101_heli_5" || id=="zat_b28_heli_3" || id=="zat_b100_heli_2" ||
       id=="zat_b33_snag_container" || id=="pri_a18_use_idol") return Icon::Search;
    if(id=="jup_b32_scanner" || id=="pri_b306_generator" || id=="jup_b206_plant" ||
       id=="pas_b400_switcher" || id=="jup_b209_monster_scanner_placed") return Icon::Use;
    return Icon::Hidden;
}
// Keep a world-space action prompt stable until it leaves the central view
// or the player moves too close to it or walks away.
inline bool keepActionAnchor(float distance,float depth) {
    return distance>=.45f && distance<=1.55f && depth>=.88f*distance;
}
// A vertical capsule from the chest toward the face, in world metres.
inline float talkMissSquared(float dx,float dy,float dz) {
    dy-=dy<0.f?0.f:(dy>.24f?.24f:dy);
    return dx*dx+dy*dy+dz*dz;
}
inline constexpr float talkRadius=.24f;
inline bool actionable(Icon icon) { return icon!=Icon::Hidden && icon!=Icon::Nearby && icon!=Icon::Locked; }
inline Icon body(bool closed,bool dead,unsigned elapsed) {
    return closed || !dead || elapsed<=3000 ? Icon::Locked : Icon::Search;
}
inline Icon scripted(std::string_view key) {
    if(key.empty() || key=="nil" || key=="none") return Icon::Hidden;
    auto has=[&](std::string_view token){return key.find(token)!=std::string_view::npos;};
    if(has("_locked") || has("_blocked") || has("_closed") || has("_no_electricity") ||
        key=="tip_no_access_card" || key=="tip_open_another_site" || key=="jup_b1_bar_door" ||
        key=="dead_character_dont_use") return Icon::Locked;
    if(has("door") || key=="car_character_use" || has("access_card")) return Icon::Door;
    if(has("search") || has("inventory_box") || has("dead_character_use") || has("conteiner")) return Icon::Search;
    if(key=="character_use") return Icon::Talk;
    if(key=="sleep_zone_tip") return Icon::Sleep;
    return Icon::Use;
}

// Glyph coordinates match the approved outline artwork. Y points down.
// Shared by the preview and the in-world renderer.
// One opaque strip, two feather strips and two rounded, feathered caps.
// Emit triangles directly into the existing alpha-blended UI batch.
inline constexpr unsigned strokeVertices=18+2*4*9;
template<class Emit> inline void strokeMesh(float x,float y,float a,float b,float radius,float feather,Emit emit) {
    const float dx=a-x,dy=b-y;
    const float length=std::sqrt(dx*dx+dy*dy);
    const float u=length>0?dx/length:1.f,v=length>0?dy/length:0.f;
    const float inner=radius-feather*.5f,outer=radius+feather*.5f;
    struct Point {float x,y; bool solid;};
    auto vertex=[&](Point p){emit(p.x,p.y,p.solid);};
    auto quad=[&](Point p,Point q,Point r,Point s){
        vertex(p);vertex(q);vertex(r);vertex(r);vertex(q);vertex(s);
    };
    auto strip=[&](float lo,float hi,bool left,bool right) {
        quad({x-v*lo,y+u*lo,left},{a-v*lo,b+u*lo,left},
             {x-v*hi,y+u*hi,right},{a-v*hi,b+u*hi,right});
    };
    strip(-outer,-inner,false,true);
    strip(-inner,inner,true,true);
    strip(inner,outer,true,false);
    constexpr float k=.707106781f;
    const float arc[][2]={{0,-1},{k,-k},{1,0},{k,k},{0,1}};
    for(int end=0;end<2;++end) {
        const float cx=end?a:x,cy=end?b:y,sign=end?1.f:-1.f;
        Point prev{},edge{};
        for(int i=0;i<=4;++i) {
            const float vx=sign*(u*arc[i][0]-v*arc[i][1]);
            const float vy=sign*(v*arc[i][0]+u*arc[i][1]);
            const Point p={cx+vx*inner,cy+vy*inner,true},e={cx+vx*outer,cy+vy*outer,false};
            if(i) {
                vertex({cx,cy,true});vertex(prev);vertex(p);
                quad(prev,edge,p,e);
            }
            prev=p;edge=e;
        }
    }
}

enum class Ink { White, Amber, Grey };
template<class Emit> inline void strokes(Icon icon,int side,Emit emit) {
    if(icon==Icon::Hidden) return;
    auto line=[&](float x,float y,float a,float b,float w=2.7f,Ink col=Ink::White) {
        emit(x,y,a,b,w,col);
    };
    if(icon==Icon::Nearby) { line(-.15f,0,.15f,0,5.f,Ink::Amber); return; }
    const bool locked=icon==Icon::Locked;
    const auto accent=locked?Ink::Grey:Ink::Amber;
    line(-4,43,0,47,2.3f,accent);line(0,47,4,43,2.3f,accent);
    switch(icon) {
    case Icon::Door:
        line(-10,11,-10,-12);line(-10,-12,8,-12);line(8,-12,8,11);
        line(-10,-12,1,-8);line(1,-8,1,14);line(1,14,-10,11);line(-4,2,-2,2,3);
        break;
    case Icon::Search:
        for(int i=0;i<20;++i) {
            const float a=i*.314159265f,b=(i+1)*.314159265f;
            line(-3+9*std::cos(a),-3+9*std::sin(a),-3+9*std::cos(b),-3+9*std::sin(b),3.1f);
        }
        line(3.5f,3.5f,12,12,3.3f);
        break;
    case Icon::Talk:
        line(-12,-10,12,-10);line(12,-10,12,6);line(12,6,0,6);line(0,6,-7,12);
        line(-7,12,-7,6);line(-7,6,-12,6);line(-12,6,-12,-10);
        break;
    case Icon::Locked:
        line(-9,-2,9,-2,2.8f,accent);line(9,-2,9,11,2.8f,accent);
        line(9,11,-9,11,2.8f,accent);line(-9,11,-9,-2,2.8f,accent);
        line(-5,-2,-5,-7,2.8f,accent);line(5,-2,5,-7,2.8f,accent);
        for(int i=0;i<10;++i) {
            const float a=i*.314159265f,b=(i+1)*.314159265f;
            line(5*std::cos(a),-7-5*std::sin(a),5*std::cos(b),-7-5*std::sin(b),2.8f,accent);
        }
        return;
    case Icon::Sleep:
        line(-13,-9,-13,10);line(-13,5,13,5);line(13,10,13,-3);line(13,-3,-1,-3);line(-1,-3,-1,5);
        line(-9,0,-6,0,4);
        break;
    case Icon::Use: {
        // Share the finger edges to keep the spaces clear at small angular sizes.
        const float mirror=side==0?-1.f:1.f;
        auto palm=[&](float x,float y,float a,float b) {
            line(mirror*x,y,mirror*a,b,2.25f);
        };
        constexpr float tips[]={-11,-14,-12,-8};
        for(int i=0;i<4;++i) {
            const float x=-8.f+5.f*i, y=tips[i];
            palm(x,y+1.5f,x+1.5f,y);
            palm(x+1.5f,y,x+3.5f,y);
            palm(x+3.5f,y,x+5,y+1.5f);
        }
        palm(-8,-9.5f,-8,3); palm(-3,-12.5f,-3,-1);
        palm(2,-12.5f,2,-1); palm(7,-10.5f,7,0);
        palm(12,-6.5f,12,6); palm(12,6,9,12); palm(9,12,6,14);
        palm(6,14,-3,14); palm(-3,14,-7,11); palm(-7,11,-15,1);
        palm(-15,1,-14,-1); palm(-14,-1,-12,-1); palm(-12,-1,-8,3);
        break;
    }
    default: return;
    }
    const float sign=side==0?-1.f:1.f;
    auto pad=[&](float x,float y,float a,float b,float w=2.35f,Ink col=Ink::White) {
        line(sign*(37+x*.84f),y*.84f,sign*(37+a*.84f),b*.84f,w,col);
    };
    pad(-14,-10,-12,-15);pad(-12,-15,5,-13);pad(5,-13,10,-7);
    pad(10,-7,14,15);pad(14,15,6,17);pad(6,17,-3,2);pad(-9,-17,-5,-17);
    pad(-12,-6,-14,2,6.7f,Ink::Amber);
}
}
