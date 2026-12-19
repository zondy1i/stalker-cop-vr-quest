#pragma once
// Included next to the stereo planner inside the renderer's private namespace.
namespace ground = copvr::terrainocclusion;

bool terrainCamera(ground::Camera& dest,const copvr::stereo::Camera& eye,unsigned bits)
{
    const auto& p=eye.project;
    const auto& v=eye.view;
    if (!(p._12==0.f && p._13==0.f && p._14==0.f && p._21==0.f && p._23==0.f && p._24==0.f &&
          p._34==1.f && p._41==0.f && p._42==0.f && p._44==0.f && p._33>1.f && p._43<0.f &&
          p._11>.60f && p._11<1.6f && p._22>.60f && p._22<1.6f &&
          std::abs(p._31)<.35f && std::abs(p._32)<.35f &&
          v._14==0.f && v._24==0.f && v._34==0.f && v._44==1.f))return false;
    const ground::Point o{eye.position.x,eye.position.y,eye.position.z};
    const ground::Point x{v._11,v._21,v._31},y{v._12,v._22,v._32},z{v._13,v._23,v._33};
    if (!(ground::bounded(o,1200.f) && std::abs(dot(x,x)-1)<.0001f &&
          std::abs(dot(y,y)-1)<.0001f && std::abs(dot(z,z)-1)<.0001f &&
          std::abs(dot(x,y))<.0001f && std::abs(dot(x,z))<.0001f && std::abs(dot(y,z))<.0001f &&
          dot(x,ground::Point{y.y*z.z-y.z*z.y,y.z*z.x-y.x*z.z,y.x*z.y-y.y*z.x})>.999f &&
          std::abs(dot(o,x)+v._41)<.001f && std::abs(dot(o,y)+v._42)<.001f &&
          std::abs(dot(o,z)+v._43)<.001f))return false;
    Fmatrix wv,full;
    wv.mul_43(v,Fidentity);full.mul(p,wv);
    dest.x.set({full._11,full._21,full._31},full._41);
    dest.y.set({full._12,full._22,full._32},full._42);
    dest.w.set({full._14,full._24,full._34},full._44);
    return dest.enable(-p._43/p._33,-p._43/(p._33-1.f),Device.dwWidth,Device.dwHeight,bits);
}

bool terrainBatch(ground::Run& run,CBackend& cmd,const MaterialRun& batch,unsigned eye,GLuint fbo)
{
    if(!run.screens||run.closed||batch.index||batch.families!=1||!batch.pass||
        !batch.pass->pp||!batch.pass->state||!batch.pass->state->state||
        !batch.pass->state->state->solidDepthWriter())return false;
    const auto it=copvr::multiview::programs.find(batch.pass->pp->pp);
    if(it==copvr::multiview::programs.end()||!it->second.groundOccluder)return false;
    const auto shader=it->second.masked;
    const auto& camera=copvr::stereo::cameras[eye];
    if(!cmd.terrainDepthState(fbo,shader,Device.dwWidth,Device.dwHeight)||
        std::memcmp(&cmd.get_xform_world(),&Fidentity,sizeof(Fmatrix))||
        std::memcmp(&cmd.get_xform_view(),&camera.view,sizeof(Fmatrix))||
        std::memcmp(&cmd.get_xform_project(),&camera.project,sizeof(Fmatrix)))return false;
    return run.submitGroup(CBackend::terrainDepthStamp(),shader);
}

void submittedTerrain(ground::Screen& screen,dxRender_Visual* visual)
{
    const auto& level=ground::level;
    auto it=level.bindings.find(visual);
    if(it==level.bindings.end())return;
    const auto& row=level.ranges[it->second];
    const unsigned type=visual->getType();
    if(type!=MT_NORMAL && type!=MT_PROGRESSIVE)return;
    const auto* mesh=static_cast<Fvisual*>(visual);
    if(!mesh->rm_geom||mesh->rm_geom._get()!=row.geometry||(mesh->m_fast&&ps_r1_force_geomx)||
        mesh->iBase!=row.first||mesh->iCount!=row.count||mesh->vBase!=row.base||
        mesh->vCount!=row.vertices)return;
    u32 first=mesh->iBase,vertices=mesh->vCount,tris=mesh->dwPrimitives,selected{};
    // Read last_lod after Render. Re-evaluating SSA could choose another SWI.
    if(type==MT_PROGRESSIVE&&!static_cast<FProgressive*>(visual)->stereo_packet_range(
        -1.f,first,vertices,tris,selected))return;
    if(!vertices||vertices>row.vertices||!tris||tris>row.count/3||
        first<row.first||first-row.first>row.count-tris*3)return;
    screen.submit(row.source,first-row.first,tris*3);
}
