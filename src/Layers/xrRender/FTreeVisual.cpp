#include "stdafx.h"

#include "xrEngine/IGame_Persistent.h"
#include "xrEngine/IGame_Level.h"
#include "xrEngine/Environment.h"
#include "xrCore/FMesh.hpp"
#include "FTreeVisual.h"
#include "Common/OGF_GContainer_Vertices.hpp"
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
#include "copvr/tree_upload.hpp"
#include "copvr/stereo_camera.hpp"
#include "copvr/world_leaf.hpp"
#include "copvr/leaf_cones.hpp"
#include "copvr/leaf_packets.hpp"
#include "copvr/r8.hpp"
#include "copvr/terrain_occlusion_level.hpp"
#include <map>
#include "copvr/gl_submit_api.hpp"
#endif

namespace xray::render::RENDER_NAMESPACE
{
shared_str m_xform;
shared_str m_xform_v;
shared_str c_consts;
shared_str c_wave;
shared_str c_wind;
shared_str c_c_bias;
shared_str c_c_scale;
shared_str c_c_sun;

FTreeVisual::FTreeVisual(void) {}
FTreeVisual::~FTreeVisual(void) {}
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
bool FTreeVisual::cacheWorldLeaves()
{
    return copvr::worldleaf::linkedPrograms && HW.BaseVertexDrawSupported;
}

bool FTreeVisual::retainTreeVertices(const VertexElement* format)
{
    return cacheWorldLeaves() && dcl_equal(format,mu_model_decl);
}

bool FTreeVisual::worldLeafReady() const
{
    if (!leafGeometry || leafScale!=ps_r__Tree_SBC) return false;
    if (Type==MT_TREE_PM)
        return static_cast<const FTreeVisual_PM*>(this)->worldLeafWindowsValid();
    return Type==MT_TREE_ST;
}

namespace cones = copvr::leafcones;
struct LeafConeTable
{
    cones::Mesh mesh;
    std::shared_ptr<IndexStagingBuffer> buffer;
    std::shared_ptr<copvr::leafpackets::Pages> packets;
    unsigned subpixelBits{};
};
struct LeafConePlacement
{
    std::shared_ptr<LeafConeTable> table;
    cones::Transform transform;
    copvr::terrainocclusion::Bounds bounds{};
    bool bounded{};
    GLuint packetVAO{};
};

bool FTreeVisual::retainLeafIndices()
{
    // Do not discard an index copy requested by an independent experiment.
    static const bool requested = copvr::terrainocclusion::option(Core.Params,"-copvr_leaf_cones") &&
        !std::strstr(Core.Params,"-copvr_material_packets") && !std::strstr(Core.Params,"-copvr_render_suite") &&
        !std::strstr(Core.Params,"-copvr_solid_depth") && !std::strstr(Core.Params,"-copvr_packed_tree");
    return requested && cacheWorldLeaves();
}

static bool captureLeafConeEye(cones::Eye& target,const copvr::stereo::Camera& camera)
{
    const auto& p=camera.project;
    const auto& m=camera.view;
    if (!(p._12==0.f && p._13==0.f && p._14==0.f && p._21==0.f && p._23==0.f && p._24==0.f &&
          p._34==1.f && p._41==0.f && p._42==0.f && p._44==0.f && p._33>1.f && p._43<0.f &&
          m._14==0.f && m._24==0.f && m._34==0.f && m._44==1.f))
        return false;
    const auto& c=camera.position;
    const cones::V origin{c.x,c.y,c.z}, x{m._11,m._21,m._31}, y{m._12,m._22,m._32}, z{m._13,m._23,m._33};
    if (!(std::abs(dot(x,origin)+m._41)<.0004 && std::abs(dot(y,origin)+m._42)<.0004 &&
          std::abs(dot(z,origin)+m._43)<.0004))
        return false;
    return target.make(origin,x,y,z,p._11,p._22,p._31,p._32,-double(p._43)/p._33,
        -double(p._43)/(double(p._33)-1.),Device.dwWidth,Device.dwHeight);
}

struct LeafConeFrame
{
    cones::Frame sample;
    u32 frame=u32(-1),draws{},filtered{},triangles{},removed{};
    bool measure{};
    void begin(unsigned bits)
    {
        if (frame==Device.dwFrame) return;
        if (measure && draws)
            Msg("* CoPVR XR_LEAF_CONES frame=%u draws=%u selected=%u triangles=%u removed=%u",
                frame,draws,filtered,triangles,removed);
        frame=Device.dwFrame;
        static const bool pace=copvr::terrainocclusion::option(Core.Params,"-copvr_pace_stats");
        measure=pace && frame%300==0;
        draws=filtered=triangles=removed=0;
        sample.ready=false;
        if (!copvr::stereo::active || copvr::stereo::frame!=frame || !g_pGamePersistent ||
            !captureLeafConeEye(sample.eyes[0],copvr::stereo::cameras[0]) ||
            !captureLeafConeEye(sample.eyes[1],copvr::stereo::cameras[1])) return;
        const auto& env=g_pGamePersistent->Environment().CurrentEnv;
        if (!(std::abs(env.m_fTreeRotation)>.001f && std::isfinite(env.m_fTreeSpeed) &&
              std::isfinite(env.m_fTreeWave.x) && std::isfinite(env.m_fTreeWave.y) &&
              std::isfinite(env.m_fTreeWave.z) && std::isfinite(Device.fTimeGlobal))) return;
        sample.enable(env.m_fTreeAmplitude,bits);
    }
};
static LeafConeFrame leafConeFrame;


void FTreeVisual::prepareWorldLeaves(const xr_vector<dxRender_Visual*>& visuals)
{
    using namespace copvr::worldleaf;
    constexpr VertexElement layout[]={
        {0, 0,D3DDECLTYPE_FLOAT4,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_POSITION,0},
        {0,16,D3DDECLTYPE_FLOAT4,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_NORMAL,0},
        {0,32,D3DDECLTYPE_SHORT4,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_TEXCOORD,0},
        D3DDECL_END()
    };
    constexpr u32 limit=(64u*1024u*1024u)/sizeof(World);
    constexpr u32 pageLimit=65535;
    const auto flat=[](const FTreeVisual& tree)
    {
        if (!tree.shader) return false;
        for (u32 slot=0;slot<2;++slot)
        {
            const auto& element=tree.shader->E[slot];
            if (!element || element->passes.size()!=1) continue;
            const auto& pass=element->passes[0];
            if (pass && pass->pp && !std::strcmp(pass->pp->cName.c_str(),flatPass)) return true;
        }
        return false;
    };
    xr_vector<FTreeVisual*> page;
    std::shared_ptr<copvr::leafpackets::Pages> packets;
    u32 count=0,total=0,pages=0,cached=0;
    const auto flush=[&]()
    {
        if (!count) return true;
        const auto bytes=count*sizeof(World);
        auto buffer=std::make_shared<VertexStagingBuffer>();
        buffer->Create(bytes);
        auto* output=static_cast<World*>(buffer->Map());
        u32 base=0;
        for (auto* tree:page)
        {
            auto* input=static_cast<const u8*>(tree->p_rm_Vertices->Map(
                tree->vBase*sizeof(Packed),tree->vCount*sizeof(Packed),true));
            float model[12];
            copvr::treeupload::columns<3>(model,tree->xform.m);
            float factor=ps_r__Tree_SBC;
            factor*=1.3333f;
            const float scale=factor*tree->c_scale.hemi, bias=factor*tree->c_bias.hemi;
            tree->leafBase=base;
            tree->leafScale=ps_r__Tree_SBC;
            for (u32 i=0;i<tree->vCount;++i)
            {
                Packed packed;
                std::memcpy(&packed,input+i*sizeof(Packed),sizeof(Packed));
                output[base++]=expand(packed,model,scale,bias);
            }
            if (tree->leafCones && copvr::terrainocclusion::level.screens)
            {
                // Bound the exact uploaded positions of ALL windows. The
                // height driving the wave is relative to the object origin.
                namespace occ = copvr::terrainocclusion;
                occ::Box box;
                bool valid=true;
                for (u32 i=tree->leafBase;i<base;++i)
                {
                    const auto& v=output[i];
                    const auto& p=v.position;
                    const occ::Point at{p[0],p[1],p[2]};
                    const float swing=.008f*1.001f*std::abs(p[1]-p[3])*
                        float(std::abs(int(v.uv[2])))/float(FTreeVisual_quant)+.002f;
                    if (!(occ::bounded(at,1200.f) && swing<8.f)) { valid=false; break; }
                    const occ::Point pad{swing,0,swing};
                    box.add(at-pad);box.add(at+pad);
                }
                tree->leafCones->bounded=valid;
                if (valid) tree->leafCones->bounds=box.bounds();
            }
            tree->p_rm_Vertices->Unmap(false);
        }
        buffer->Unmap(true);
        if (!buffer->IsValid()) return false;
        // Verify allocation on the GL owner once per page during load.
        // A failed page has no published geometry. All draws still have
        // their original meshes and can fall back as a whole material run.
        struct Check
        {
            VertexStagingBuffer* buffer;
            size_t size;
            copvr::leafpackets::Pages* packets;
            GLuint vao{};
        } check{buffer.get(),0,packets.get()};
        copvr_gl_submit_invoke([](void* data){
            auto& c=*static_cast<Check*>(data);
            c.size=c.buffer->GetVideoMemoryUsage();
            if (c.packets && c.size==c.buffer->packet_storage_bytes())
                c.vao=c.packets->createVAO(c.buffer->GetBufferHandle());
        },&check);
        if (check.size!=bytes) return false;
        if (check.vao) packets->vertices[packets->count-1]=buffer;
        for (auto* tree:page)
        {
            tree->leafBuffer=buffer;
            tree->leafGeometry.create(layout,*buffer,tree->leafCones ? *tree->leafCones->table->buffer : *tree->p_rm_Indices);
            if (tree->leafCones) tree->leafCones->packetVAO=check.vao;
        }
        cached+=u32(page.size());
        total+=count;
        ++pages;
        page.clear();
        count=0;
        return true;
    };
    bool ok=true;
    struct Placement { FTreeVisual* tree; unsigned key; };
    xr_vector<Placement> eligible;
    for (auto* visual:visuals)
    {
        if (visual->Type!=MT_TREE_ST && visual->Type!=MT_TREE_PM) continue;
        auto* tree=static_cast<FTreeVisual*>(visual);
        if (!tree->rm_geom || !tree->rm_geom->dcl || !tree->p_rm_Vertices ||
            !tree->p_rm_Indices || !tree->vCount || tree->vCount>pageLimit ||
            tree->rm_geom.stride()!=sizeof(Packed) ||
            !retainTreeVertices(tree->rm_geom->dcl->dcl_code.data()) || !flat(*tree)) continue;
        const auto available=tree->p_rm_Vertices->GetSystemMemoryUsage()/sizeof(Packed);
        if (tree->vBase>available || tree->vCount>available-tree->vBase) continue;
        eligible.push_back({tree,cellKey(tree->xform._41,tree->xform._43)});
    }
    // This changes placement in the auxiliary buffer only, never submission
    // order. Keep the same material together to limit VAO switches.
    if (retainLeafIndices())
    {
        // Tables are per source geometry, shared by all its placements and
        // all its overlapping slide windows. Section 0 is an exact copy.
        constexpr std::size_t maxIndices=(8u*1024u*1024u)/sizeof(u16);
        constexpr std::size_t maxWindows=4096;
        constexpr unsigned variants=73;
        using Key=std::array<std::uintptr_t,7>;
        std::map<Key,std::shared_ptr<LeafConeTable>> tables;
        std::vector<u16> filtered;
        filtered.reserve(maxIndices);
        auto ib=std::make_shared<IndexStagingBuffer>();
        unsigned prepared=0;
        std::size_t windowCount=0;
        for (auto& placement:eligible)
        {
            auto* t=placement.tree;
            const auto* source=t->p_rm_Indices->retained_indices();
            if (!source || !t->iCount || t->iCount>maxIndices/variants)continue;
            const auto available=t->p_rm_Indices->GetSystemMemoryUsage()/sizeof(u16);
            if(t->iBase>available||t->iCount>available-t->iBase)continue;
            const bool progressive=t->Type==MT_TREE_PM;
            const auto* sw=progressive ? static_cast<FTreeVisual_PM*>(t)->leafSlides() : nullptr;
            if(progressive && (!sw||!sw->sw||!sw->count||sw->count>1024))continue;
            const Key key{reinterpret_cast<std::uintptr_t>(t->p_rm_Vertices), t->vBase,t->vCount,
                          reinterpret_cast<std::uintptr_t>(t->p_rm_Indices), t->iBase,t->iCount,
                          reinterpret_cast<std::uintptr_t>(sw)};
            auto& table=tables[key];
            if (!table)
            {
                const auto n=sw ? sw->count : 1u;
                if (windowCount+n>maxWindows || filtered.size()+std::size_t(t->iCount)*variants>maxIndices)continue;
                std::vector<cones::Window> lods;
                bool valid=true;
                if (sw) for (unsigned i=0;i<n;++i)
                {
                    const auto& step=sw->sw[i];
                    if(step.num_verts>t->vCount){valid=false;break;}
                    lods.push_back({step.offset,u32(step.num_tris)*3u});
                }
                else lods.push_back({0,t->iCount});
                if(!valid)continue;
                auto candidate=std::make_shared<LeafConeTable>();
                const auto* input=static_cast<const Packed*>(t->p_rm_Vertices->Map(
                    t->vBase*sizeof(Packed),t->vCount*sizeof(Packed),true));
                const auto prior=filtered.size();
                const bool built=candidate->mesh.build(input,t->vCount,source+t->iBase,t->iCount,
                                                        lods.data(),unsigned(lods.size()),filtered);
                t->p_rm_Vertices->Unmap(false);
                if (!built || filtered.size()>maxIndices)
                {
                    filtered.resize(prior);
                    continue;
                }
                windowCount+=n;
                candidate->buffer=ib;
                table=std::move(candidate);
            }
            const auto& m=t->xform;
            const auto local=table->mesh.placement({m._11,m._12,m._13},{m._21,m._22,m._23},
                {m._31,m._32,m._33},{m._41,m._42,m._43});
            if(!local.inverse)continue;
            t->leafCones=std::make_shared<LeafConePlacement>(LeafConePlacement{table,local});
            ++prepared;
        }
        const std::size_t bytes=filtered.size()*sizeof(u16);
        const bool streaming=copvr::r8::mode()!=copvr::r8::Mode::off;
        struct Check { IndexStagingBuffer* buffer; std::size_t bytes{}; GLint bits{}; } check{ib.get()};
        if (prepared && bytes)
        {
            ib->Create(bytes,streaming);
            std::memcpy(ib->Map(),filtered.data(),bytes);
            ib->Unmap(true);
            if(ib->IsValid())copvr_gl_submit_invoke([](void* data){
                auto& c=*static_cast<Check*>(data);
                c.bytes=c.buffer->GetVideoMemoryUsage();
                glGetIntegerv(GL_SUBPIXEL_BITS,&c.bits);
            },&check);
        }
        const bool valid=prepared && check.bytes==bytes && check.bits>=4 && check.bits<=32;
        if (valid)
        {
            if (streaming && ib->retained_indices())
            {
                packets=std::make_shared<copvr::leafpackets::Pages>();
                copvr_gl_submit_invoke([](void* data){
                    auto& p=*static_cast<copvr::leafpackets::Pages*>(data);
                    p.store.create(p.maxIndices);
                },packets.get());
                if (packets->store.buffer)
                {
                    packets->indices=ib;
                    packets->source=ib->retained_indices();
                    packets->size=unsigned(filtered.size());
                }
                else
                {
                    packets.reset();
                    ib->DiscardHostBuffer();
                }
            }
            for(auto& row:tables)if(row.second)
            {
                row.second->subpixelBits=unsigned(check.bits);
                row.second->packets=packets;
            }
            if(copvr::terrainocclusion::level.screens)
                copvr::terrainocclusion::level.subpixelBits=unsigned(check.bits);
        }
        else for(auto& placement:eligible)placement.tree->leafCones.reset();
        leafConeFrame=LeafConeFrame{};
        Msg("* CoPVR leaf cones: accepted=%u windows=%u bytes=%u subpixel=%d ready=%d",
            prepared,unsigned(windowCount),unsigned(bytes),check.bits,int(valid));
    }

    std::stable_sort(eligible.begin(),eligible.end(),[](const Placement& a,const Placement& b){
        if (a.tree->shader._get()!=b.tree->shader._get())
            return std::less<const void*>{}(a.tree->shader._get(),b.tree->shader._get());
        return a.key<b.key;
    });
    for (const auto& placement:eligible)
    {
        auto* tree=placement.tree;
        if (total+count+tree->vCount>limit) break;
        if (count+tree->vCount>pageLimit && !flush()) { ok=false; break; }
        page.push_back(tree);
        count+=tree->vCount;
    }
    if (ok) ok=flush();
    Msg("* CoPVR world leaves: cached=%u pages=%u bytes=%u allocation_ok=%u stream_pages=%u",
        cached,pages,total*u32(sizeof(World)),unsigned(ok),packets?packets->count:0u);
}

void FTreeVisual::renderWorldLeaf(CBackend& cmd_list,float lod,unsigned eyeMask,copvr::terrainocclusion::Run* terrain,
    copvr::leafpackets::Run* packets)
{
    u32 first=iBase,vertices=vCount,primitives=dwPrimitives,selected=0;
    if (Type==MT_TREE_PM)
    {
        auto* pm=static_cast<FTreeVisual_PM*>(this);
        const bool valid=pm->stereo_stream_range(lod,first,vertices,primitives,selected);
        VERIFY(valid);
        if (!valid) return;
        pm->restore_stereo_lod_state(selected);
    }
    if (leafCones)
    {
        const auto& table=*leafCones->table;
        auto& current=leafConeFrame;
        current.begin(table.subpixelBits);
        const auto dir=cmd_list.get_CullMode()==CULL_CCW && copvr::stereo::active &&
            copvr::stereo::frame==Device.dwFrame ? table.mesh.choose(leafCones->transform,current.sample) : 0u;
        const auto range=table.mesh.get(dir,selected);
        if(current.measure)
        {
            ++current.draws;
            current.filtered+=unsigned(range.count<primitives*3u);
            current.triangles+=primitives;
            current.removed+=primitives-range.count/3u;
        }
        first=range.first;
        primitives=range.count/3u;
        if (!primitives) return;
        // The PM state and original index-window accounting above still run
        // when an already drawn foreground surface covers the entire tree.
        if (terrain && leafCones->bounded && current.sample.ready && current.sample.amplitude<=.008 &&
            copvr::stereo::active && copvr::stereo::frame==Device.dwFrame &&
            terrain->hidden(leafCones->bounds,eyeMask,primitives)) return;
    }

    if (packets && packets->append(cmd_list,g_boundVertexArray,
        leafCones?leafCones->table->packets.get():nullptr,leafCones?leafCones->packetVAO:0u,
        first,primitives*3u,leafBase,vertices,eyeMask))
    {
        cmd_list.stat.r.s_flora.add(vertices);
        return;
    }
    cmd_list.set_Geometry(leafGeometry);
    cmd_list.Render(D3DPT_TRIANGLELIST,leafBase,0,vertices,first,primitives);
    cmd_list.stat.r.s_flora.add(vertices);
}
#endif
void FTreeVisual::Release() { dxRender_Visual::Release(); }
void FTreeVisual::Load(const char* N, IReader* data, u32 dwFlags)
{
    dxRender_Visual::Load(N, data, dwFlags);

    const VertexElement* vFormat = nullptr;

    // read vertices
    R_ASSERT(data->find_chunk(OGF_GCONTAINER));
    {
        // verts
        u32 ID = data->r_u32();
        vBase = data->r_u32();
        vCount = data->r_u32();
        vFormat = RImplementation.getVB_Format(ID);

        VERIFY(nullptr == p_rm_Vertices);
        p_rm_Vertices = RImplementation.getVB(ID);
        p_rm_Vertices->AddRef();

        // indices
        dwPrimitives = 0;
        ID = data->r_u32();
        iBase = data->r_u32();
        iCount = data->r_u32();
        dwPrimitives = iCount / 3;

        VERIFY(nullptr == p_rm_Indices);
        p_rm_Indices = RImplementation.getIB(ID);
        p_rm_Indices->AddRef();
    }

    // load tree-def
    R_ASSERT(data->find_chunk(OGF_TREEDEF2));
    {
        data->r(&xform, sizeof(xform));
        data->r(&c_scale, sizeof(c_scale));
        c_scale.rgb.mul(.5f);
        c_scale.hemi *= .5f;
        c_scale.sun *= .5f;
        data->r(&c_bias, sizeof(c_bias));
        c_bias.rgb.mul(.5f);
        c_bias.hemi *= .5f;
        c_bias.sun *= .5f;
        // Msg				("hemi[%f / %f], sun[%f / %f]",c_scale.hemi,c_bias.hemi,c_scale.sun,c_bias.sun);
    }

    /*if (RImplementation.o.ffp && dcl_equal(vFormat, mu_model_decl_unpacked))
    {
        const size_t vertices_size = vCount * sizeof(mu_model_vert_unpacked);

        const auto new_buffer = xr_new<VertexStagingBuffer>();
        new_buffer->Create(vertices_size);

        auto vert_new = static_cast<mu_model_vert_unpacked*>(new_buffer->Map());
        const auto vert_orig = static_cast<mu_model_vert_unpacked*>(p_rm_Vertices->Map(vBase, vertices_size, true)); // read-back
        CopyMemory(vert_new, vert_orig, vertices_size);

        for (size_t i = 0; i < vCount; ++i)
        {
            //vert_new->P.mul(xform.j);
            ++vert_new;
        }

        new_buffer->Unmap(true);
        p_rm_Vertices->Unmap(false);
        _RELEASE(p_rm_Vertices);
        p_rm_Vertices = new_buffer;
        vBase = 0;
    }*/

    // Geom
    rm_geom.create(vFormat, *p_rm_Vertices, *p_rm_Indices);

    // Get constants
    m_xform = "m_xform";
    m_xform_v = "m_xform_v";
    c_consts = "consts";
    c_wave = "wave";
    c_wind = "wind";
    c_c_bias = "c_bias";
    c_c_scale = "c_scale";
    c_c_sun = "c_sun";
}

struct FTreeVisual_setup
{
    u32 dwFrame;
    float scale;
    Fvector4 wave;
    Fvector4 wind;

    FTreeVisual_setup(): dwFrame(0), scale(0) {}

    void calculate()
    {
        dwFrame = Device.dwFrame;
        CEnvDescriptor& desc = g_pGamePersistent->Environment().CurrentEnv;

        // Calc wind-vector3, scale
        float tm_rot = PI_MUL_2 * Device.fTimeGlobal / desc.m_fTreeRotation;

        wind.set(_sin(tm_rot), 0, _cos(tm_rot), 0);
        wind.normalize();
        wind.mul(desc.m_fTreeAmplitude); // dir1*amplitude

        scale = 1.f / float(FTreeVisual_quant);

        // setup constants
        wave.set(desc.m_fTreeWave.x, desc.m_fTreeWave.y, desc.m_fTreeWave.z, Device.fTimeGlobal * desc.m_fTreeSpeed); // wave
        wave.div(PI_MUL_2);
    }
};

#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
static bool batchStereoTree(R_tree& tree,R_constant* left,const Fmatrix& leftView,const Fmatrix& rightView,
    const Fmatrix& world,const Fvector4& scale,const Fvector4& bias,const Fvector4& sun)
{
    const auto program=left->pp.program;
    auto valid=[&](const R_constant* c,unsigned type){
        return c && c->destination==RC_dest_all && c->type==RC_float && c->pp.cls==type &&
            c->pp.program==program && c->pp.location<0x7fffffffu;
    };
    auto* right=tree.c_m_xform_v;
    if(!program || !valid(left,RC_3x4) || !valid(right,RC_3x4) || right->pp.location!=left->pp.location+1 ||
        !valid(tree.c_m_xform,RC_3x4) || !valid(tree.c_c_scale,RC_1x4) || !valid(tree.c_c_bias,RC_1x4) ||
        (tree.c_c_sun && !valid(tree.c_c_sun,RC_1x2)))return false;

    // Keep the backend shadow in exactly the same representation as
    // R_constants::set, including the two unused components of c_sun.
    const auto changed=[&](R_constant* c,const auto& value){
        return g_uniformShadow.Update(program,c->pp.location,&value,sizeof(value));
    };
    copvr::treeupload::Batch batch{};
    const bool leftChanged=changed(left,leftView);
    const bool rightChanged=changed(right,rightView);
    if(leftChanged || rightChanged){
        batch.views=int(left->pp.location);
        copvr::treeupload::columns<3>(batch.pair,leftView.m);
        copvr::treeupload::columns<3>(batch.pair+12,rightView.m);
    }
    if(changed(tree.c_m_xform,world)){
        batch.world=int(tree.c_m_xform->pp.location);
        copvr::treeupload::columns<3>(batch.model,world.m);
    }
    const auto copy=[&](R_constant* c,const Fvector4& value,int& location,float (&data)[4]){
        if(c && changed(c,value)){
            location=int(c->pp.location);
            static_assert(sizeof(Fvector4)==sizeof(data));
            std::memcpy(data,&value,sizeof(data));
        }
    };
    copy(tree.c_c_scale,scale,batch.scale,batch.multiplier);
    copy(tree.c_c_bias,bias,batch.bias,batch.offset);
    copy(tree.c_c_sun,sun,batch.sun,batch.sunlight);
    if(tree.uploads.sample){
        ++tree.uploads.batched;
        tree.uploads.packets+=!batch.empty();
        tree.uploads.scalarCalls+=unsigned(leftChanged)+unsigned(rightChanged)+
            unsigned(batch.world>=0)+unsigned(batch.scale>=0)+unsigned(batch.bias>=0)+unsigned(batch.sun>=0);
    }
    if(!batch.empty())copvr::treeupload::submit(batch);
    return true;
}
#endif

void FTreeVisual::Render(CBackend& cmd_list, float /*LOD*/, bool use_fast_geo)
{
    static FTreeVisual_setup tvs;
    if (tvs.dwFrame != Device.dwFrame)
        tvs.calculate();
    float s = ps_r__Tree_SBC;
    bool batched=false;
#if RENDER != R_R1
    Fmatrix xform_v;
    xform_v.mul_43(cmd_list.get_xform_view(), xform);
    s *= 1.3333f;
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
    if(auto* left=cmd_list.tree.stereoLeftView){
        cmd_list.tree.stereoLeftView=nullptr;
        if(cmd_list.tree.uploads.sample)++cmd_list.tree.uploads.candidates;
        Fmatrix leftView;
        leftView.mul_43(copvr::stereo::cameras[0].view,xform);
        batched=batchStereoTree(cmd_list.tree,left,leftView,xform_v,xform,
            {s*c_scale.rgb.x,s*c_scale.rgb.y,s*c_scale.rgb.z,s*c_scale.hemi},
            {s*c_bias.rgb.x,s*c_bias.rgb.y,s*c_bias.rgb.z,s*c_bias.hemi},
            {s*c_scale.sun,s*c_bias.sun,0,0});
        if(!batched)cmd_list.set_c(left,leftView);
    }
#endif
    if(!batched)cmd_list.tree.set_m_xform_v(xform_v);
#endif
    if(!batched)cmd_list.tree.set_m_xform(xform);
    // consts, wave, wind are identical for every tree drawn with this pass in the same frame!
    if (cmd_list.tree.invariants_frame != Device.dwFrame)
    {
        cmd_list.tree.set_consts(tvs.scale, tvs.scale, 0, 0); // consts/scale
        cmd_list.tree.set_wave(tvs.wave); // wave
        cmd_list.tree.set_wind(tvs.wind); // wind
        cmd_list.tree.invariants_frame = Device.dwFrame;
    }
#if RENDER != R_R1
    if(batched)return;
    cmd_list.tree.set_c_scale(s * c_scale.rgb.x, s * c_scale.rgb.y, s * c_scale.rgb.z, s * c_scale.hemi); // scale
    cmd_list.tree.set_c_bias(s * c_bias.rgb.x, s * c_bias.rgb.y, s * c_bias.rgb.z, s * c_bias.hemi); // bias
#else
    const auto& desc = g_pGamePersistent->Environment().CurrentEnv;
    cmd_list.tree.set_c_scale(s * c_scale.rgb.x, s * c_scale.rgb.y, s * c_scale.rgb.z, s * c_scale.hemi); // scale
    cmd_list.tree.set_c_bias(s * c_bias.rgb.x + desc.ambient.x, s * c_bias.rgb.y + desc.ambient.y,
        s * c_bias.rgb.z + desc.ambient.z, s * c_bias.hemi); // bias
#endif
    cmd_list.tree.set_c_sun(s * c_scale.sun, s * c_bias.sun, 0, 0); // sun
}

#ifdef XR_RENDER_GLES
void FTreeVisual::stereo_native_record(float* world,float* scale,float* bias,float* sun) const
{
    for(unsigned row=0;row<4;++row)for(unsigned column=0;column<4;++column)world[row*4+column]=xform.m[row][column];
    float s=ps_r__Tree_SBC;s*=1.3333f;
    scale[0]=s*c_scale.rgb.x;scale[1]=s*c_scale.rgb.y;scale[2]=s*c_scale.rgb.z;scale[3]=s*c_scale.hemi;
    bias[0]=s*c_bias.rgb.x;bias[1]=s*c_bias.rgb.y;bias[2]=s*c_bias.rgb.z;bias[3]=s*c_bias.hemi;
    sun[0]=s*c_scale.sun;sun[1]=s*c_bias.sun;
}
void FTreeVisual::stereo_stream_record(float* data,const Fmatrix& left,const Fmatrix& right,unsigned mask) const
{
    const auto matrix=[](float* out,const Fmatrix& a){
        for(unsigned column=0;column<4;++column){
            for(unsigned row=0;row<3;++row)out[column*4+row]=a.m[column][row];
            out[column*4+3]=0.f;
        }
    };
    matrix(data,xform);
    Fmatrix view;view.mul_43(left,xform);matrix(data+16,view);
    view.mul_43(right,xform);matrix(data+32,view);
    float s=ps_r__Tree_SBC;s*=1.3333f;
    data[48]=s*c_scale.rgb.x;data[49]=s*c_scale.rgb.y;data[50]=s*c_scale.rgb.z;data[51]=s*c_scale.hemi;
    data[52]=s*c_bias.rgb.x;data[53]=s*c_bias.rgb.y;data[54]=s*c_bias.rgb.z;data[55]=s*c_bias.hemi;
    data[56]=s*c_scale.sun;data[57]=s*c_bias.sun;data[58]=float(mask);data[59]=0.f;
}
#endif

#define PCOPY(a) a = pFrom->a
void FTreeVisual::Copy(dxRender_Visual* pSrc)
{
    dxRender_Visual::Copy(pSrc);
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
    leafGeometry.destroy();
    leafBuffer.reset();
    leafCones.reset();
#endif

    FTreeVisual* pFrom = dynamic_cast<FTreeVisual*>(pSrc);

    PCOPY(rm_geom);
    PCOPY(p_rm_Vertices);
    if (p_rm_Vertices)
        p_rm_Vertices->AddRef();
    PCOPY(vBase);
    PCOPY(vCount);
    PCOPY(vStride);
    PCOPY(p_rm_Indices);
    if (p_rm_Indices)
        p_rm_Indices->AddRef();
    PCOPY(iBase);
    PCOPY(iCount);
    PCOPY(dwPrimitives);

    PCOPY(xform);
    PCOPY(c_scale);
    PCOPY(c_bias);
}

//-----------------------------------------------------------------------------------
// Stripified Tree
//-----------------------------------------------------------------------------------
FTreeVisual_ST::FTreeVisual_ST(void) {}
FTreeVisual_ST::~FTreeVisual_ST(void) {}
void FTreeVisual_ST::Release() { inherited::Release(); }
void FTreeVisual_ST::Load(const char* N, IReader* data, u32 dwFlags) { inherited::Load(N, data, dwFlags); }
void FTreeVisual_ST::Render(CBackend& cmd_list, float LOD, bool use_fast_geo)
{
    inherited::Render(cmd_list, LOD, use_fast_geo);
    cmd_list.set_Geometry(rm_geom);
    cmd_list.Render(D3DPT_TRIANGLELIST, vBase, 0, vCount, iBase, dwPrimitives);
    cmd_list.stat.r.s_flora.add(vCount);
}
void FTreeVisual_ST::Copy(dxRender_Visual* pSrc) { inherited::Copy(pSrc); }
//-----------------------------------------------------------------------------------
// Progressive Tree
//-----------------------------------------------------------------------------------
FTreeVisual_PM::FTreeVisual_PM(void)
{
    pSWI = nullptr;
    last_lod = 0;
}
FTreeVisual_PM::~FTreeVisual_PM(void) {}
void FTreeVisual_PM::Release() { inherited::Release(); }
void FTreeVisual_PM::Load(const char* N, IReader* data, u32 dwFlags)
{
    inherited::Load(N, data, dwFlags);
    R_ASSERT(data->find_chunk(OGF_SWICONTAINER));
    {
        u32 ID = data->r_u32();
        pSWI = RImplementation.getSWI(ID);
    }
}
void FTreeVisual_PM::Render(CBackend& cmd_list, float LOD, bool use_fast_geo)
{
    inherited::Render(cmd_list, LOD, use_fast_geo);
    int lod_id = last_lod;
    if (LOD >= 0.f)
    {
        lod_id = iFloor((1.f - LOD) * float(pSWI->count - 1) + 0.5f);
        last_lod = lod_id;
    }
    VERIFY(lod_id >= 0 && lod_id < int(pSWI->count));
    FSlideWindow& SW = pSWI->sw[lod_id];
    cmd_list.set_Geometry(rm_geom);
    cmd_list.Render(D3DPT_TRIANGLELIST, vBase, 0, SW.num_verts, iBase + SW.offset, SW.num_tris);
    cmd_list.stat.r.s_flora.add(SW.num_verts);
}
void FTreeVisual_PM::Copy(dxRender_Visual* pSrc)
{
    inherited::Copy(pSrc);
    FTreeVisual_PM* pFrom = dynamic_cast<FTreeVisual_PM*>(pSrc);
    PCOPY(pSWI);
}
#ifdef XR_RENDER_GLES
bool FTreeVisual_PM::stereo_stream_range(float lod,u32& first,u32& vertices,u32& primitives,u32& selected) const
{
    if(!pSWI||!pSWI->count)return false;
    const auto index=stereo_selected_lod(lod);if(index>=pSWI->count)return false;
    const auto& sw=pSWI->sw[index];first=iBase+sw.offset;vertices=sw.num_verts;primitives=sw.num_tris;selected=index;
    return true;
}
#endif
} // namespace xray::render::RENDER_NAMESPACE
