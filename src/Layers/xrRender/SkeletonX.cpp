// SkeletonX.cpp: implementation of the CSkeletonX class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#pragma hdrstop

#include "SkeletonX.h"
#include "copvr/temporal_api.hpp"
#include "SkeletonXSkinXW.h"
#include "xrCore/FMesh.hpp"
#include "xrCDB/Intersect.hpp"
#if defined(XR_PLATFORM_ANDROID) && defined(XR_RENDER_GLES)
#include "FSkinnedTypes.h"
#include "BufferUtils.h"
#endif

namespace xray::render::RENDER_NAMESPACE
{
shared_str s_bones_array_const;

//////////////////////////////////////////////////////////////////////
// Body Part
//////////////////////////////////////////////////////////////////////
void CSkeletonX::AfterLoad(CKinematics* parent, u16 child_idx)
{
    SetParent(parent);
    ChildIDX = child_idx;
}
void CSkeletonX::_Copy(CSkeletonX* B)
{
    Parent = nullptr;
    ChildIDX = B->ChildIDX;
    Vertices1W = B->Vertices1W;
    Vertices2W = B->Vertices2W;
    Vertices3W = B->Vertices3W;
    Vertices4W = B->Vertices4W;
    BonesUsed = B->BonesUsed;

    // caution - overlapped (union)
    cache_DiscardID = B->cache_DiscardID;
    cache_vCount = B->cache_vCount;
    cache_vOffset = B->cache_vOffset;
    RenderMode = B->RenderMode;
    RMS_boneid = B->RMS_boneid;
    RMS_bonecount = B->RMS_bonecount;
}
//////////////////////////////////////////////////////////////////////
#if defined(XR_PLATFORM_ANDROID)
extern "C" int copvr_get_tracked_hand_palette(const void* owner,Fmatrix* output,u32 count);
#endif

#if defined(XR_PLATFORM_ANDROID) && defined(XR_RENDER_GLES)
// Decode the same packed weights and bone indices as the GLES vertex shader.
// The live animation pose can differ from the tracked fingers, so use the
// exact palette uploaded by _Render, including collapsed sleeve bones.
struct HandCapture
{
    const void* data;
    u32 count;
    const Fmatrix* palette;
    const Fmatrix& world;
    float* positions;

    template<unsigned links, class Vertex>
    void copy() const
    {
        const auto* vertices = static_cast<const Vertex*>(data);
        auto* xyz = positions;
        for (u32 i = 0; i < count; ++i, xyz += 3)
        {
            const auto& v = vertices[i];
            Fvector p, local;
            v.get_pos(p);
            // Compact position decode in skin.h uses 12 / 32768, while the
            // engine's picking helper u_P uses 12 / 32767.
            if constexpr (sizeof(v.Position[0]) == sizeof(s16))
                p.mul(32767.f / 32768.f);
            if constexpr (links == 0)
                palette->transform_tiny(local, p);
            else if constexpr (links == 1)
                palette[v.get_bone()].transform_tiny(local, p);
            else
            {
                palette[v.get_bone(0)].transform_tiny(local, p);
                Fvector other;
                palette[v.get_bone(1)].transform_tiny(other, p);
                if constexpr (links == 2)
                {
                    const float w = v.get_weight();
                    local.mul(1.f - w).mad(other, w);
                }
                else
                {
                    const float a = v.get_weight0(), b = v.get_weight1();
                    local.mul(a).mad(other, b);
                    palette[v.get_bone(2)].transform_tiny(other, p);
                    if constexpr (links == 3)
                        local.mad(other, 1.f - a - b);
                    else
                    {
                        const float c = v.get_weight2();
                        local.mad(other, c);
                        palette[v.get_bone(3)].transform_tiny(other, p);
                        local.mad(other, 1.f - a - b - c);
                    }
                }
            }
            world.transform_tiny(p, local);
            xyz[0] = p.x;
            xyz[1] = p.y;
            xyz[2] = p.z;
        }
    }
};
#endif

void CSkeletonX::_Render(CBackend& cmd_list, ref_geom& hGeom, u32 vCount, u32 iOffset, u32 pCount,
    VertexStagingBuffer* staging, bool shadow)
{
    float* softPositions = nullptr;
    bool trackedPalette = false;
    static thread_local xr_vector<Fmatrix> vrMatrices;
#if defined(XR_PLATFORM_WINDOWS) || defined(XR_PLATFORM_ANDROID)
    static const bool isCopvr = strstr(Core.Params, "-copvr") != nullptr;
    if (isCopvr) {
        using Query=int(*)(const void*,Fmatrix*,u32);
#if defined(XR_PLATFORM_ANDROID)
        const Query query=copvr_get_tracked_hand_palette;
#else
        const auto game=GetModuleHandleA("xrGame.dll");
        const auto query=game?reinterpret_cast<Query>(GetProcAddress(game,"copvr_get_tracked_hand_palette")):nullptr;
#endif
        if(query) {
            const void* owner=static_cast<IKinematics*>(Parent);const int status=query(owner,nullptr,0);
            if(status<0)return;
            if(status>0) {
                vrMatrices.resize(Parent->LL_BoneCount());if(query(owner,vrMatrices.data(),u32(vrMatrices.size()))<0)return;trackedPalette=true;
                if(RenderMode==RM_SKINNING_SOFT){
                    for(u16 bone=0;bone<Parent->LL_BoneCount();++bone)Parent->LL_GetBoneInstance(bone).mRenderTransform=vrMatrices[bone];
                    cache_DiscardID=u32(-1);
                }
            }
        }
    }
#endif
    auto matrix=[&](u16 bone)->const Fmatrix& {return trackedPalette?vrMatrices[bone]:Parent->LL_GetTransform_R(bone);};
#if defined(XR_PLATFORM_ANDROID) && defined(XR_RENDER_GLES)
    const bool mainView=isCopvr && !shadow && (trackedPalette ||
        std::memcmp(&cmd_list.xforms.m_v,&Device.mView,sizeof(Fmatrix))==0);
    // The HUD is rendered in world space, once per eye and in shadow passes.
    // The bridge reserves each part only once before the first eye's combine.
    const bool rigid = RenderMode == RM_SINGLE || RenderMode == RM_SINGLE_HQ;
    const auto* visual = static_cast<IRenderVisual*>(Parent);
    const bool local = mainView && !trackedPalette && copvr_temporal_is_local(Device.dwFrame, visual);
    if (mainView && (trackedPalette || (local && !rigid)) && copvr_temporal_collecting(Device.dwFrame))
    {
        const bool software = RenderMode == RM_SKINNING_SOFT;
        // A slide window can change vertex count every frame. Capture the
        // whole immutable vertex stream but replay just the current indices.
        const u32 vertices = software ? vCount : staging && hGeom->vb_stride ?
            static_cast<u32>(staging->packet_storage_bytes() / hGeom->vb_stride) : 0;
        const u32 bones = Parent->LL_BoneCount();
        if (vertices >= vCount && (software || (rigid ? RMS_boneid < bones : RMS_bonecount <= bones)))
        {
            float* xyz = copvr_temporal_skin(Device.dwFrame, Parent, this, hGeom->ib, iOffset, pCount * 3, vertices, local);
            if (software)
                softPositions = xyz;
            else if (xyz)
            {
                if (local)
                {
                    vrMatrices.resize(bones);
                    for (u32 b = 0; b < bones; ++b)
                        vrMatrices[b] = Parent->LL_GetTransform_R(u16(b));
                }
                // load_hw retains the packed host buffer for wallmarks. GLES
                // Map(read) returns that pointer, without any GPU readback.
                const HandCapture hand{staging->Map(0, vertices * hGeom->vb_stride, true), vertices,
                    vrMatrices.data() + (rigid ? RMS_boneid : 0), cmd_list.xforms.m_w, xyz};
                switch (RenderMode)
                {
                case RM_SINGLE: hand.copy<0, vertHW_1W<s16>>(); break;
                case RM_SINGLE_HQ: hand.copy<0, vertHW_1W<float>>(); break;
                case RM_SKINNING_1B: hand.copy<1, vertHW_1W<s16>>(); break;
                case RM_SKINNING_1B_HQ: hand.copy<1, vertHW_1W<float>>(); break;
                case RM_SKINNING_2B: hand.copy<2, vertHW_2W<s16>>(); break;
                case RM_SKINNING_2B_HQ: hand.copy<2, vertHW_2W<float>>(); break;
                case RM_SKINNING_3B: hand.copy<3, vertHW_3W<s16>>(); break;
                case RM_SKINNING_3B_HQ: hand.copy<3, vertHW_3W<float>>(); break;
                case RM_SKINNING_4B: hand.copy<4, vertHW_4W<s16>>(); break;
                case RM_SKINNING_4B_HQ: hand.copy<4, vertHW_4W<float>>(); break;
                }
                staging->Unmap();
            }
        }
    }
    // Replay the immutable geometry of rigid equipment with its render matrices.
    bool exactGear=false;
    if(mainView && rigid && !trackedPalette && (local || Parent->LL_BoneCount()==1) &&
        copvr_temporal_collecting(Device.dwFrame)){
        Fmatrix world;
        world.mul_43(cmd_list.xforms.m_w,matrix(u16(RMS_boneid)));
        exactGear=copvr_temporal_mesh(Device.dwFrame,visual,this,&world._11,
            hGeom->vb,hGeom->ib,hGeom->vb_stride,iOffset,pCount*3,RenderMode==RM_SINGLE)!=0 && !local;
    }
    // Estimate local motion only inside the actual bone volume. Use the same
    // palette as the draw, including tracked hands, and ignore shadows.
    if (mainView && !exactGear &&
        copvr_temporal_model(Parent,Device.dwFrame)) {
        for(u16 b=0;b<Parent->LL_BoneCount();++b) {
            if(!Parent->LL_GetBoneVisible(b)) continue;
            auto& data=Parent->LL_GetData(b);
            const auto& half=data.obb.m_halfsize;
            if(half.square_magnitude()<.00001f) continue;
            Fmatrix bind,local,model,box,world;
            bind.invert(data.m2b_transform);
            data.obb.xform_get(box);
            local.mul_43(bind,box);
            model.mul_43(matrix(b),local);
            world.mul_43(cmd_list.xforms.m_w,model);
            copvr_temporal_bone(Parent,b,&world._11,&half.x);
        }
    }
#endif
    cmd_list.stat.r.s_dynamic.add(vCount);
    switch (RenderMode)
    {
    case RM_SKINNING_SOFT:
        _Render_soft(cmd_list, hGeom, vCount, iOffset, pCount, softPositions);
        cmd_list.stat.r.s_dynamic_sw.add(vCount);
        break;
    case RM_SINGLE:
    case RM_SINGLE_HQ:
    {
        Fmatrix W;
        W.mul_43(cmd_list.xforms.m_w, matrix(u16(RMS_boneid)));
        cmd_list.set_xform_world(W);
        cmd_list.set_Geometry(hGeom);
        cmd_list.Render(D3DPT_TRIANGLELIST, 0, 0, vCount, iOffset, pCount);
        cmd_list.stat.r.s_dynamic_inst.add(vCount);
    }
    break;
    case RM_SKINNING_1B:
    case RM_SKINNING_1B_HQ:
    case RM_SKINNING_2B:
    case RM_SKINNING_2B_HQ:
    case RM_SKINNING_3B:
    case RM_SKINNING_3B_HQ:
    case RM_SKINNING_4B:
    case RM_SKINNING_4B_HQ:
    {
        // transfer matrices
        ref_constant array = cmd_list.get_c(s_bones_array_const);
        u32 count = RMS_bonecount;
#ifdef XR_RENDER_GLES
        static thread_local xr_vector<Fvector4> rows;
        rows.resize(count * 3);
        for (u32 mid = 0; mid < count; mid++)
        {
            const Fmatrix& M = matrix(u16(mid));
            rows[mid * 3 + 0].set(M._11, M._21, M._31, M._41);
            rows[mid * 3 + 1].set(M._12, M._22, M._32, M._42);
            rows[mid * 3 + 2].set(M._13, M._23, M._33, M._43);
        }
        cmd_list.set_ca(&*array, 0, rows.data(), count * 3);
#else
        for (u32 mid = 0; mid < count; mid++)
        {
            const Fmatrix& M = matrix(u16(mid));
            u32 id = mid * 3;
            cmd_list.set_ca(&*array, id + 0, M._11, M._21, M._31, M._41);
            cmd_list.set_ca(&*array, id + 1, M._12, M._22, M._32, M._42);
            cmd_list.set_ca(&*array, id + 2, M._13, M._23, M._33, M._43);
        }
#endif

        // render
        cmd_list.set_Geometry(hGeom);
        cmd_list.Render(D3DPT_TRIANGLELIST, 0, 0, vCount, iOffset, pCount);
        if (RM_SKINNING_1B == RenderMode || RM_SKINNING_1B_HQ == RenderMode)
            cmd_list.stat.r.s_dynamic_1B.add(vCount);
        else if (RM_SKINNING_2B == RenderMode || RM_SKINNING_2B_HQ == RenderMode)
            cmd_list.stat.r.s_dynamic_2B.add(vCount);
        else if (RM_SKINNING_3B == RenderMode || RM_SKINNING_3B_HQ == RenderMode)
            cmd_list.stat.r.s_dynamic_3B.add(vCount);
        else if (RM_SKINNING_4B == RenderMode || RM_SKINNING_4B_HQ == RenderMode)
            cmd_list.stat.r.s_dynamic_4B.add(vCount);
    }
    break;
    }
}
void CSkeletonX::_Render_soft(CBackend& cmd_list, ref_geom& hGeom, u32 vCount, u32 iOffset, u32 pCount, float* positions)
{
    u32 vOffset = cache_vOffset;

    _VertexStream& vstream = RImplementation.Vertex;
    if (positions || cache_DiscardID != vstream.DiscardID() || vCount != cache_vCount)
    {
        vertRender* Dest = (vertRender*)vstream.Lock(vCount, hGeom->vb_stride, vOffset);
        cache_DiscardID = vstream.DiscardID();
        cache_vCount = vCount;
        cache_vOffset = vOffset;

        RImplementation.BasicStats.Skinning.Begin();
        if (*Vertices1W)
        {
            Skin1W(Dest, // dest
                *Vertices1W, // source
                vCount, // count
                Parent->bone_instances // bones
                );
        }
        else if (*Vertices2W)
        {
            Skin2W(Dest, // dest
                *Vertices2W, // source
                vCount, // count
                Parent->bone_instances // bones
                );
        }
        else if (*Vertices3W)
        {
            Skin3W(Dest, // dest
                *Vertices3W, // source
                vCount, // count
                Parent->bone_instances // bones
                );
        }
        else if (*Vertices4W)
        {
            Skin4W(Dest, // dest
                *Vertices4W, // source
                vCount, // count
                Parent->bone_instances // bones
                );
        }
        else
            R_ASSERT2(0, "unsupported soft rendering");

        RImplementation.BasicStats.Skinning.End();
#if defined(XR_PLATFORM_ANDROID) && defined(XR_RENDER_GLES)
        // A requested capture invalidates cached data for this draw. Copy
        // the actual skinning result while the stream is still locked.
        if (positions)
        {
            for (u32 i = 0; i < vCount; ++i, positions += 3)
            {
                Fvector p;
                cmd_list.xforms.m_w.transform_tiny(p, Dest[i].P);
                positions[0] = p.x;
                positions[1] = p.y;
                positions[2] = p.z;
            }
        }
#endif
        vstream.Unlock(vCount, hGeom->vb_stride);
    }

    cmd_list.set_Geometry(hGeom);
    cmd_list.Render(D3DPT_TRIANGLELIST, vOffset, 0, vCount, iOffset, pCount);
}

void CSkeletonX::_Load(const char* N, IReader* data, u32& dwVertCount)
{
    s_bones_array_const = "sbones_array";
    xr_vector<u16> bids;

    // Load vertices
    R_ASSERT(data->find_chunk(OGF_VERTICES));

    // u16			hw_bones_cnt		= u16((HW.Caps.geometry.dwRegisters-22)/3);
    //	Igor: some shaders in r1 need more free constant registers
    u16 hw_bones_cnt = u16((HW.Caps.geometry.dwRegisters - 22 - 3) / 3);

#if RENDER == R_R1
    if (ps_r1_SoftwareSkinning == 1 || RImplementation.o.ffp)
        hw_bones_cnt = 0;
#endif // RENDER == R_R1

    u16 sw_bones_cnt = 0;

    u32 dwVertType, size, it, crc;
    dwVertType = data->r_u32();
    dwVertCount = data->r_u32();

    RenderMode = RM_SKINNING_SOFT;
    RImplementation.shader_option_skinning(-1);

    switch (dwVertType)
    {
    case OGF_VERTEXFORMAT_FVF_1L: // 1-Link
    case 1:
    {
        size = dwVertCount * sizeof(vertBoned1W);
        vertBoned1W* pVO = (vertBoned1W*)data->pointer();

        for (it = 0; it < dwVertCount; ++it)
        {
            const vertBoned1W& VB = pVO[it];
            u16 mid = (u16)VB.matrix;

            if (bids.end() == std::find(bids.begin(), bids.end(), mid))
                bids.push_back(mid);

            sw_bones_cnt = _max(sw_bones_cnt, mid);
        }

        // Still allow HW skinning for single bone case
        // go full SW skinning only if FFP is forced
        if (!RImplementation.o.ffp)
        {
            if (1 == bids.size())
            {
                // HW- single bone
                RenderMode = RImplementation.m_hq_skinning ? RM_SINGLE_HQ : RM_SINGLE;
                RMS_boneid = *bids.begin();
                RImplementation.shader_option_skinning(0);
            }
            else if (sw_bones_cnt <= hw_bones_cnt)
            {
                // HW- one weight
                RenderMode = RImplementation.m_hq_skinning ? RM_SKINNING_1B_HQ : RM_SKINNING_1B;
                RMS_bonecount = sw_bones_cnt + 1;
                RImplementation.shader_option_skinning(1);
            }
        }
        else
        {
            // software
            crc = crc32(data->pointer(), size);
            Vertices1W.create(crc, dwVertCount, (vertBoned1W*)data->pointer());
            RImplementation.shader_option_skinning(-1);
        }
    }
    break;
    case OGF_VERTEXFORMAT_FVF_2L: // 2-Link
    case 2:
    {
        size = dwVertCount * sizeof(vertBoned2W);
        vertBoned2W* pVO = (vertBoned2W*)data->pointer();

        for (it = 0; it < dwVertCount; ++it)
        {
            const vertBoned2W& VB = pVO[it];
            sw_bones_cnt = _max(sw_bones_cnt, VB.matrix0);
            sw_bones_cnt = _max(sw_bones_cnt, VB.matrix1);

            if (bids.end() == std::find(bids.begin(), bids.end(), VB.matrix0))
                bids.push_back(VB.matrix0);

            if (bids.end() == std::find(bids.begin(), bids.end(), VB.matrix1))
                bids.push_back(VB.matrix1);
        }
        //.			R_ASSERT(sw_bones_cnt<=hw_bones_cnt);
        if (sw_bones_cnt <= hw_bones_cnt)
        {
            // HW- two weights
            RenderMode = RImplementation.m_hq_skinning ? RM_SKINNING_2B_HQ : RM_SKINNING_2B;
            RMS_bonecount = sw_bones_cnt + 1;
            RImplementation.shader_option_skinning(2);
        }
        else
        {
            // software
            crc = crc32(data->pointer(), size);
            Vertices2W.create(crc, dwVertCount, (vertBoned2W*)data->pointer());
            RImplementation.shader_option_skinning(-1);
        }
    }
    break;
    case OGF_VERTEXFORMAT_FVF_3L: // 3-Link
    case 3:
    {
        size = dwVertCount * sizeof(vertBoned3W);
        vertBoned3W* pVO = (vertBoned3W*)data->pointer();

        for (it = 0; it < dwVertCount; ++it)
        {
            const vertBoned3W& VB = pVO[it];
            for (int i = 0; i < 3; ++i)
            {
                sw_bones_cnt = _max(sw_bones_cnt, VB.m[i]);

                if (bids.end() == std::find(bids.begin(), bids.end(), VB.m[i]))
                    bids.push_back(VB.m[i]);
            }
        }
        //.			R_ASSERT(sw_bones_cnt<=hw_bones_cnt);
        if ((sw_bones_cnt <= hw_bones_cnt))
        {
            RenderMode = RImplementation.m_hq_skinning ? RM_SKINNING_3B_HQ : RM_SKINNING_3B;
            RMS_bonecount = sw_bones_cnt + 1;
            RImplementation.shader_option_skinning(3);
        }
        else
        {
            crc = crc32(data->pointer(), size);
            Vertices3W.create(crc, dwVertCount, (vertBoned3W*)data->pointer());
            RImplementation.shader_option_skinning(-1);
        }
    }
    break;
    case OGF_VERTEXFORMAT_FVF_4L: // 4-Link
    case 4:
    {
        size = dwVertCount * sizeof(vertBoned4W);
        vertBoned4W* pVO = (vertBoned4W*)data->pointer();

        for (it = 0; it < dwVertCount; ++it)
        {
            const vertBoned4W& VB = pVO[it];

            for (int i = 0; i < 4; ++i)
            {
                sw_bones_cnt = _max(sw_bones_cnt, VB.m[i]);

                if (bids.end() == std::find(bids.begin(), bids.end(), VB.m[i]))
                    bids.push_back(VB.m[i]);
            }
        }
        //.			R_ASSERT(sw_bones_cnt<=hw_bones_cnt);
        if (sw_bones_cnt <= hw_bones_cnt)
        {
            RenderMode = RImplementation.m_hq_skinning ? RM_SKINNING_4B_HQ : RM_SKINNING_4B;
            RMS_bonecount = sw_bones_cnt + 1;
            RImplementation.shader_option_skinning(4);
        }
        else
        {
            crc = crc32(data->pointer(), size);
            Vertices4W.create(crc, dwVertCount, (vertBoned4W*)data->pointer());
            RImplementation.shader_option_skinning(-1);
        }
    }
    break;
    default: xrDebug::Fatal(DEBUG_INFO, "Invalid vertex type in skinned model '%s'", N); break;
    }

    // Look at single bone case in the switch above
    const size_t count = RImplementation.o.ffp ? 0 : 1;

    if (bids.size() > count)
    {
        crc = crc32(&*bids.begin(), bids.size() * sizeof(u16));
        BonesUsed.create(crc, bids.size(), &*bids.begin());
    }
}

BOOL CSkeletonX::has_visible_bones()
{
    if (RM_SINGLE == RenderMode || RM_SINGLE_HQ == RenderMode)
    {
        return Parent->LL_GetBoneVisible((u16)RMS_boneid);
    }

    for (u32 it = 0; it < BonesUsed.size(); it++)
        if (Parent->LL_GetBoneVisible(BonesUsed[it]))
        {
            return TRUE;
        }
    return FALSE;
}

void get_pos_bones(const vertBoned1W& v, Fvector& p, CKinematics* Parent)
{
    const Fmatrix& xform = Parent->LL_GetBoneInstance((u16)v.matrix).mRenderTransform;
    xform.transform_tiny(p, v.P);
}

void get_pos_bones(const vertBoned2W& vert, Fvector& p, CKinematics* Parent)
{
    Fvector P0, P1;

    Fmatrix& xform0 = Parent->LL_GetBoneInstance(vert.matrix0).mRenderTransform;
    Fmatrix& xform1 = Parent->LL_GetBoneInstance(vert.matrix1).mRenderTransform;
    xform0.transform_tiny(P0, vert.P);
    xform1.transform_tiny(P1, vert.P);
    p.lerp(P0, P1, vert.w);
}

void get_pos_bones(const vertBoned3W& vert, Fvector& p, CKinematics* Parent)
{
    Fmatrix& M0 = Parent->LL_GetBoneInstance(vert.m[0]).mRenderTransform;
    Fmatrix& M1 = Parent->LL_GetBoneInstance(vert.m[1]).mRenderTransform;
    Fmatrix& M2 = Parent->LL_GetBoneInstance(vert.m[2]).mRenderTransform;

    Fvector P0, P1, P2;
    M0.transform_tiny(P0, vert.P);
    P0.mul(vert.w[0]);
    M1.transform_tiny(P1, vert.P);
    P1.mul(vert.w[1]);
    M2.transform_tiny(P2, vert.P);
    P2.mul(1.0f - vert.w[0] - vert.w[1]);

    p = P0;
    p.add(P1);
    p.add(P2);
}
void get_pos_bones(const vertBoned4W& vert, Fvector& p, CKinematics* Parent)
{
    Fmatrix& M0 = Parent->LL_GetBoneInstance(vert.m[0]).mRenderTransform;
    Fmatrix& M1 = Parent->LL_GetBoneInstance(vert.m[1]).mRenderTransform;
    Fmatrix& M2 = Parent->LL_GetBoneInstance(vert.m[2]).mRenderTransform;
    Fmatrix& M3 = Parent->LL_GetBoneInstance(vert.m[3]).mRenderTransform;

    Fvector P0, P1, P2, P3;
    M0.transform_tiny(P0, vert.P);
    P0.mul(vert.w[0]);
    M1.transform_tiny(P1, vert.P);
    P1.mul(vert.w[1]);
    M2.transform_tiny(P2, vert.P);
    P2.mul(vert.w[2]);
    M3.transform_tiny(P3, vert.P);
    P3.mul(1.0f - vert.w[0] - vert.w[1] - vert.w[2]);

    p = P0;
    p.add(P1);
    p.add(P2);
    p.add(P3);
}

//-----------------------------------------------------------------------------------------------------
// Wallmarks
//-----------------------------------------------------------------------------------------------------

BOOL CSkeletonX::_PickBoneSoft1W(IKinematics::pick_result& r, float dist, const Fvector& S, const Fvector& D,
    u16* indices, CBoneData::FacesVec& faces)
{
    return pick_bone<vertBoned1W>(Vertices1W, Parent, r, dist, S, D, indices, faces);
}

BOOL CSkeletonX::_PickBoneSoft2W(IKinematics::pick_result& r, float dist, const Fvector& S, const Fvector& D,
    u16* indices, CBoneData::FacesVec& faces)
{
    return pick_bone<vertBoned2W>(Vertices2W, Parent, r, dist, S, D, indices, faces);
}

BOOL CSkeletonX::_PickBoneSoft3W(IKinematics::pick_result& r, float dist, const Fvector& S, const Fvector& D,
    u16* indices, CBoneData::FacesVec& faces)
{
    return pick_bone<vertBoned3W>(Vertices3W, Parent, r, dist, S, D, indices, faces);
}

BOOL CSkeletonX::_PickBoneSoft4W(IKinematics::pick_result& r, float dist, const Fvector& S, const Fvector& D,
    u16* indices, CBoneData::FacesVec& faces)
{
    return pick_bone<vertBoned4W>(Vertices4W, Parent, r, dist, S, D, indices, faces);
}
/*
BOOL	CSkeletonX::_PickBoneSoft1W	(Fvector& normal, float& dist, const Fvector& S, const Fvector& D, u16* indices,
CBoneData::FacesVec& faces)
{
    VERIFY				(*Vertices1W);
    bool intersect		= FALSE;
    for (CBoneData::auto it=faces.begin(); it!=faces.end(); it++){
        Fvector			p[3];
        u32 idx			= (*it)*3;
        for (u32 k=0; k<3; k++){
            vertBoned1W& vert		= Vertices1W[indices[idx+k]];
            get_pos_bones(vert, p[k], Parent);
        }
        float u,v,range	= flt_max;
        if (CDB::TestRayTri(S,D,p,u,v,range,true)&&(range<dist)){
            normal.mknormal(p[0],p[1],p[2]);
            dist		= range;
            intersect	= TRUE;
        }
    }
    return intersect;
}

BOOL CSkeletonX::_PickBoneSoft2W	(Fvector& normal, float& dist, const Fvector& S, const Fvector& D, u16* indices,
CBoneData::FacesVec& faces)
{
    VERIFY				(*Vertices2W);
    bool intersect		= FALSE;
    for (CBoneData::auto it=faces.begin(); it!=faces.end(); it++){
        Fvector			p[3];
        u32 idx			= (*it)*3;
        for (u32 k=0; k<3; k++){
            vertBoned2W& vert		= Vertices2W[indices[idx+k]];
            get_pos_bones(vert, p[k], Parent);
        }
        float u,v,range	= flt_max;
        if (CDB::TestRayTri(S,D,p,u,v,range,true)&&(range<dist)){
            normal.mknormal(p[0],p[1],p[2]);
            dist		= range;
            intersect	= TRUE;
        }
    }
    return intersect;
}
*/
// Fill Vertices
void CSkeletonX::_FillVerticesSoft1W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
                                     u16* indices, CBoneData::FacesVec& faces)
{
    VERIFY(*Vertices1W);
    for (auto it = faces.begin(); it != faces.end(); ++it)
    {
        Fvector p[3];
        u32 idx = (*it) * 3;
        CSkeletonWallmark::WMFace F;
        for (u32 k = 0; k < 3; k++)
        {
            vertBoned1W& vert = Vertices1W[indices[idx + k]];
            F.bone_id[k][0] = (u16)vert.matrix;
            F.bone_id[k][1] = F.bone_id[k][0];
            F.bone_id[k][2] = F.bone_id[k][0];
            F.bone_id[k][3] = F.bone_id[k][0];
            F.weight[k][0] = 0.f;
            F.weight[k][1] = 0.f;
            F.weight[k][2] = 0.f;

            const Fmatrix& xform = Parent->LL_GetBoneInstance(F.bone_id[k][0]).mRenderTransform;
            F.vert[k].set(vert.P);
            xform.transform_tiny(p[k], F.vert[k]);
        }
        Fvector test_normal;
        test_normal.mknormal(p[0], p[1], p[2]);
        float cosa = test_normal.dotproduct(normal);
        if (cosa < EPS)
            continue;
        if (CDB::TestSphereTri(wm.ContactPoint(), size, p))
        {
            Fvector UV;
            for (u32 k = 0; k < 3; k++)
            {
                Fvector2& uv = F.uv[k];
                view.transform_tiny(UV, p[k]);
                uv.x = (1 + UV.x) * .5f;
                uv.y = (1 - UV.y) * .5f;
            }
            wm.m_Faces.push_back(F);
        }
    }
}

void CSkeletonX::_FillVerticesSoft2W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
                                     u16* indices, CBoneData::FacesVec& faces)
{
    VERIFY(*Vertices2W);
    for (auto it = faces.begin(); it != faces.end(); ++it)
    {
        Fvector p[3];
        u32 idx = (*it) * 3;
        CSkeletonWallmark::WMFace F;
        for (u32 k = 0; k < 3; k++)
        {
            Fvector P0, P1;

            vertBoned2W& vert = Vertices2W[indices[idx + k]];
            F.bone_id[k][0] = vert.matrix0;
            F.bone_id[k][1] = vert.matrix1;
            F.bone_id[k][2] = F.bone_id[k][1];
            F.bone_id[k][3] = F.bone_id[k][1];
            F.weight[k][0] = vert.w;
            F.weight[k][1] = 0.f;
            F.weight[k][2] = 0.f;

            Fmatrix& xform0 = Parent->LL_GetBoneInstance(F.bone_id[k][0]).mRenderTransform;
            Fmatrix& xform1 = Parent->LL_GetBoneInstance(F.bone_id[k][1]).mRenderTransform;
            F.vert[k].set(vert.P);
            xform0.transform_tiny(P0, F.vert[k]);
            xform1.transform_tiny(P1, F.vert[k]);
            p[k].lerp(P0, P1, F.weight[k][0]);
        }
        Fvector test_normal;
        test_normal.mknormal(p[0], p[1], p[2]);
        float cosa = test_normal.dotproduct(normal);
        if (cosa < EPS)
            continue;
        if (CDB::TestSphereTri(wm.ContactPoint(), size, p))
        {
            Fvector UV;
            for (u32 k = 0; k < 3; k++)
            {
                Fvector2& uv = F.uv[k];
                view.transform_tiny(UV, p[k]);
                uv.x = (1 + UV.x) * .5f;
                uv.y = (1 - UV.y) * .5f;
            }
            wm.m_Faces.push_back(F);
        }
    }
}

void CSkeletonX::_FillVerticesSoft3W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
                                     u16* indices, CBoneData::FacesVec& faces)
{
    VERIFY(*Vertices3W);
    for (auto it = faces.begin(); it != faces.end(); ++it)
    {
        Fvector p[3];
        u32 idx = *it * 3;
        CSkeletonWallmark::WMFace F;

        for (u32 k = 0; k < 3; k++)
        {
            const vertBoned3W& vert = Vertices3W[indices[idx + k]];
            F.bone_id[k][0] = vert.m[0];
            F.bone_id[k][1] = vert.m[1];
            F.bone_id[k][2] = vert.m[2];
            F.bone_id[k][3] = F.bone_id[k][2];
            F.weight[k][0] = vert.w[0];
            F.weight[k][1] = vert.w[1];
            F.weight[k][2] = 0.f;
            vert.get_pos(F.vert[k]);
            get_pos_bones(vert, p[k], Parent);
        }
        Fvector test_normal;
        test_normal.mknormal(p[0], p[1], p[2]);
        float cosa = test_normal.dotproduct(normal);
        if (cosa < EPS)
            continue;

        if (CDB::TestSphereTri(wm.ContactPoint(), size, p))
        {
            Fvector UV;
            for (u32 k = 0; k < 3; k++)
            {
                Fvector2& uv = F.uv[k];
                view.transform_tiny(UV, p[k]);
                uv.x = (1 + UV.x) * .5f;
                uv.y = (1 - UV.y) * .5f;
            }
            wm.m_Faces.push_back(F);
        }
    }
}

void CSkeletonX::_FillVerticesSoft4W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
                                     u16* indices, CBoneData::FacesVec& faces)
{
    VERIFY(*Vertices4W);
    for (auto it = faces.begin(); it != faces.end(); ++it)
    {
        Fvector p[3];
        u32 idx = *it * 3;
        CSkeletonWallmark::WMFace F;

        for (u32 k = 0; k < 3; k++)
        {
            const vertBoned4W& vert = Vertices4W[indices[idx + k]];
            F.bone_id[k][0] = vert.m[0];
            F.bone_id[k][1] = vert.m[1];
            F.bone_id[k][2] = vert.m[2];
            F.bone_id[k][3] = vert.m[3];
            F.weight[k][0] = vert.w[0];
            F.weight[k][1] = vert.w[1];
            F.weight[k][2] = vert.w[2];
            vert.get_pos(F.vert[k]);
            get_pos_bones(vert, p[k], Parent);
        }
        Fvector test_normal;
        test_normal.mknormal(p[0], p[1], p[2]);
        float cosa = test_normal.dotproduct(normal);
        if (cosa < EPS)
            continue;

        if (CDB::TestSphereTri(wm.ContactPoint(), size, p))
        {
            Fvector UV;
            for (u32 k = 0; k < 3; k++)
            {
                Fvector2& uv = F.uv[k];
                view.transform_tiny(UV, p[k]);
                uv.x = (1 + UV.x) * .5f;
                uv.y = (1 - UV.y) * .5f;
            }
            wm.m_Faces.push_back(F);
        }
    }
}
} // namespace xray::render::RENDER_NAMESPACE
