#include "StdAfx.h"
#include "HUDTarget.h"
#include "Actor.h"
#include "ActorEffector.h"
#include "copvr/vr_bridge_api.h"
#include "copvr/game_vr_interaction.hpp"
#include "copvr/door_aim.hpp"
#include "xrMaterialSystem/GameMtlLib.h"

#include "xrEngine/Environment.h"
#include "xrEngine/CustomHUD.h"
#include "xrEngine/GameFont.h"
#include "Entity.h"
#include "Level.h"
#include "game_cl_base.h"
#include "xrEngine/IGame_Persistent.h"

#include "xrUICore/ui_base.h"
#include "InventoryOwner.h"
#include "relation_registry.h"
#include "character_info.h"

#include "entity_alive.h"

#include "inventory_item.h"
#include "Inventory.h"
#include "InventoryBox.h"
#include "copvr/game_vr_sleep.hpp"

#include "ai/monsters/poltergeist/poltergeist.h"

namespace detail::hud_target
{
static constexpr auto C_DEFAULT = color_rgba(0xff, 0xff, 0xff, 0x80);
static constexpr auto C_SIZE = 0.025f;
static constexpr auto NEAR_LIM = 0.5f;

static constexpr auto SHOW_INFO_SPEED = 0.5f;
static constexpr auto HIDE_INFO_SPEED = 10.f;

static constexpr float recon_mindist = 2.f;
static constexpr float recon_maxdist = 50.f;
static constexpr float recon_minspeed = 0.5f;
static constexpr float recon_maxspeed = 10.f;

static constexpr u32 C_ON_ENEMY   = color_rgba(0xff, 0, 0, 0x80);
static constexpr u32 C_ON_NEUTRAL = color_rgba(0xff, 0xff, 0x80, 0x80);
static constexpr u32 C_ON_FRIEND  = color_rgba(0, 0xff, 0, 0x80);
}

CHUDTarget::CHUDTarget()
{
    fuzzyShowInfo = 0.f;
    PP.RQ.range = 0.f;
    hShader->create("hud" DELIMITER "cursor", "ui" DELIMITER "cursor");

    PP.RQ.set(NULL, 0.f, -1);

    Load();
    m_bShowCrosshair = false;
}

CHUDTarget::~CHUDTarget() {}
void CHUDTarget::Load() { HUDCrosshair.Load(); }
void CHUDTarget::ShowCrosshair(bool b) { m_bShowCrosshair = b; }
//. fVisTransparencyFactor
float fCurrentPickPower;
ICF static bool pick_trace_callback(collide::rq_result& result, LPVOID params)
{
    SPickParam* pp = (SPickParam*)params;
    //	collide::rq_result* RQ	= pp->RQ;
    ++pp->pass;

    if (result.O)
    {
        pp->RQ = result;
        return FALSE;
    }
    else
    {
        //получить треугольник и узнать его материал
        CDB::TRI* T = Level().ObjectSpace.GetStaticTris() + result.element;

        SGameMtl* mtl = GMLib.GetMaterialByIdx(T->material);
        pp->power *= mtl->fVisTransparencyFactor;
        if (pp->power > 0.34f)
        {
            return TRUE;
        }
        //.		if (mtl->Flags.is(SGameMtl::flPassable))
        //.			return TRUE;
    }
    pp->RQ = result;
    return FALSE;
}

namespace {
using copvr::hint::Icon;
using copvr_game::InteractionPrompt;

Icon promptIcon(IGameObject* target)
{
    auto* object=smart_cast<CGameObject*>(target);
    if(!object || !object->getVisible() || object->getDestroy() || object->H_Parent() ||
        object->cast_inventory_item()) return Icon::Hidden;
    const auto* key=object->tip_text();
    const Icon scripted=copvr::hint::scripted(key?key:"");
    if(auto* box=smart_cast<CInventoryBox*>(object)) {
        if(box->closed()) return Icon::Locked;
        if(box->nonscript_usable()) return Icon::Search;
    }
    if(auto* owner=object->cast_inventory_owner()) {
        auto* entity=smart_cast<CEntityAlive*>(object);
        if(!entity) return Icon::Hidden;
        if(!entity->g_Alive()) {
            if(!object->nonscript_usable()) return scripted;
            // Keep the same post-death delay and restrictions as CActor::ActorUse.
            return copvr::hint::body(owner->deadbody_closed_status(),entity->AlreadyDie(),
                Device.dwTimeGlobal-entity->GetLevelDeathTime());
        }
        if(owner->IsTalkEnabled() && object->nonscript_usable()) return Icon::Talk;
        return scripted==Icon::Talk?Icon::Hidden:scripted;
    }
    return scripted;
}

bool bodyPrompt(IGameObject* target,Icon icon)
{
    if((icon!=Icon::Search && icon!=Icon::Locked) || !target->cast_inventory_owner()) return false;
    auto* entity=target->cast_entity_alive();
    return entity && !entity->g_Alive();
}

Fvector promptAnchor(IGameObject* target,Icon icon)
{
    Fvector point; target->Center(point);
    if(bodyPrompt(target,icon)) {
        auto* skeleton=target->Visual()?target->Visual()->dcast_PKinematics():nullptr;
        if(!skeleton) return point;
        skeleton->CalculateBones();
        // A fallen NPC can be lying on either side. Use the actual ragdoll
        // pose for both the quiet dot and the active or locked prompt.
        for(const char* name:{"bip01_spine2","bip01_spine1","bip01_neck"}) {
            const u16 id=skeleton->LL_BoneID(name);
            if(id==BI_NONE || !skeleton->LL_GetBoneVisible(id)) continue;
            Fvector chest;
            target->XFORM().transform_tiny(chest,skeleton->LL_GetTransform(id).c);
            if(_valid(chest)) return chest;
        }
        return point;
    }
    if(icon!=Icon::Talk) return point;
    auto* npc=smart_cast<CGameObject*>(target);
    if(npc && npc->Visual()) {
        auto* skeleton=npc->Visual()->dcast_PKinematics();
        const u16 chest=skeleton?skeleton->LL_BoneID("bip01_spine2"):BI_NONE;
        if(chest!=BI_NONE) {
            Fvector bone;
            npc->XFORM().transform_tiny(bone,skeleton->LL_GetTransform(chest).c);
            if(_valid(bone) && bone.distance_to(point)<.85f) return bone;
        }
    }
    point.y+=.32f;
    return point;
}

// HUD interaction only. The native pick shapes may omit visible body parts.
// Use the posed mesh boxes rather than a single large box spanning empty air
// between limbs. The native trace already limits the ray at the first blocker.
bool pickBody(IGameObject* object,const Fvector& origin,const Fvector& dir,
    float limit,collide::rq_result& result)
{
    auto* skeleton=object->Visual()?object->Visual()->dcast_PKinematics():nullptr;
    if(!skeleton || limit<=0.f) return false;
    skeleton->CalculateBones();
    u16 closest=BI_NONE;
    const u16 count=skeleton->LL_BoneCount();
    for(u16 id=0;id<count;++id) {
        if(!skeleton->LL_GetBoneVisible(id)) continue;
        const auto& local=skeleton->LL_GetBox(id);
        const auto& half=local.m_halfsize;
        if(!_valid(local) || half.x<0 || half.y<0 || half.z<0 || half.square_magnitude()<.000001f) continue;
        Fmatrix world;
        world.mul_43(object->XFORM(),skeleton->LL_GetTransform(id));
        Fobb box;
        box.transform(local,world);
        if(!_valid(box)) continue;
        box.m_halfsize.add(.035f);
        if(box.intersect(origin,dir,limit)) closest=id;
    }
    if(closest==BI_NONE) return false;
    result.set(object,limit,closest);
    return true;
}

InteractionPrompt nearbyDoor(CActor& actor, const xr_vector<u16>& doors, collide::rq_result& hit,
    int side, const Fvector& origin, const Fvector& dir)
{
    using namespace copvr::hint;
    // A direct hit on loot or another dynamic object belongs to that object.
    if (hit.O && hit.range < reach) return {};
    float best = reach;
    collide::rq_result selected{};
    for (const auto id : doors)
    {
        auto* obj = smart_cast<CGameObject*>(Level().Objects.net_Find(id));
        if (!obj || promptIcon(obj) != Icon::Door || !doorAction(obj->tip_text())) continue;
        auto probe = [&](const Fvector& point) {
            Fvector ray;
            ray.sub(point, origin);
            const float distance = ray.magnitude();
            if (!(distance > .01f)) return;
            ray.div(distance);
            const float cosine = ray.dotproduct(dir);
            if (!(cosine > .94f)) return;
            // Never fabricate a hit from a bounding box. The first surface
            // on the corrected ray must be the same door, within use range.
            collide::rq_result actual{};
            if (Level().ObjectSpace.RayPick(origin, ray, reach, collide::rqtBoth, actual, &actor) &&
                actual.O == obj && doorScore(cosine, actual.range, hit.range, reach, best))
                selected = actual;
        };
        auto* skeleton = obj->Visual() ? obj->Visual()->dcast_PKinematics() : nullptr;
        if (skeleton)
        {
            skeleton->CalculateBones();
            for (u16 bone = 0; bone < skeleton->LL_BoneCount(); ++bone)
            {
                if (!skeleton->LL_GetBoneVisible(bone)) continue;
                const auto& local = skeleton->LL_GetBox(bone);
                const auto& half = local.m_halfsize;
                if (!_valid(local) || half.x < 0 || half.y < 0 || half.z < 0 ||
                    half.square_magnitude() < .000001f) continue;
                Fmatrix world;
                world.mul_43(obj->XFORM(), skeleton->LL_GetTransform(bone));
                Fobb box;
                box.transform(local, world);
                if (_valid(box)) probe(doorAimPoint(origin, dir, box));
            }
        }
        if (selected.O != obj) probe(promptAnchor(obj, Icon::Door));
    }
    if (!selected.O) return {};
    hit = selected;
    return {Icon::Door, hit.O->ID(), side, promptAnchor(hit.O, Icon::Door), Device.dwFrame};
}

// The same query serves the preview and the actual use press. Some NPCs have
// a pick shape below the visible chest. Keep direct interactions higher priority.
InteractionPrompt aimedPrompt(CActor& actor,collide::rq_result& hit,int side,const Fvector& origin,const Fvector& dir)
{
    using namespace copvr::hint;
    if(hit.O && hit.range<reach) {
        const auto icon=promptIcon(hit.O);
        // The hand selects the object. Keep the same anchor as the nearby dot.
        if(icon!=Icon::Hidden)
            return {icon,hit.O->ID(),side,promptAnchor(hit.O,icon),Device.dwFrame};
    }
    // Cache IDs only. Re-evaluate the live pose, talk permission and line of
    // sight for each hand, including the frame that dispatches the action.
    static xr_vector<u16> ids, doors;
    static u32 scan=0;
    static Fvector last{};
    if(!scan || Device.dwTimeGlobal-scan>=120 || last.distance_to(actor.Position())>.35f) {
        scan=Device.dwTimeGlobal;
        last=actor.Position();
        ids.clear();
        doors.clear();
        xr_vector<ISpatial*> nearby;
        g_pGamePersistent->SpatialSpace.q_sphere(nearby,0,STYPE_COLLIDEABLE|STYPE_RENDERABLE,last,reach+1.5f);
        for(auto* spatial:nearby) {
            auto* obj=smart_cast<CGameObject*>(spatial->dcast_GameObject());
            if(!obj || obj==&actor) continue;
            if(obj->cast_inventory_owner()) ids.push_back(obj->ID());
            else if(doorAction(obj->tip_text())) doors.push_back(obj->ID());
        }
    }
    InteractionPrompt best;
    float score=talkRadius*talkRadius;
    const float limit=hit.range;
    collide::rq_result selection{};
    collide::rq_result bodyHit{};
    float bodyLimit=_min(limit,reach);
    Icon bodyIcon=Icon::Hidden;
    for(auto id:ids) {
        auto* obj=Level().Objects.net_Find(id);
        if(!obj || obj==&actor) continue;
        const auto icon=promptIcon(obj);
        if(bodyPrompt(obj,icon)) {
            if(pickBody(obj,origin,dir,bodyLimit,bodyHit)) {
                bodyLimit=bodyHit.range;
                bodyIcon=icon;
            }
            continue;
        }
        if(icon!=Icon::Talk) continue;
        const Fvector chest=promptAnchor(obj,Icon::Talk);
        Fvector offset; offset.sub(chest,origin);
        const float distance=offset.magnitude();
        if(distance<.05f || distance>=reach) continue;
        const float along=offset.dotproduct(dir);
        if(along<=0.f || along>limit) continue;
        Fvector delta; delta.mad(origin,dir,along); delta.sub(chest);
        const float miss=talkMissSquared(delta.x,delta.y,delta.z);
        if(miss>=score) continue;
        offset.div(distance);
        collide::rq_result obstruction{};
        const bool blocked=Level().ObjectSpace.RayPick(origin,offset,distance,collide::rqtBoth,obstruction,&actor);
        if(blocked && obstruction.O!=obj) continue;
        selection.set(obj,blocked?obstruction.range:distance,blocked?obstruction.element:-1);
        score=miss;
        best={Icon::Talk,id,side,chest,Device.dwFrame};
    }
    if(bodyHit.O && (best.icon!=Icon::Talk || bodyHit.range<selection.range)) {
        hit=bodyHit;
        return {bodyIcon,bodyHit.O->ID(),side,promptAnchor(bodyHit.O,bodyIcon),Device.dwFrame};
    }
    if(best.icon==Icon::Talk) {
        hit=selection;
        return best;
    }
    return nearbyDoor(actor,doors,hit,side,origin,dir);
}

// One quiet dot in view while the hand is not pointed at a usable target.
// The proximity scan never writes to the native use ray or invokes scripts.
InteractionPrompt nearbyPrompt(CActor& actor,const Fmatrix& camera,const Fvector& origin)
{
    static u32 lastScan=0;
    const auto& old=copvr_game::interactionPrompt();
    if(Device.dwTimeGlobal-lastScan<120 && Device.dwFrame-old.frame<=1 &&
        (old.icon==Icon::Nearby || old.icon==Icon::Hidden)) {
        auto cached=old;
        cached.frame=Device.dwFrame;
        return cached;
    }
    lastScan=Device.dwTimeGlobal;
    InteractionPrompt best;
    best.frame=Device.dwFrame;
    xr_vector<ISpatial*> nearby;
    g_pGamePersistent->SpatialSpace.q_sphere(nearby,0,STYPE_COLLIDEABLE|STYPE_RENDERABLE,origin,copvr::hint::reach);
    float score=2.f;
    for(auto* spatial:nearby) {
        auto* object=spatial->dcast_GameObject();
        if(!object || object==&actor) continue;
        const auto icon=promptIcon(object);
        if(icon==Icon::Hidden) continue;
        const bool body=bodyPrompt(object,icon);
        if(!body && !(spatial->GetSpatialData().type&STYPE_COLLIDEABLE)) continue;
        Fvector center,dir;
        if(body) center=promptAnchor(object,icon);
        else object->Center(center);
        dir.sub(center,camera.c);
        const float distance=dir.magnitude();
        if(distance<.08f) continue;
        dir.div(distance);
        const float facing=dir.dotproduct(camera.k);
        const float cost=1.f-facing+.045f*distance;
        if(facing<.72f || cost>=score) continue;
        collide::rq_result hit{};
        const bool blocked=Level().ObjectSpace.RayPick(camera.c,dir,body?distance:distance+object->Radius(),
            collide::rqtBoth,hit,&actor);
        if(blocked?hit.O!=object:!body) continue;
        Fvector point; point.mad(camera.c,dir,blocked?hit.range:distance);
        if(point.distance_to(origin)>=copvr::hint::reach) continue;
        best={Icon::Nearby,object->ID(),-1,body?center:promptAnchor(object,icon),Device.dwFrame};
        score=cost;
    }
    return best;
}

void publishPrompt(InteractionPrompt next)
{
    auto& old=copvr_game::interactionPrompt();
    const bool same=old.id==next.id && old.side==next.side && old.icon==next.icon && Device.dwFrame-old.frame<=1;
    static u32 lastPulse=0;
    if(!same && copvr::hint::actionable(next.icon) && Device.dwTimeGlobal-lastPulse>350) {
        copvr_game::pulse(next.side,.16f,18);
        lastPulse=Device.dwTimeGlobal;
    }
    old=next;
}
}

void CHUDTarget::CursorOnFrame()
{
    Fvector p1=Device.vCameraPosition,dir=Device.vCameraDirection;
    CopVrControls controls{};
    Fmatrix camera;
    CActor* actor=nullptr;
    int side=-1;
    if(strstr(Core.Params,"-copvr")) {
        actor=smart_cast<CActor*>(Level().CurrentViewEntity());
        if(actor && copvr_game::sample(controls)) {
            actor->Cameras().camera_Matrix(camera);
            side=copvr_game::interactionRay(controls,camera,p1,dir);
        }
        if(side<0) {
            copvr_game::interactionPrompt()={};
            PP.RQ.set(nullptr,0.f,-1);
            return;
        }
    }
    if(!Level().CurrentEntity()) return;

    auto trace=[&](SPickParam& result,const Fvector& start,const Fvector& direction,float range) {
        result.RQ.set(nullptr,range,-1);
        result.power=1.f;
        result.pass=0;
        collide::ray_defs ray(start,direction,range,CDB::OPT_CULL,collide::rqtBoth);
        RQR.r_clear();
        VERIFY(!fis_zero(ray.dir.square_magnitude()));
        Level().ObjectSpace.RayQuery(RQR,ray,pick_trace_callback,&result,NULL,Level().CurrentEntity());
    };
    trace(PP,p1,dir,g_pGamePersistent->Environment().CurrentEnv.far_plane*.99f);
    if(actor) {
        InteractionPrompt next;
        if(actor->g_Alive() && !actor->input_external_handler_installed() && !Device.Paused()) {
            next=aimedPrompt(*actor,PP.RQ,side,p1,dir);
            // Preview the other controller using exactly the same material filter.
            // PP remains the ray of the hand that actually pressed the trigger.
            const int other=1-side;
            Fmatrix aim; Fvector grip;
            if(!copvr::hint::actionable(next.icon) && copvr_game::interactionHand().available[other] &&
                copvr_game::hand(controls,other,camera,aim,grip)) {
                SPickParam second{};
                trace(second,aim.c,aim.k,copvr::hint::reach);
                auto alt=aimedPrompt(*actor,second.RQ,other,aim.c,aim.k);
                if(next.icon==Icon::Hidden || copvr::hint::actionable(alt.icon)) next=alt;
            }
            const Fmatrix view=copvr_game::promptView(camera);
            if(next.icon==Icon::Hidden) next=nearbyPrompt(*actor,view,p1);
            const auto action=copvr_game::activeTutorialIcon();
            if(action!=Icon::Hidden && next.icon!=action) {
                const auto& old=copvr_game::interactionPrompt();
                Fvector offset; offset.sub(old.point,view.c);
                if(old.icon==action && old.id==u16(-1) && Device.dwFrame-old.frame<=1 &&
                    copvr::hint::keepActionAnchor(offset.magnitude(),offset.dotproduct(view.k)))
                    next={action,old.id,side,old.point,Device.dwFrame};
                else {
                    Fvector point; point.mad(view.c,view.k,.9f);
                    point.mad(view.j,-.18f);
                    next={action,u16(-1),side,point,Device.dwFrame};
                }
            }
        }
        publishPrompt(next);
    }
    // Clamp only the native cursor after testing the actual surface range.
    if(PP.pass) clamp(PP.RQ.range,::detail::hud_target::NEAR_LIM,PP.RQ.range);
}

extern ENGINE_API bool g_bRendering;
void CHUDTarget::Render()
{
    // A screen-space reticle has no world depth and produces diplopia in VR.
    if (strstr(Core.Params, "-copvr"))
        return;
    using namespace ::detail::hud_target;

    BOOL b_do_rendering = (psHUD_Flags.is(HUD_CROSSHAIR | HUD_CROSSHAIR_RT | HUD_CROSSHAIR_RT2));

    if (!b_do_rendering)
        return;

    VERIFY(g_bRendering);

    IGameObject* O = Level().CurrentEntity();
    if (0 == O)
        return;
    CEntity* E = smart_cast<CEntity*>(O);
    if (0 == E)
        return;

    Fvector p1 = Device.vCameraPosition;
    Fvector dir = Device.vCameraDirection;

    // Render cursor
    u32 C = C_DEFAULT;

    Fvector p2;
    p2.mad(p1, dir, PP.RQ.range);
    Fvector4 pt;
    Device.mFullTransform.transform(pt, p2);
    pt.y = -pt.y;
    float di_size = C_SIZE / powf(pt.w, .2f);

    CGameFont* F = UI().Font().pFontGraffiti19Russian;
    F->SetAligment(CGameFont::alCenter);
    F->OutSetI(0.f, 0.05f);

    if (psHUD_Flags.test(HUD_CROSSHAIR_DIST))
        F->OutSkip();

    if (psHUD_Flags.test(HUD_INFO))
    {
        bool const is_poltergeist = PP.RQ.O && !!smart_cast<CPoltergeist*>(PP.RQ.O);

        if ((PP.RQ.O && PP.RQ.O->getVisible()) || is_poltergeist)
        {
            CEntityAlive* E = smart_cast<CEntityAlive*>(PP.RQ.O);
            CEntityAlive* pCurEnt = smart_cast<CEntityAlive*>(Level().CurrentEntity());
            PIItem l_pI = smart_cast<PIItem>(PP.RQ.O);

            if (IsGameTypeSingle())
            {
                CInventoryOwner* our_inv_owner = smart_cast<CInventoryOwner*>(pCurEnt);

                if (E && E->g_Alive() && E->cast_base_monster())
                {
                    C = C_ON_ENEMY;
                }
                else if (E && E->g_Alive() && !E->cast_base_monster())
                {
                    CInventoryOwner* others_inv_owner = smart_cast<CInventoryOwner*>(E);

                    if (our_inv_owner && others_inv_owner)
                    {
                        switch (RELATION_REGISTRY().GetRelationType(others_inv_owner, our_inv_owner))
                        {
                        case ALife::eRelationTypeEnemy: C = C_ON_ENEMY; break;
                        case ALife::eRelationTypeNeutral: C = C_ON_NEUTRAL; break;
                        case ALife::eRelationTypeFriend: C = C_ON_FRIEND; break;
                        }

                        if (fuzzyShowInfo > 0.5f)
                        {
                            F->SetColor(subst_alpha(C, u8(iFloor(255.f * (fuzzyShowInfo - 0.5f) * 2.f))));
                            F->OutNext("%s", StringTable().translate(others_inv_owner->Name()).c_str());
                            F->OutNext("%s", StringTable().translate(others_inv_owner->CharacterInfo().Community().id()).c_str());
                        }
                    }

                    fuzzyShowInfo += SHOW_INFO_SPEED * Device.fTimeDelta;
                }
                else if (l_pI && our_inv_owner && PP.RQ.range < 2.0f * 2.0f)
                {
                    if (fuzzyShowInfo > 0.5f && l_pI->NameItem())
                    {
                        F->SetColor(subst_alpha(C, u8(iFloor(255.f * (fuzzyShowInfo - 0.5f) * 2.f))));
                        F->OutNext("%s", l_pI->NameItem());
                    }
                    fuzzyShowInfo += SHOW_INFO_SPEED * Device.fTimeDelta;
                }
            }
            else
            {
                if (E && (E->GetfHealth() > 0))
                {
                    if (pCurEnt && GameID() == eGameIDSingle)
                    {
                        if (GameID() == eGameIDDeathmatch)
                            C = C_ON_ENEMY;
                        else
                        {
                            if (E->g_Team() != pCurEnt->g_Team())
                                C = C_ON_ENEMY;
                            else
                                C = C_ON_FRIEND;
                        };
                        if (PP.RQ.range >= recon_mindist && PP.RQ.range <= recon_maxdist)
                        {
                            const float ddist = (PP.RQ.range - recon_mindist) / (recon_maxdist - recon_mindist);
                            const float dspeed = recon_minspeed + (recon_maxspeed - recon_minspeed) * ddist;
                            fuzzyShowInfo += Device.fTimeDelta / dspeed;
                        }
                        else
                        {
                            if (PP.RQ.range < recon_mindist)
                                fuzzyShowInfo += recon_minspeed * Device.fTimeDelta;
                            else
                                fuzzyShowInfo = 0;
                        };

                        if (fuzzyShowInfo > 0.5f)
                        {
                            clamp(fuzzyShowInfo, 0.f, 1.f);
                            const int alpha_C = iFloor(255.f * (fuzzyShowInfo - 0.5f) * 2.f);
                            const u8 alpha_b = u8(alpha_C & 0x00ff);
                            F->SetColor(subst_alpha(C, alpha_b));
                            F->OutNext("%s", PP.RQ.O->cName().c_str());
                        }
                    }
                };
            };
        }
        else
        {
            fuzzyShowInfo -= HIDE_INFO_SPEED * Device.fTimeDelta;
        }
        clamp(fuzzyShowInfo, 0.f, 1.f);
    }

    if (psHUD_Flags.test(HUD_CROSSHAIR_DIST))
    {
        F->OutSetI(0.f, 0.05f);
        F->SetColor(C);
#ifdef DEBUG
        F->OutNext("%4.1f - %4.2f - %d", PP.RQ.range, PP.power, PP.pass);
#else
        F->OutNext("%4.1f", PP.RQ.range);
#endif
    }

    //отрендерить кружочек или крестик
    if (!m_bShowCrosshair)
    {
        GEnv.UIRender->StartPrimitive(6, IUIRender::ptTriList, UI().m_currentPointType);

        Fvector2 scr_size;
        scr_size.set(float(Device.dwWidth), float(Device.dwHeight));
        float size_x = scr_size.x * di_size;
        float size_y = scr_size.y * di_size;

        size_y = size_x;

        float w_2 = scr_size.x / 2.0f;
        float h_2 = scr_size.y / 2.0f;

        // Convert to screen coords
        float cx = (pt.x + 1) * w_2;
        float cy = (pt.y + 1) * h_2;

        //	TODO: return code back to indexed rendering since we use quads
        //	Tri 1
        GEnv.UIRender->PushPoint(cx - size_x, cy + size_y, 0, C, 0, 1);
        GEnv.UIRender->PushPoint(cx - size_x, cy - size_y, 0, C, 0, 0);
        GEnv.UIRender->PushPoint(cx + size_x, cy + size_y, 0, C, 1, 1);
        //	Tri 2
        GEnv.UIRender->PushPoint(cx + size_x, cy + size_y, 0, C, 1, 1);
        GEnv.UIRender->PushPoint(cx - size_x, cy - size_y, 0, C, 0, 0);
        GEnv.UIRender->PushPoint(cx + size_x, cy - size_y, 0, C, 1, 0);

        // unlock VB and Render it as triangle LIST
        GEnv.UIRender->SetShader(*hShader);
        GEnv.UIRender->FlushPrimitive();
    }
    else
    {
        //отрендерить прицел
        HUDCrosshair.cross_color = C;
        HUDCrosshair.OnRender();
    }
}

void CHUDTarget::net_Relcase(IGameObject* O)
{
    if(O && copvr_game::interactionPrompt().id==O->ID()) copvr_game::interactionPrompt()={};
    if (PP.RQ.O == O)
        PP.RQ.O = NULL;

    RQR.r_clear();
}
