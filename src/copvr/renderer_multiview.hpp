#pragma once
#include "arch_series.hpp"
#include "arch_depth.hpp"
#include "arch_worker.hpp"
#include "multiview_shader.hpp"
#include "solid_depth_gl.hpp"
#include "stereo_camera.hpp"
#include "material_stereo_plan.hpp"
#include "stereo_alignment.hpp"
#include "stereo_target_views.hpp"
#include "frame_cameras.hpp"
#include "frame_pipeline.hpp"
#include "Layers/xrRender/FProgressive.h"
#include "Layers/xrRender/FTreeVisual.h"
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
#include "terrain_occlusion_level.hpp"
#include "terrain_stream_gl.hpp"
#include "leaf_packets.hpp"
#include "progressive_pairs.hpp"
#include "r8.hpp"
extern "C" int copvr_optics_pass();
#endif
#include "render_pass_order.hpp"
#include "parallel_static.hpp"
#include "renderer_multiview_validation.hpp"
#include "material_packet_indices.hpp"
#include "packed_tree_resources.hpp"
#include "conservative_occlusion.hpp"
#include <cstring>
#include "gl_submit_api.hpp"
#include "perf_ab_experiment.hpp"
#include <iterator>
#include <cmath>

extern "C" void copvr_sync_camera(int);
extern "C" void copvr_set_ui(int, int);

namespace xray::render::RENDER_NAMESPACE
{
extern float r_ssaGLOD_start, r_ssaGLOD_end;
extern thread_local bool copvrDeferGBufferClear;
namespace
{
using namespace R_dsgraph;
struct MaterialRun {SPass* pass{};u32 index{},families{};mapNormalItems* items{};};
struct LodState {
    dxRender_Visual* visual;
    u32 value,type;
    LodState(dxRender_Visual* v,u32 lod,u32 kind):visual(v),value(lod),type(kind){}
    LodState(dxRender_Visual* v,u32 lod):LodState(v,lod,v->Type){}
};
std::vector<MaterialRun> leftRuns,rightRuns;
std::vector<copvr::MaterialStereoStep> materialPlan;
std::vector<copvr::MaterialStereoStep> leafPlan;
std::vector<LodState> initialLods,leftLods,rightLods;
bool treeStreamFaulted{};
unsigned stereoHOMLastRejected{};
bool jointClearFaulted{};
bool jointClearThisFrame{};
bool jointClearRequested()
{
    static const bool enabled=copvr::treestream::flag(Core.Params,"-copvr_joint_clear")||
        copvr::treestream::flag(Core.Params,"-copvr_joint_clear_ab");
    return enabled;
}
void prepareJointTarget(CRenderTarget* target,bool defer)
{
    copvrDeferGBufferClear=defer;
    target->phase_scene_prepare();
    copvrDeferGBufferClear=false;
}
bool useJointClear()
{
    static const bool ab=copvr::treestream::flag(Core.Params,"-copvr_joint_clear_ab");
    if(!jointClearRequested()||jointClearFaulted||!copvr::stereo::active||copvr::stereo::frame!=Device.dwFrame||
       copvr_motion_view_index()!=0||!ps_r2_ls_flags.test(R2FLAG_EXP_SPLIT_SCENE)||ps_r2_ls_flags.test(R2FLAG_ZFILL)||
       !copvr::multiview::requested()||copvr::multiview::alphaRequested()||
       std::strstr(Core.Params,"-copvr_native_primary")||std::strstr(Core.Params,"-copvr_packed_tree")||
       std::strstr(Core.Params,"-copvr_material_packets")||std::strstr(Core.Params,"-copvr_stereo_hom")||
       copvr::treestream::requested(Core.Params))return false;
    if(!ab)return true;
    static copvr::PerfABBlocks blocks;
    if(blocks.update(copvr::profileClockMs()/2.)){
        char text[160];
        std::snprintf(text,sizeof text,"frame=%u block=%llu control=%u block_ms=16000",Device.dwFrame,
            static_cast<unsigned long long>(blocks.block()),unsigned(blocks.control()));
        copvr::profileEvent("optimization","joint_clear_ab_block",text);
    }
    return !blocks.control();
}
bool alphaFaulted{};
unsigned alphaPreviousDraws{};
struct TreeStreamLeaf
{
    FTreeVisual* visual{};
    u32 first{},vertices{},primitives{},lod{},mask{},eye{};
    bool sameRange(const TreeStreamLeaf& other)const{
        return visual->rm_geom._get()==other.visual->rm_geom._get()&&visual->vBase==other.visual->vBase&&
            first==other.first&&vertices==other.vertices&&primitives==other.primitives;
    }
};
std::vector<TreeStreamLeaf> treeStreamLeaves;
std::vector<copvr::treestream::Record> treeStreamRecords;
struct TreeStreamBatch { unsigned first{}, count{}; };
std::vector<TreeStreamBatch> treeStreamBatches;
inline void captureLod(std::vector<LodState>& values,const _NormalItem& item){
    if(item.visualType==MT_PROGRESSIVE)
        values.emplace_back(item.pVisual,static_cast<FProgressive*>(item.pVisual)->stereo_lod_state(),item.visualType);
    else if(item.visualType==MT_TREE_PM)
        values.emplace_back(item.pVisual,static_cast<FTreeVisual_PM*>(item.pVisual)->stereo_lod_state(),item.visualType);
}
void applyLods(const std::vector<LodState>& values){
    for(const auto& s:values){
        if(s.type==MT_PROGRESSIVE)static_cast<FProgressive*>(s.visual)->restore_stereo_lod_state(s.value);
        else static_cast<FTreeVisual_PM*>(s.visual)->restore_stereo_lod_state(s.value);
    }
}
void takeMaterialRuns(R_dsgraph_structure& graph,std::vector<MaterialRun>& output){
    output.clear();
    for(u32 index=0;index<SHADER_PASSES_MAX;++index){auto& map=graph.mapNormalPasses[0][index];map.get_any_p(graph.nrmPasses);
        std::sort(graph.nrmPasses.begin(),graph.nrmPasses.end(),[](const auto* a,const auto* b){return copvr::renderPassBefore(a->second.ssa,a->first,b->second.ssa,b->first);});
        for(auto* pass:graph.nrmPasses){auto& items=pass->second;if(!items.empty())output.push_back({pass->first,index,0,&items});}
        graph.nrmPasses.clear();
    }
}
void clearStatic(R_dsgraph_structure& graph){for(u32 index=0;index<SHADER_PASSES_MAX;++index){auto& map=graph.mapNormalPasses[0][index];map.get_any_p(graph.nrmPasses);for(auto* p:graph.nrmPasses){p->second.clear();p->second.ssa=0;}graph.nrmPasses.clear();map.clear();}}
void sortMaterialItems(const std::vector<MaterialRun>& runs){for(const auto& run:runs)std::sort(run.items->begin(),run.items->end(),[](const auto& a,const auto& b){return a.ssa>b.ssa;});}
bool staticSamplers(SPass* pass){if(pass->T)for(const auto& e:*pass->T)if(e.second&&!e.second->stereo_static_texture())return false;return true;}
bool maskedMaterial(SPass* pass){
    if(!pass->pp)return false;const auto found=copvr::multiview::programs.find(pass->pp->pp);
    if(found==copvr::multiview::programs.end()||!found->second.masked)return false;
    const auto* target=RImplementation.Target;
    const ref_rt outputs[]={target->rt_Position,target->rt_Normal,target->rt_Color,target->rt_Accumulator,target->rt_MSAADepth};
    if(pass->T)for(const auto& e:*pass->T)if(e.second){const auto source=copvr::layerview::copySource(e.second->surface_get());
        for(const auto& rt:outputs)if(rt&&source.name&&source.name==rt->layered.storage())return false;}
    return true;
}
bool jointMaterial(const MaterialRun& a,const MaterialRun& b,bool trees,bool terrain=false){
    if(a.pass!=b.pass||a.index!=b.index||!a.pass->pp||!staticSamplers(a.pass))return false;
    const auto found=copvr::multiview::programs.find(a.pass->pp->pp);if(found==copvr::multiview::programs.end()||!found->second.object)return false;
    if(found->second.terrain&&!terrain)return false;
    const bool tree=found->second.tree;if(tree&&!trees)return false;
    const unsigned required=tree ? 2u : 1u;
    return a.families==required && b.families==required;
}
// The list is only permuted after this point. A mixed run is valid for
// mono submission, but neither multiview program can cover all its leaves.
bool supportedState(std::vector<MaterialRun>& runs){
    for(auto& run:runs){
        if(!staticSamplers(run.pass))return false;
        unsigned families=0;
        for(const auto& item:*run.items){
            switch(item.visualType){
            case MT_NORMAL: case MT_PROGRESSIVE: families|=1;break;
            case MT_TREE_ST: case MT_TREE_PM: families|=2;break;
            default:return false;
            }
        }
        run.families=families;
    }
    return true;
}
float drawLod(float ssa){return _sqrt(clampr((ssa-r_ssaGLOD_end)/(r_ssaGLOD_start-r_ssaGLOD_end),0.f,1.f));}
void buildSharedLeaves(const MaterialRun& left,const MaterialRun& right,bool trees,std::vector<copvr::MaterialStereoStep>& output)
{
    copvr::materialStereoPlan(*left.items,*right.items,output,[&](const auto& a,const auto& b){
        if(a.pVisual!=b.pVisual)return false;
        const auto type=a.visualType;
        if(type==MT_NORMAL)return true;
        if(!trees)return false;
        if(type==MT_TREE_ST)return true;
        if(type!=MT_TREE_PM)return false;
        const float leftLod=drawLod(a.ssa),rightLod=drawLod(b.ssa);
        if(!std::isfinite(leftLod)||!std::isfinite(rightLod))return false;
        const auto* tree=static_cast<FTreeVisual_PM*>(a.pVisual);
        return tree->stereo_selected_lod(leftLod)==tree->stereo_selected_lod(rightLod);
    },4);
}
void planSharedLeaves(const MaterialRun& a,const MaterialRun& b,bool trees){buildSharedLeaves(a,b,trees,leafPlan);}
#include "stereo_run_merge.hpp"
bool prepareTreeStream(const mapNormalItems& left,const mapNormalItems& right)
{
    using namespace copvr::treestream;
    if(leafPlan.empty()||leafPlan.size()>maxRecords-treeStreamRecords.size())return false;
    const auto start=copvr::profileClockMs();
    const auto first=treeStreamRecords.size();
    const auto reject=[&](){treeStreamLeaves.resize(first);treeStreamRecords.resize(first);return false;};
    for(const auto& leaf:leafPlan){
        const unsigned mask=(leaf.left!=copvr::MaterialStereoStep::missing?1u:0u)|(leaf.right!=copvr::MaterialStereoStep::missing?2u:0u);
        const unsigned eye=mask&1?0:1;const auto& item=eye?right[leaf.right]:left[leaf.left];
        auto* tree=static_cast<FTreeVisual*>(item.pVisual);const float lod=drawLod(item.ssa);
        if(!std::isfinite(lod)||!tree->rm_geom)return reject();
        TreeStreamLeaf draw{tree,tree->iBase,tree->vCount,tree->dwPrimitives,0,mask,eye};
        if(tree->getType()==MT_TREE_PM&&!static_cast<FTreeVisual_PM*>(tree)->stereo_stream_range(lod,draw.first,draw.vertices,draw.primitives,draw.lod))return reject();
        if(!draw.vertices||!draw.primitives||draw.primitives>u32(std::numeric_limits<GLsizei>::max()/3))return reject();
        treeStreamRecords.emplace_back();tree->stereo_stream_record(treeStreamRecords.back().data,
            copvr::stereo::cameras[0].view,copvr::stereo::cameras[1].view,mask);
        for(float value:treeStreamRecords.back().data)if(!std::isfinite(value))return reject();
        treeStreamLeaves.push_back(draw);
    }
    stream.counters.prepareMs+=copvr::profileClockMs()-start;return true;
}
#include "material_packet_engine.hpp"
#include "packed_tree_engine.hpp"
#include "stereo_occlusion_engine.hpp"
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
#include "terrain_occlusion_pass.hpp"
#include "terrain_stream_engine.hpp"
#endif
#include "native_primary_engine.hpp"
#include "solid_depth_engine.hpp"
// The swap transfers whole map slabs. No shader/visual is dereferenced by
// this first job. Wait before the second swap, even on an early scope exit.
std::unique_ptr<copvr::arch::Worker> archWorker;
struct ArchJoin {
    bool pending{};
    void start(void (*fn)(void*),void* context=nullptr){
        if(!archWorker)archWorker=std::make_unique<copvr::arch::Worker>();
        archWorker->start(fn,context);
        pending=true;
    }
    double wait{};
    void finish(){
        if(pending){
            const auto t=copvr::profileClockMs();
            archWorker->finish();
            wait+=copvr::profileClockMs()-t;
            pending=false;
        }
    }
    ~ArchJoin(){finish();}
};
struct ArchDraws {
    using Step=copvr::MaterialStereoStep;
    struct Batch {
        std::vector<Step> leaves;
        bool ready{}, trees{}, order{};
    };
    std::vector<Batch> batches;
    std::vector<mapNormalItems> ref;
    copvr::arch::DepthProjector projector;
    copvr::arch::Order order[2];
    copvr::arch::OrderStats counts[2]{};
    unsigned boundary{}, jobs{}, planned{};
    double leftMs{}, laterMs{};
    bool equal{};
    void begin(){
        counts[0]={};counts[1]={};jobs=planned=0;leftMs=laterMs=0;equal=true;
        boundary=~0u;
    }
    void capture(R_dsgraph_structure& src){
        std::vector<MaterialRun> runs;
        takeMaterialRuns(src,runs);
        ref.resize(runs.size());
        for(size_t n=0;n<runs.size();++n){
            auto& dst=ref[n];auto& items=*runs[n].items;
            dst.assign(items.begin(),items.end());dst.ssa=items.ssa;
            std::sort(dst.begin(),dst.end(),[](auto& a,auto& b){return a.ssa>b.ssa;});
        }
    }
    bool matches()const{
        if(ref.size()!=leftRuns.size())return false;
        for(size_t n=0;n<ref.size();++n){
            const auto& a=ref[n];const auto& b=*leftRuns[n].items;
            if(a.size()!=b.size()||a.ssa!=b.ssa)return false;
            for(size_t j=0;j<a.size();++j)
                if(a[j].pVisual!=b[j].pVisual||a[j].ssa!=b[j].ssa)return false;
        }
        return true;
    }
    void views(){
        for(unsigned i=0;i<2;++i){
            Fmatrix full;
            const auto& camera=copvr::stereo::cameras[i];
            full.mul(camera.project,camera.view);
            for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)
                projector.clip[i][r][c]=full.m[r][c];
        }
    }
    bool eligible(const MaterialRun& run)const{
        return solidDepth.accept(run)&&run.pass->state->state->orderedDepthWriter();
    }
    void front(std::vector<Step>& leaves,const MaterialRun& a,const MaterialRun& b,unsigned lane){
        order[lane].apply(leaves,[&](Step step)->copvr::arch::Order::Entry{
            const auto* v=(step.left==Step::missing?(*b.items)[step.right]:(*a.items)[step.left]).pVisual;
            if(v->getType()!=MT_NORMAL)return {step,nullptr,{}};
            const auto& box=v->vis.box;
            const double lo[]={box.vMin.x,box.vMin.y,box.vMin.z};
            const double hi[]={box.vMax.x,box.vMax.y,box.vMax.z};
            return {step,v,projector.range(lo,hi)};
        },counts[lane]);
    }
    // Main thread checks shader and sampler state. Only stable visual type,
    // immutable LOD tables, bounds and sealed item arrays are used by the job.
    void prepare(bool trees,bool depth){
        batches.resize(materialPlan.size());
        boundary=unsigned(materialPlan.size()/4);
        for(size_t i=boundary;i<materialPlan.size();++i){
            auto& dst=batches[i];dst.ready=false;
            const auto s=materialPlan[i];
            if(s.left==Step::missing||s.right==Step::missing)continue;
            const auto& a=leftRuns[s.left];const auto& b=rightRuns[s.right];
            if(!jointMaterial(a,b,trees))continue;
            dst.ready=true;dst.trees=copvr::multiview::programs.at(a.pass->pp->pp).tree;
            dst.order=depth&&!dst.trees&&eligible(a);
            ++planned;
        }
    }
    void later(){
        const auto start=copvr::profileClockMs();
        for(size_t i=boundary;i<materialPlan.size();++i){
            auto& dst=batches[i];if(!dst.ready)continue;
            const auto s=materialPlan[i];
            const auto& a=leftRuns[s.left];const auto& b=rightRuns[s.right];
            buildSharedLeaves(a,b,dst.trees,dst.leaves);
            if(dst.order)front(dst.leaves,a,b,1);
        }
        laterMs=copvr::profileClockMs()-start;
    }
};
ArchDraws archDraws;

}

bool copvrSuiteBindPost(SPass* pass){
    if(!pass||!pass->pp)return false;
    auto it=copvr::multiview::programs.find(pass->pp->pp);
    if(it==copvr::multiview::programs.end()||!it->second.alternate)return false;
    auto& t=copvr::multiview::tables(pass);
    if(!t.alternate)return false;
    RCache.set_multiview_pass(pass,it->second.alternate,t.alternate._get());
    return true;
}

// Resolve the complete draw before writing the distortion mask into the
// destination. Binding still happens after every distortion draw has run.
GLuint copvrPrepareTilePost(SPass* pass, ref_ctable& constants)
{
    if (!pass || !pass->pp) return 0;
    auto it = copvr::multiview::programs.find(pass->pp->pp);
    if (it == copvr::multiview::programs.end() || !it->second.tilePost || !it->second.alternate)
        return 0;
    const auto& table = copvr::multiview::tables(pass).alternate;
    if (!table || !table->get("copvr_post_aa")) return 0;
    constants = table;
    return it->second.alternate;
}

void CRender::copvrResetPrimaryPair()
{
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
    copvr::terrainstream::stream.reset();
    ground::level.clear();
#endif
    alphaPreviousDraws=0;
    archWorker.reset();
    solidDepth.reset();
    nativePrimary.reset();
    packedTrees.reset();
    stereoOcclusion.reset();stereoHOMLastRejected=0;
    materialPackets.reset();
    copvr::treestream::stream.reset();treeStreamLeaves.clear();treeStreamRecords.clear();treeStreamBatches.clear();
    leftRuns.clear();rightRuns.clear();materialPlan.clear();leafPlan.clear();initialLods.clear();leftLods.clear();rightLods.clear();
    RCache.set_Constants(static_cast<R_constant_table*>(nullptr));
    copvr::multiview::passTables.clear();
    for (auto& entry : copvr::multiview::programs)
    {
        entry.second.sharedOwner = nullptr;
        entry.second.sharedFrame = u32(-1);
    }
    copvrPrimaryFrame = u32(-1);
    if (copvrRightGeometry) copvrRightGeometry->clear_all_render_maps();
    copvrRightLights.clear();
    copvrRightViewSelection.clear();
    if (copvrMultiviewFBO)
    {
        RCache.set_FB(HW.pFB);
        glDeleteFramebuffers(1, &copvrMultiviewFBO);
        copvrMultiviewFBO = 0;
    }
}

void CRender::copvrRestoreRightPrimary()
{
    applyLods(rightLods);
    RCache.set_Constants(static_cast<R_constant_table*>(nullptr));
    RCache.set_xform_world(copvrRightPrimaryState.world);
    RCache.o_hemi = copvrRightPrimaryState.hemi; RCache.o_sun = copvrRightPrimaryState.sun;
    std::copy(std::begin(copvrRightPrimaryState.cube), std::end(copvrRightPrimaryState.cube), RCache.o_hemi_cube);
}

bool CRender::copvrRenderPrimaryPair()
{
    static bool logged{};
    if (copvr::multiview::requested() && !logged && copvr_motion_view_index() == 0 && copvr::stereo::active)
    {
        logged = true;
        Msg("* CoPVR multiview config: active=%u frame_match=%u msaa=%u old_sun=%u mt_calc=%u mt_draw=%u zfill=%u split=%u storage=%u/%u/%u/%u",
            unsigned(copvr::stereo::active), unsigned(copvr::stereo::frame == Device.dwFrame),
            unsigned(o.msaa), unsigned(o.oldshadowcascades), unsigned(o.mt_calculate), unsigned(o.mt_render),
            unsigned(ps_r2_ls_flags.test(R2FLAG_ZFILL)), unsigned(ps_r2_ls_flags.test(R2FLAG_EXP_SPLIT_SCENE)),
            unsigned(Target->rt_Position->layered.storage() != 0), unsigned(Target->rt_Color->layered.storage() != 0),
            unsigned(Target->rt_Accumulator->layered.storage() != 0), unsigned(Target->rt_MSAADepth->layered.storage() != 0));
    }
    if (!copvr::multiview::requested() || std::strstr(Core.Params, "-copvr_joint_static_storage") ||
        !copvr::stereo::active || copvr::stereo::frame != Device.dwFrame ||
        copvr_motion_view_index() != 0 || o.msaa || o.oldshadowcascades || o.mt_calculate || o.mt_render ||
        ps_r2_ls_flags.test(R2FLAG_ZFILL) ||
        get_imm_context().preserve_for_stereo_eye1 || !Target->rt_Position->layered.storage() ||
        !Target->rt_MSAADepth->layered.storage() || !Target->rt_Color->layered.storage() ||
        !Target->rt_Accumulator->layered.storage() || (!o.gbuffer_opt && !Target->rt_Normal->layered.storage())) return false;

    const bool treeAB = std::strstr(Core.Params, "-copvr_joint_static_tree_ab");
    bool shareTrees = std::strstr(Core.Params, "-copvr_joint_static_tree") != nullptr;
    if (std::strstr(Core.Params, "-copvr_joint_static_ab") || treeAB)
    {
        static copvr::PerfABBlocks blocks;
        if (blocks.update(copvr::profileClockMs()))
        {
            char text[128]; std::snprintf(text, sizeof(text), "frame=%u block=%llu control=%u block_ms=8000",
                Device.dwFrame, static_cast<unsigned long long>(blocks.block()), unsigned(blocks.control()));
            copvr::profileEvent("optimization", "multiview_ab_block", text);
        }
        if (blocks.control())
        {
            if(treeAB)shareTrees = false;
            else return false;
        }
    }
    auto& graph = get_imm_context();
    const auto rightSector = graph.detect_sector(copvr::stereo::cameras[1].position);
    // OnSectorChanged may update game/environment state. Keep its original
    // timing when the eyes straddle a portal/sector boundary.
    if (rightSector != IRender_Sector::INVALID_SECTOR_ID && rightSector != last_sector_id) return false;
    copvr::RendererProfilePass timing("multiview_primary_pair", 0, Device.dwFrame, true);
    const bool split = ps_r2_ls_flags.test(R2FLAG_EXP_SPLIT_SCENE);
    static const bool streamRequested=copvr::treestream::requested(Core.Params);
    static const bool streamAB=copvr::treestream::flag(Core.Params,"-copvr_tree_stream_ab");
    bool streamEnabled=streamRequested&&!treeStreamFaulted;
    if(streamAB){static copvr::PerfABBlocks blocks;
        if(blocks.update(copvr::profileClockMs()/2.)){char text[160];
            std::snprintf(text,sizeof(text),"frame=%u block=%llu control=%u block_ms=16000",Device.dwFrame,
                static_cast<unsigned long long>(blocks.block()),unsigned(blocks.control()));
            copvr::profileEvent("optimization","tree_stream_ab_block",text);}
        streamEnabled=!blocks.control()&&!treeStreamFaulted;
    }
    static const bool packetRequested=std::strstr(Core.Params,"-copvr_material_packets");
    static const bool packetAB=copvr::treestream::flag(Core.Params,"-copvr_material_packets_ab");
    bool packetEnabled=packetRequested&&!materialPackets.faulted;
    if(packetAB){static copvr::PerfABBlocks blocks;
        if(blocks.update(copvr::profileClockMs()/2.)){char text[160];std::snprintf(text,sizeof text,"frame=%u block=%llu control=%u block_ms=16000",Device.dwFrame,static_cast<unsigned long long>(blocks.block()),unsigned(blocks.control()));copvr::profileEvent("optimization","material_packets_ab_block",text);}
        packetEnabled=!blocks.control()&&!materialPackets.faulted;
    }
    static const bool packedRequested=copvr::treestream::flag(Core.Params,"-copvr_packed_tree")||copvr::treestream::flag(Core.Params,"-copvr_packed_tree_ab");
    static const bool packedAB=copvr::treestream::flag(Core.Params,"-copvr_packed_tree_ab");
    bool packedEnabled=packedRequested&&!packedTrees.faulted&&!streamRequested&&!packetRequested;
    if(packedAB){static copvr::PerfABBlocks blocks;
        if(blocks.update(copvr::profileClockMs()/2.)){char text[160];std::snprintf(text,sizeof text,"frame=%u block=%llu control=%u block_ms=16000",Device.dwFrame,static_cast<unsigned long long>(blocks.block()),unsigned(blocks.control()));copvr::profileEvent("optimization","packed_tree_ab_block",text);}
        packedEnabled=packedEnabled&&!blocks.control();
    }
    static const bool homRequested=std::strstr(Core.Params,"-copvr_stereo_hom")!=nullptr;
    static const bool homAB=copvr::treestream::flag(Core.Params,"-copvr_stereo_hom_ab");
    static const bool homProbe=copvr::treestream::flag(Core.Params,"-copvr_stereo_hom_probe");
    const bool homCompatible=!streamRequested&&!packetRequested&&!packedRequested;
    bool homEnabled=homRequested&&homCompatible&&!homProbe&&!stereoOcclusion.faulted;
    if(homAB){static copvr::PerfABBlocks blocks;
        if(blocks.update(copvr::profileClockMs()/2.)){char text[160];std::snprintf(text,sizeof text,"frame=%u block=%llu control=%u block_ms=16000",Device.dwFrame,static_cast<unsigned long long>(blocks.block()),unsigned(blocks.control()));copvr::profileEvent("optimization","stereo_occlusion_ab_block",text);}
        homEnabled=homEnabled&&!blocks.control();
    }
    static const bool nativeAB=copvr::treestream::flag(Core.Params,"-copvr_native_primary_ab");
    static const bool nativeRequested=nativeAB||copvr::treestream::flag(Core.Params,"-copvr_native_primary");
    bool nativeEnabled=nativeRequested&&!nativePrimary.faulted&&!streamRequested&&!packetRequested&&!packedRequested&&!homRequested;
    if(nativeAB){
        static copvr::PerfABBlocks blocks;
        if(blocks.update(copvr::profileClockMs()/2.)){
            char text[160];
            std::snprintf(text,sizeof text,"frame=%u block=%llu control=%u block_ms=16000",Device.dwFrame,
                static_cast<unsigned long long>(blocks.block()),unsigned(blocks.control()));
            copvr::profileEvent("optimization","native_primary_ab_block",text);
        }
        nativeEnabled=nativeEnabled&&!blocks.control();
    }
    static const bool alphaRequested=copvr::multiview::alphaRequested();
    static const bool commonGbuffer=copvr::multiview::gbufferSharedRequested();
    static const bool alphaAB=copvr::treestream::flag(Core.Params,commonGbuffer ?
        "-copvr_gbuffer_shared_ab" : "-copvr_alpha_reject_ab");
    bool alphaEnabled=alphaRequested&&!alphaFaulted&&!nativeRequested&&!streamRequested&&!packetRequested&&!packedRequested&&!homRequested;
    if(alphaAB){
        static copvr::PerfABBlocks blocks;
        if(blocks.update(copvr::profileClockMs()/2.)){
            char text[160];
            std::snprintf(text,sizeof text,"frame=%u block=%llu control=%u block_ms=16000",Device.dwFrame,
                static_cast<unsigned long long>(blocks.block()),unsigned(blocks.control()));
            copvr::profileEvent("optimization",commonGbuffer ? "gbuffer_shared_ab_block" : "alpha_reject_ab_block",text);
        }
        alphaEnabled=alphaEnabled&&!blocks.control();
    }
    unsigned alphaDraws{},alphaGroups{},alphaTrees{};
    const bool parallelRequested=parallel_static::requested();
    const bool parallelEnabled=parallelRequested&&parallel_static::session.enabled&&!parallel_static::session.faulted;
    static const bool pairedAB=copvr::treestream::flag(Core.Params,"-copvr_paired_constants_ab");
    static const bool pairedRequested=pairedAB||copvr::treestream::flag(Core.Params,"-copvr_paired_constants");
    static bool pairedFaulted{};
    unsigned pairedDraws{}, pairedGroups{}, pairedFull{};
    bool pairedEnabled=pairedRequested && !pairedFaulted && split && !streamRequested && !nativeRequested &&
        !packetRequested && !packedRequested && !homRequested && !alphaRequested && !parallelRequested &&
        !jointClearRequested() && !treeAB;
    if (pairedAB)
    {
        static copvr::PerfABBlocks blocks;
        if (blocks.update(copvr::profileClockMs()/2.))
        {
            char text[160];
            std::snprintf(text,sizeof text,"frame=%u block=%llu control=%u block_ms=16000",Device.dwFrame,
                static_cast<unsigned long long>(blocks.block()),unsigned(blocks.control()));
            copvr::profileEvent("optimization","paired_constants_ab_block",text);
        }
        pairedEnabled=pairedEnabled && !blocks.control();
    }
    static const bool mergeAB=copvr::treestream::flag(Core.Params,"-copvr_stereo_merge_ab");
    static const bool mergeRequested=mergeAB||copvr::treestream::flag(Core.Params,"-copvr_stereo_merge");
    bool mergeEnabled=mergeRequested&&split&&!stereoMerge.faulted&&!streamRequested&&!nativeRequested&&
        !packetRequested&&!packedRequested&&!homRequested&&!alphaRequested&&!parallelRequested&&
        !jointClearRequested()&&!treeAB&&!pairedRequested;
    if(mergeAB){
        static copvr::PerfABBlocks blocks;
        if(blocks.update(copvr::profileClockMs()/2.)){
            char text[160];
            std::snprintf(text,sizeof text,"frame=%u block=%llu control=%u block_ms=16000",Device.dwFrame,
                static_cast<unsigned long long>(blocks.block()),unsigned(blocks.control()));
            copvr::profileEvent("optimization","stereo_merge_ab_block",text);
        }
        mergeEnabled=mergeEnabled&&!blocks.control();
    }
    static const bool solidAB=copvr::treestream::flag(Core.Params,"-copvr_solid_depth_ab");
    static const bool solidRequested=solidAB||copvr::treestream::flag(Core.Params,"-copvr_solid_depth");
    bool solidEnabled=solidRequested&&split&&!mergeRequested&&!streamRequested&&!nativeRequested&&
        !packetRequested&&!packedRequested&&!homRequested&&!alphaRequested&&!parallelRequested&&
        !jointClearRequested()&&!treeAB&&!pairedRequested&&!solidDepth.faulted&&!copvr::solid::worker.failed.load();
    const bool suiteRun=copvr::multiview::suiteRequested()&&split&&!mergeRequested&&!streamRequested&&
        !nativeRequested&&!packetRequested&&!packedRequested&&!homRequested&&!alphaRequested&&!parallelRequested&&
        !jointClearRequested()&&!treeAB&&!pairedRequested&&!solidRequested&&
        std::strstr(Core.Params,"-copvr_joint_static_validate");
    auto& series=copvr::suite::session;
    if(suiteRun&&series.tick(copvr::profileClockMs(),Device.dwFrame)){
        char text[224];
        std::snprintf(text,sizeof text,"frame=%u block=%u requested=%u mode=%u failed=%u pick=%u accepted=%u ms=%.0f combined_failed=%u",
            Device.dwFrame,series.block,series.target(),series.mode,series.failed,series.pick,series.accepted(),series.duration(),unsigned(series.combinedFailed));
        copvr::profileEvent("optimization",series.done?"suite_end":"suite_block",text);
    }
    const unsigned suiteMode=suiteRun?series.mode:0;
    const bool suiteVerify=suiteRun&&series.check&&(suiteMode&7);
    unsigned terrainDraws{};
    if(suiteRun)solidEnabled=(suiteMode&copvr::suite::depth)&&!solidDepth.faulted&&!copvr::solid::worker.failed.load();
    if(solidRequested||suiteRun)solidDepth.begin();
    if(solidAB){
        static copvr::PerfABBlocks blocks;
        if(blocks.update(copvr::profileClockMs()/2.)){
            char text[160];
            std::snprintf(text,sizeof text,"frame=%u block=%llu control=%u block_ms=16000",Device.dwFrame,
                static_cast<unsigned long long>(blocks.block()),unsigned(blocks.control()));
            copvr::profileEvent("optimization","solid_depth_ab_block",text);
        }
        solidEnabled=solidEnabled&&!blocks.control();
    }
    auto& experiment=copvr::arch::session;
    static const bool archRequested=(copvr::treestream::flag(Core.Params,"-copvr_arch_render")||
        copvr::treestream::flag(Core.Params,"-copvr_arch_cpu"))&&std::getenv("COPVR_PROFILE_DIR")&&
        std::strstr(Core.Params,"-copvr_joint_static_validate");
    const bool archRun=archRequested&&split&&!mergeRequested&&!streamRequested&&!nativeRequested&&
        !packetRequested&&!packedRequested&&!homRequested&&!alphaRequested&&!parallelRequested&&
        !jointClearRequested()&&!treeAB&&!pairedRequested&&!solidRequested&&!suiteRun;
    if(archRun)experiment.ready=true;
    const unsigned archMode=archRun?experiment.mode:0;
    const bool archVerify=archRun&&experiment.check;
    const bool archParallel=(archMode&copvr::arch::queue)!=0;
    const bool archOrder=(archMode&copvr::arch::front)!=0;
    ArchJoin archJoin;
    if(archRun)archDraws.begin();
    if(archOrder)archDraws.views();
    static bool rowsFaulted{};
    static copvr::PerfABBlocks rowBlocks;
    const bool rowsRun=copvr::multiview::rowTrialRequested() && shareTrees && split && !archRequested &&
        !suiteRun && !solidRequested && !mergeRequested && !pairedRequested && !parallelRequested &&
        !jointClearRequested() && !alphaRequested && !nativeRequested && !treeAB && !streamRequested &&
        !packetRequested && !packedRequested && !homRequested;
    if(rowsRun && rowBlocks.update(copvr::profileClockMs()/2.)){
        char msg[144];std::snprintf(msg,sizeof msg,"frame=%u block=%llu control=%u block_ms=16000",
            Device.dwFrame,static_cast<unsigned long long>(rowBlocks.block()),unsigned(rowBlocks.control()));
        copvr::profileEvent("optimization","tree_rows_block",msg);
    }
    static bool pipeFaulted{};
    static unsigned pipeChecks{};
    static copvr::PerfABBlocks pipeBlocks;
    static const bool pipeRequested=std::getenv("COPVR_PROFILE_DIR") &&
        copvr::treestream::flag(Core.Params,"-copvr_joint_static_validate") &&
        copvr::treestream::flag(Core.Params,"-copvr_frame_pipeline_ab");
    const bool pipeRun=pipeRequested && !rowsRun && shareTrees && split && !archRequested &&
        !suiteRun && !solidRequested && !mergeRequested && !pairedRequested && !parallelRequested &&
        !jointClearRequested() && !alphaRequested && !nativeRequested && !treeAB && !streamRequested &&
        !packetRequested && !packedRequested && !homRequested;
    if(pipeRun && pipeBlocks.update(copvr::profileClockMs()/2.)){
        char msg[144];std::snprintf(msg,sizeof msg,"frame=%u block=%llu control=%u block_ms=16000",
            Device.dwFrame,static_cast<unsigned long long>(pipeBlocks.block()),unsigned(pipeBlocks.control()));
        copvr::profileEvent("optimization","pipeline_block",msg);
    }
    // Use the warm-up for three reference frames. Only shaders actually
    // compared on both eyes may run in a subsequent measurement window.
    const bool rowsWarmup=rowsRun && rowBlocks.block()<4;
    const bool rowsProfile=rowsRun && copvr::profileDetailedFrame(Device.dwFrame);
    double rowTrees{},rowStatic{},rowBinds{},rowMono{};
    unsigned rowDraws{},rowAllTrees{},rowGroups{};
    unsigned long long rowCommands{};
    std::vector<copvr::multiview::ViewProgram*> rowChecks;
    MultiviewValidation validation((!pipeRun||(pipeBlocks.block()<4&&!pipeFaulted&&pipeChecks<3))&&
        (!rowsRun||(rowsWarmup&&!rowsFaulted))&&(!archRun||archVerify)&&(!suiteRun||suiteVerify)&&(!solidRequested||solidEnabled)&&(!mergeRequested||mergeEnabled)&&(!pairedRequested||pairedEnabled)&&(!parallelRequested||parallelEnabled)&&(!jointClearRequested()||jointClearThisFrame)&&(!alphaRequested||(alphaEnabled&&alphaPreviousDraws))&&(!nativeRequested||(nativeEnabled&&nativePrimary.counters.draws>0))&&(!treeAB||shareTrees)&&(!streamRequested||streamEnabled)&&
        (!packetRequested||(packetEnabled&&materialPackets.groups>0&&!materialPackets.warmVertices&&!materialPackets.warmTextures))&&
        (!packedRequested||(packedEnabled&&packedTrees.groups>0))&&
        (!homRequested||(homEnabled&&stereoHOMLastRejected>0)),suiteVerify||archVerify);
    const bool rowsEnabled=rowsRun && !rowsFaulted && (validation.active() || !rowBlocks.control());
    if (!copvrRightGeometry)
    {
        copvrRightGeometry = std::make_unique<R_dsgraph_structure>();
        copvrRightGeometry->reset();
    }
    auto& rightGraph = *copvrRightGeometry;
    rightGraph.clear_all_render_maps();
    const auto leftOptions = graph.o;
    const auto leftSector = last_sector_id;
    const auto leftLights = Lights.package;
    xr_vector<light*> leftViewSelection;
    Lights.capture_view_selection(leftViewSelection);
    CopvrPrimaryState hudState[2];
    bool hudReady[2]{};
    const auto captureState = [&](CopvrPrimaryState& state)
    {
        state.hemi = RCache.o_hemi; state.sun = RCache.o_sun;
        std::copy(std::begin(RCache.o_hemi_cube), std::end(RCache.o_hemi_cube), state.cube);
        state.world = RCache.get_xform_world();
    };
    const auto material = [&](const CopvrPrimaryState& state)
    {
        RCache.o_hemi = state.hemi; RCache.o_sun = state.sun;
        std::copy(std::begin(state.cube), std::end(state.cube), RCache.o_hemi_cube);
    };
    const bool tryPipeline=pipeRun && !pipeFaulted &&
        (validation.active() || (pipeChecks==3 && !pipeBlocks.control()));
    copvr::pipeline::CameraPair snapshots;
    bool cameraOk=true,fastCamera=false;
    unsigned cameraHits{};
    int currentEye = -1;
    const auto install = [&](int eye)
    {
        if (currentEye == eye) return;
        currentEye = eye;
        if(fastCamera && snapshots.install(eye,ViewBase)){
            ++cameraHits;
            if(validation.active() && !snapshots.matches(eye,ViewBase))cameraOk=false;
        }else{
            copvr::stereo::cameras[eye].install();
            copvr_set_ui(0, eye); copvr::stereotarget::select(eye); copvr_sync_camera(1);
            if(tryPipeline && !snapshots.capture(eye,ViewBase))cameraOk=false;
        }
        graph.cmd_list.set_Constants(static_cast<R_constant_table*>(nullptr));
        SetCacheXform(Device.mView, Device.mProject);
        if (hudReady[eye]) material(hudState[eye]);
    };
    // Split-scene mode defers both HUDs/LODs/details to geometry_secondary_decals.
    // Unsplit mode renders each HUD before its own world, as in the reference.
    install(0); Target->phase_scene_begin();
    if (!split) graph.render_hud();
    captureState(hudState[0]); hudReady[0] = true;
    // Split mode has no HUD or geometry before this point. Validation owns
    // freshly cleared independent per-eye buffers in its constructor.
    if(!jointClearThisFrame)validation.copyHud(0);
    graph.swap_render_maps(rightGraph);
    if(archParallel){
        if(archVerify)archDraws.capture(rightGraph);
        ++archDraws.jobs;
        archJoin.start([](void* data){
            auto* left=static_cast<R_dsgraph_structure*>(data);
            const auto start=copvr::profileClockMs();
            takeMaterialRuns(*left,leftRuns);
            sortMaterialItems(leftRuns);
            archDraws.leftMs=copvr::profileClockMs()-start;
        },&rightGraph);
    }
    install(1);
    const auto detected = rightSector;
    if (detected != IRender_Sector::INVALID_SECTOR_ID) last_sector_id = detected;
    Lights.Update();
    xr_vector<ISpatial*> nearLights;
    g_pGamePersistent->SpatialSpace.q_sphere(nearLights, 0, STYPE_LIGHTSOURCE, Device.vCameraPosition, EPS_L);
    for (auto* spatial : nearLights)
    {
        if (spatial->GetSpatialData().type & STYPEFLAG_INVALIDSECTOR)
            spatial->spatial_updatesector(graph.detect_sector(spatial->spatial_sector_point()));
        if (spatial->GetSpatialData().sector_id != IRender_Sector::INVALID_SECTOR_ID)
            if (auto* source = spatial->dcast_Light()) Lights.add_light(static_cast<light*>(source));
    }
    r_main.calculate(); copvrRightLights = Lights.package; copvrRightOptions = graph.o;
    Lights.capture_view_selection(copvrRightViewSelection);
    prepareJointTarget(Target,jointClearThisFrame); Target->phase_scene_begin();
    if (!split) graph.render_hud();
    captureState(hudState[1]); hudReady[1] = true;
    if(!jointClearThisFrame)validation.copyHud(1);
    if(archParallel){
        takeMaterialRuns(graph,rightRuns);
        archJoin.finish();
        if(archVerify)archDraws.equal=archDraws.matches();
    }
    graph.swap_render_maps(rightGraph);
    graph.o = leftOptions; last_sector_id = leftSector;
    const auto planStart=copvr::profileClockMs();
    if(!archParallel){takeMaterialRuns(graph,leftRuns);takeMaterialRuns(rightGraph,rightRuns);}
    initialLods.clear();leftLods.clear();rightLods.clear();
    const bool knownState=supportedState(leftRuns)&&supportedState(rightRuns);
    bool parallelUsed=false;
    if(parallelEnabled&&knownState){
        auto& pipeline=parallel_static::session;
        if(pipeline.check(graph,0,validation.active())&&pipeline.check(rightGraph,1,validation.active())){
            pipeline.apply(graph,0);pipeline.apply(rightGraph,1);
            parallelUsed=true;
        }else if(validation.active()){
            pipeline.faulted=true;
            copvr::profileEvent("validation","parallel_static_disabled","queue mismatch or incomplete worker preparation");
        }
    }
    if(!parallelUsed&&!archParallel)sortMaterialItems(leftRuns);
    // The deferred right queue will be sorted once by its normal render_graph.
    // Re-sorting here too can reorder equal-SSA objects because sort is unstable.
    if(knownState&&!parallelUsed)sortMaterialItems(rightRuns);
    for(const auto* runs:{&leftRuns,&rightRuns})
        for(const auto& run:*runs)for(const auto& item:*run.items)captureLod(initialLods,item);
    if(mergeRequested)stereoMerge.reset();
    mergeEnabled=mergeEnabled&&knownState&&copvrMultiviewFBO;
    if(mergeEnabled&&!stereoMerge.build(shareTrees,validation.active())){
        mergeEnabled=false;
        ++stereoMerge.fallbacks;
    }
    if(!mergeEnabled)copvr::materialStereoPlan(leftRuns,rightRuns,materialPlan,[](const auto& a,const auto& b){return a.pass==b.pass&&a.index==b.index;});
    if(archParallel&&knownState&&copvrMultiviewFBO){
        archDraws.prepare(shareTrees,archOrder);
        if(archDraws.planned){
            ++archDraws.jobs;
            archJoin.start([](void*){archDraws.later();});
        }
    }
    const double planMs=copvr::profileClockMs()-planStart;
    if(!copvrMultiviewFBO){
        glGenFramebuffers(1,&copvrMultiviewFBO);graph.cmd_list.set_FB(copvrMultiviewFBO);
        const auto color=o.albedo_wo?Target->rt_Accumulator:Target->rt_Color;
        const ref_rt targets[3]={Target->rt_Position,o.gbuffer_opt?color:Target->rt_Normal,o.gbuffer_opt?ref_rt{}:color};
        for(u32 i=0;i<3;++i)if(targets[i])copvr::multiview::attachViews(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0+i,targets[i]->layered.storage(),0,0,2);
        copvr::multiview::attachViews(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,Target->rt_MSAADepth->layered.storage(),0,0,2);
        const GLenum buffers[3]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,o.gbuffer_opt?GLenum(GL_NONE):GLenum(GL_COLOR_ATTACHMENT2)};glDrawBuffers(3,buffers);
        if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE){graph.cmd_list.set_FB(HW.pFB);glDeleteFramebuffers(1,&copvrMultiviewFBO);copvrMultiviewFBO=0;}
    }
    if(jointClearThisFrame){
        // The FBO was checked complete on an earlier frame. Begin a single
        // tiled render pass for both views, with no preceding layer loads.
        graph.cmd_list.set_FB(copvrMultiviewFBO);
        graph.cmd_list.set_ColorWriteEnable();
        graph.cmd_list.set_DepthWrite(TRUE);
        graph.cmd_list.set_Stencil(TRUE,D3DCMP_ALWAYS,1,0xff,0xff,
            D3DSTENCILOP_KEEP,D3DSTENCILOP_REPLACE,D3DSTENCILOP_KEEP);
        glClearColor(0.f,0.f,0.f,0.f);
        glClearDepthf(1.f);
        glClearStencil(0);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT);
        graph.cmd_list.set_Stencil(TRUE,D3DCMP_ALWAYS,1,0xff,0x7f,
            D3DSTENCILOP_KEEP,D3DSTENCILOP_REPLACE,D3DSTENCILOP_KEEP);
    }
    SPass* monoPass{};bool monoWasMasked{};u32 shared{},sharedGroups{},monoGroups{},leftCount{},rightCount{},maskedDraws{},maskedGroups{},monoFboGroups{},sharedTrees{};
#if defined(XR_PLATFORM_ANDROID)
    static const bool batchTrees=std::strstr(Core.Params,"-copvr_tree_upload")!=nullptr;
    graph.cmd_list.tree.uploads={batchTrees && Device.dwFrame%300==0};
    u32 worldDraws=0,worldGroups=0,worldFallback=0;
#if defined(XR_RENDER_GLES)
    const bool r8Leaves=copvr::r8::enabled(Device.dwFrame);
    copvr::leafpackets::Counters leafCounters{};
#endif
#endif
    for(const auto& run:leftRuns)leftCount+=u32(run.items->size());for(const auto& run:rightRuns)rightCount+=u32(run.items->size());
    uint64_t homSourceSignature[2]{};unsigned homSourceTypes[2][4]{};
    if(homRequested)for(unsigned eye=0;eye<2;++eye)for(const auto& run:eye?rightRuns:leftRuns)for(const auto& item:*run.items){
        uint64_t key=uint64_t(reinterpret_cast<uintptr_t>(item.pVisual))^uint64_t(reinterpret_cast<uintptr_t>(run.pass))^(uint64_t(run.index)<<48);
        key^=key>>30;key*=0xbf58476d1ce4e5b9ull;key^=key>>27;key*=0x94d049bb133111ebull;key^=key>>31;homSourceSignature[eye]+=key;
        const auto type=item.pVisual->getType();++homSourceTypes[eye][type==MT_NORMAL?0:type==MT_TREE_ST?1:type==MT_PROGRESSIVE?2:3];
    }
    const bool homPrepared=homRequested&&homCompatible&&(homEnabled||homProbe)&&!stereoOcclusion.faulted&&knownState&&copvrMultiviewFBO;
    if(homPrepared)stereoOcclusion.begin(Device.dwFrame,copvr::stereo::cameras);
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
    ground::Run terrainRun;
    GroundPackets::Counts groundCounts;
    static const bool groundRequested=ground::option(Core.Params,"-copvr_terrain_occlusion");
    static const bool groundPace=ground::option(Core.Params,"-copvr_pace_stats");
    const bool terrainStats=groundRequested && groundPace && Device.dwFrame%300==0;
    copvr::progressive::Savings pmSavings{};
    const bool pairProgressive=r8Leaves && groundRequested && knownState && copvrMultiviewFBO &&
        b_loaded && split && shareTrees && !copvr_optics_pass() && !validation.active() &&
        !jointClearThisFrame && !alphaRequested && !solidRequested && !packedRequested &&
        !streamRequested && !packetRequested && !nativeRequested && !homRequested &&
        !mergeRequested && !parallelRequested && !pairedRequested && !suiteRun &&
        !rowsRun && !pipeRun && !archRun;
    const auto& groundLevel=ground::level;
    if(groundRequested && groundLevel.screens && b_loaded && knownState && copvrMultiviewFBO &&
        o.gbuffer_opt && !o.albedo_wo && split && shareTrees && !copvr_optics_pass() &&
        Target->rt_MSAADepth->fmt==D3DFMT_D24S8 && Target->rt_MSAADepth->sampleCount==1 &&
        Target->rt_MSAADepth->dwWidth==Device.dwWidth && Target->rt_MSAADepth->dwHeight==Device.dwHeight &&
        !validation.active() && !jointClearThisFrame && !alphaRequested && !solidRequested &&
        !packedRequested && !streamRequested && !packetRequested && !nativeRequested &&
        !homRequested && !mergeRequested && !parallelRequested && !pairedRequested &&
        !suiteRun && !rowsRun && !pipeRun && !archRun)
    {
        ground::Camera cameras[2];
        if(terrainCamera(cameras[0],copvr::stereo::cameras[0],groundLevel.subpixelBits) &&
            terrainCamera(cameras[1],copvr::stereo::cameras[1],groundLevel.subpixelBits))
            terrainRun.begin(groundLevel.screens.get(),cameras,terrainStats,copvr::r8::enabled(Device.dwFrame));
    }
    const bool packGround=terrainRun.screens && !homPrepared && copvr::terrainstream::stream.available() &&
        copvr::r8::enabled(Device.dwFrame);
#endif
    unsigned homRemovedEyes{},homSkippedDraws{};
    const auto cullMask=[&](SPass* pass,dxRender_Visual* visual,unsigned original){
        if(!homPrepared)return original;
        const auto found=pass->pp?copvr::multiview::programs.find(pass->pp->pp):copvr::multiview::programs.end();
        const bool bounded=found!=copvr::multiview::programs.end()&&found->second.occlusionBounds;
        const unsigned candidate=stereoOcclusion.mask(visual,original,bounded);
        if(!homEnabled)return original; // Census observes rejection without changing the image.
        homRemovedEyes+=unsigned(bool((original&1)&&!(candidate&1)))+unsigned(bool((original&2)&&!(candidate&2)));
        homSkippedDraws+=unsigned(original&&!candidate);return candidate;
    };
    const auto bindPass=[&](int eye,SPass* pass,bool reference=false){
        const bool masked=!reference&&copvrMultiviewFBO&&maskedMaterial(pass);
        if(currentEye==eye&&monoPass==pass&&monoWasMasked==masked&&!reference)return;
        install(eye);graph.cmd_list.set_Constants(static_cast<R_constant_table*>(nullptr));graph.cmd_list.set_xform_world(Fidentity);
        if(masked){auto& program=copvr::multiview::programs.at(pass->pp->pp);auto& tables=copvr::multiview::tables(pass);
            graph.cmd_list.set_FB(copvrMultiviewFBO);
            if((suiteMode&copvr::suite::terrain)&&program.alternate&&tables.alternate){
                graph.cmd_list.set_multiview_pass(pass,program.alternate,tables.alternate._get());
                glUniform1i(program.alternateMask,1<<eye);
            }else{
                graph.cmd_list.set_multiview_pass(pass,program.masked,tables.masked._get());
                copvr::multiview::monoEyeMask(program,eye);
            }
            ++maskedGroups;
        }else{
            if(fastCamera)copvr::stereotarget::select(eye);
            Target->phase_scene_begin();graph.cmd_list.set_Pass(pass);++monoFboGroups;
        }
        graph.cmd_list.apply_lmaterial();monoPass=pass;monoWasMasked=masked;
    };
    const auto monoRun=[&](int eye,const MaterialRun& run){
        bindPass(eye,run.pass);++monoGroups;
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
        // A non-masked pass can rebind a per-eye target outside set_FB.
        if(!monoWasMasked && terrainRun.started)terrainRun.screens=nullptr;
        const bool trackGround=monoWasMasked && terrainBatch(terrainRun,graph.cmd_list,run,eye,copvrMultiviewFBO);
        if(packGround && monoWasMasked &&
            groundPackets.submit(graph.cmd_list,run,terrainRun,trackGround,eye,groundCounts))return;
#endif
        if((suiteMode&copvr::suite::terrain)&&monoWasMasked&&
            copvr::multiview::programs.at(run.pass->pp->pp).alternate&&copvr::multiview::tables(run.pass).alternate)
            terrainDraws+=unsigned(run.items->size());
        for(const auto& item:*run.items){
            if(!cullMask(run.pass,item.pVisual,1u<<eye))continue;
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
            const auto prior=trackGround?graph.cmd_list.stat.render.calls:0u;
#endif
            item.pVisual->Render(graph.cmd_list,drawLod(item.ssa),false);
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
            if(trackGround && graph.cmd_list.stat.render.calls==prior+1){
                const double t=terrainRun.measure?ground::Run::clock():0.;
                submittedTerrain(terrainRun.screens[eye],item.pVisual);
                if(terrainRun.measure)terrainRun.cpuMs+=ground::Run::clock()-t;
            }
#endif
            captureLod(eye?rightLods:leftLods,item);
        }
    };
    copvr::treestream::Scope streamScope(streamEnabled&&knownState,Device.dwFrame);
    treeStreamLeaves.clear();treeStreamRecords.clear();treeStreamBatches.clear();
    if(streamScope.ready&&copvrMultiviewFBO){
        // Build every material's immutable records before submitting any of
        // their draws. A later update to an already-read SSBO can stall even
        // when the write uses a different byte range.
        treeStreamBatches.resize(materialPlan.size());
        for(size_t index=0;index<materialPlan.size();++index){
            const auto& step=materialPlan[index];
            if(step.left==copvr::MaterialStereoStep::missing||step.right==copvr::MaterialStereoStep::missing)continue;
            const auto& left=leftRuns[step.left];const auto& right=rightRuns[step.right];
            if(!jointMaterial(left,right,shareTrees))continue;
            const auto& program=copvr::multiview::programs.at(left.pass->pp->pp);
            if(!program.tree||!program.streamed)continue;
            planSharedLeaves(left,right,true);
            const auto first=unsigned(treeStreamRecords.size());
            if(prepareTreeStream(*left.items,*right.items))
                treeStreamBatches[index]={first,unsigned(treeStreamRecords.size())-first};
        }
        if(!treeStreamRecords.empty()&&copvr::treestream::stream.upload(treeStreamRecords.data(),treeStreamRecords.size())==copvr::treestream::Stream::missing)
            treeStreamBatches.clear();
    }
    materialPackets.begin(materialPlan.size(),packetEnabled);
    // The private array binding snapshots remain valid through native fallback
    // draws only when those draws do not bind original array textures.
    bool packetArraysSafe=true;
    if(packetEnabled)for(const auto* runs:{&leftRuns,&rightRuns})for(const auto& run:*runs)if(run.pass->T)for(const auto& t:*run.pass->T)if(t.second&&t.second->get_target()==GL_TEXTURE_2D_ARRAY)packetArraysSafe=false;
    PacketTextureBindings packetBindings;
    if(packetEnabled&&knownState&&copvrMultiviewFBO&&!streamRequested&&packetArraysSafe){
        const auto start=copvr::profileClockMs();
        for(size_t n=0;n<materialPlan.size();++n){const auto& step=materialPlan[n];
            if(step.left==copvr::MaterialStereoStep::missing||step.right==copvr::MaterialStereoStep::missing)continue;
            const auto& left=leftRuns[step.left];const auto& right=rightRuns[step.right];if(!jointMaterial(left,right,shareTrees))continue;
            auto& program=copvr::multiview::programs.at(left.pass->pp->pp);if(!program.banked)continue;
            auto& run=materialPackets.runs[n];run.pass=left.pass;run.program=&program;run.lastStep=unsigned(n);
            copvr::materialpacket::Record materialRecord{};
            const bool materialReady=materialPackets.material(run.pass,program,run,hudState,materialRecord);
            planSharedLeaves(left,right,program.tree);
            const auto recordStart=materialPackets.records.size(),indexStart=size_t(materialPackets.indexCount);
            const bool geometryReady=materialPackets.append(*left.items,*right.items,run,materialRecord);
            run.ready=materialReady&&geometryReady;
            if(!run.ready){materialPackets.records.resize(recordStart);materialPackets.leaves.resize(recordStart);materialPackets.spans.resize(recordStart);materialPackets.indexCount=unsigned(indexStart);++materialPackets.fallbacks;}
        }
        if(packetEnabled){
            for(size_t n=0;n<materialPackets.runs.size();++n){auto& run=materialPackets.runs[n];if(!run.ready)continue;
                while(run.lastStep+1<materialPackets.runs.size()){
                    auto& next=materialPackets.runs[run.lastStep+1];
                    if(!MaterialPacketEngine::equivalent(run,next)||run.firstRecord+run.recordCount!=next.firstRecord||run.firstIndex+run.indexCount!=next.firstIndex)break;
                    run.recordCount+=next.recordCount;run.indexCount+=next.indexCount;run.vertices+=next.vertices;run.lastStep=next.lastStep;
                }n=run.lastStep;
            }
            materialPackets.upload(Device.dwFrame);
        }
        materialPackets.prepareMs=copvr::profileClockMs()-start;
    }
    if(packedRequested)packedTrees.begin(materialPlan.size());
    if(packedEnabled&&knownState&&copvrMultiviewFBO){const auto start=copvr::profileClockMs();
        for(size_t n=0;n<materialPlan.size();++n){const auto& step=materialPlan[n];
            if(step.left==copvr::MaterialStereoStep::missing||step.right==copvr::MaterialStereoStep::missing)continue;
            const auto& left=leftRuns[step.left];const auto& right=rightRuns[step.right];if(!jointMaterial(left,right,shareTrees))continue;
            const auto& program=copvr::multiview::programs.at(left.pass->pp->pp);if(!program.tree||!program.packed)continue;
            planSharedLeaves(left,right,true);packedTrees.prepare(n,*left.items,*right.items,program);
        }
        packedTrees.service();packedTrees.upload();packedTrees.prepareMs=copvr::profileClockMs()-start;
    }
    const bool nativePrepared=nativeEnabled&&knownState&&copvrMultiviewFBO;
    if(nativePrepared)nativePrimary.begin(Device.dwFrame,copvr::stereo::cameras);
    solidEnabled=solidEnabled&&knownState&&copvrMultiviewFBO&&solidDepth.build(copvrMultiviewFBO);
    if(solidEnabled){
        graph.cmd_list.set_FB(copvrMultiviewFBO);
        copvr_gl_submit_command(copvr::solid::draw,&solidDepth.command,sizeof(solidDepth.command));
    }
    // Restrict exclusive VM transfer to loaded static samplers and engine
    // mesh/tree submissions. Unknown visual callbacks remain on the old path.
    copvr::pipeline::Lease lease;
    fastCamera=tryPipeline && knownState && copvrMultiviewFBO && cameraOk && snapshots.ready();
    if(fastCamera)lease.start(Device.dwFrame);
    if(knownState){
        for(size_t stepIndex=0;stepIndex<materialPlan.size();++stepIndex){
            if(archParallel&&stepIndex==archDraws.boundary)archJoin.finish();
            const auto packedStep=packedRequested?packedTrees.steps[stepIndex]:PackedTreeStep{};
            if(packedEnabled&&packedStep.count){
                const auto& step=materialPlan[stepIndex];auto* pass=leftRuns[step.left].pass;auto& program=copvr::multiview::programs.at(pass->pp->pp);
                auto& tables=copvr::multiview::tables(pass,false,true);GLuint selected{};ref_constant leftTreeView;
                for(size_t c=packedStep.first;c<size_t(packedStep.first)+packedStep.count;++c){const auto& chunk=packedTrees.chunks[c];
                    const bool ready=packedTrees.uploaded&&chunk.batch&&chunk.batch->ready;
                    const GLuint object=ready?program.packed:program.object;
                    if(object!=selected){for(int eye=0;eye<2;++eye){install(eye);graph.cmd_list.set_xform_world(Fidentity);graph.cmd_list.set_FB(copvrMultiviewFBO);graph.cmd_list.set_multiview_pass(pass,object,(ready?tables.packed[eye]:tables.shared[eye])._get());graph.cmd_list.apply_lmaterial();}
                        graph.cmd_list.set_Constants((ready?tables.packed[1]:tables.shared[1])._get());leftTreeView=ready?ref_constant{}:tables.shared[0]->get("m_xform_v");
                        if(ready)packedTrees.leaves[chunk.first].visual->FTreeVisual::Render(graph.cmd_list,0.f,false);
                        selected=object;monoPass=nullptr;
                    }
                    if(ready){graph.cmd_list.RenderPackedTreeBatch(chunk.batch->vao,chunk.batch->indexCount,chunk.vertices,program.packedBase,chunk.first);++packedTrees.groups;packedTrees.saved+=chunk.count-1;packedTrees.drawn+=chunk.count;}
                    else packedTrees.fallback+=chunk.count;
                    for(size_t n=chunk.first;n<size_t(chunk.first)+chunk.count;++n){const auto& leaf=packedTrees.leaves[n];
                        if(!ready){copvr::multiview::viewMask(program,leaf.mask);if(leftTreeView){Fmatrix view;leaf.visual->stereo_view_transform(view,copvr::stereo::cameras[0].view);graph.cmd_list.set_c(leftTreeView._get(),view);}leaf.visual->Render(graph.cmd_list,leaf.level,false);}
                        else graph.cmd_list.stat.r.s_flora.add(leaf.vertices);
                        if(leaf.visual->getType()==MT_TREE_PM){const auto lod=ready?leaf.lod:static_cast<FTreeVisual_PM*>(leaf.visual)->stereo_lod_state();static_cast<FTreeVisual_PM*>(leaf.visual)->restore_stereo_lod_state(lod);const LodState state{leaf.visual,lod};(leaf.eye?rightLods:leftLods).push_back(state);if(leaf.mask==3)rightLods.push_back(state);}
                        if(leaf.mask==3){++shared;++sharedTrees;}else ++maskedDraws;
                    }
                }
                program.sharedOwner=nullptr;++sharedGroups;continue;
            }
            const auto& packet=materialPackets.runs[stepIndex];
            if(packetEnabled&&materialPackets.uploaded&&packet.ready&&packet.recordCount>1&&packet.packet&&packet.packet->ready){
                auto* pass=packet.pass;auto& program=*packet.program;auto& tables=copvr::multiview::tables(pass);
                for(int eye=0;eye<2;++eye){install(eye);graph.cmd_list.set_xform_world(Fidentity);graph.cmd_list.set_FB(copvrMultiviewFBO);graph.cmd_list.set_multiview_pass(pass,program.banked,tables.banked[eye]._get());graph.cmd_list.apply_lmaterial();}
                if(program.tree){graph.cmd_list.set_Constants(tables.banked[1]._get());static_cast<FTreeVisual*>(materialPackets.leaves[packet.firstRecord].visual)->FTreeVisual::Render(graph.cmd_list,0.f,false);}
                // Array bindings coexist with the engine's original 2D names;
                // retain the exact native sampler objects and restore bindings.
                packetBindings.bind(packet);
                materialPackets.frame.bind(materialPackets.geometry.storage());
                glUniform1i(program.packetBase,packet.firstRecord);
                graph.cmd_list.RenderMaterialPacket(materialPackets.vao,packet.packet->buffer,0,packet.indexCount,packet.vertices);
                packetBindings.restore(packet);
                for(size_t n=packet.firstRecord;n<size_t(packet.firstRecord)+packet.recordCount;++n){const auto& leaf=materialPackets.leaves[n];
                    if(program.tree)graph.cmd_list.stat.r.s_flora.add(leaf.vertices);else graph.cmd_list.stat.r.s_static.add(leaf.vertices);
                    if(leaf.visual->Type==MT_PROGRESSIVE||leaf.visual->Type==MT_TREE_PM){if(leaf.visual->Type==MT_PROGRESSIVE)static_cast<FProgressive*>(leaf.visual)->restore_stereo_lod_state(leaf.lod);else static_cast<FTreeVisual_PM*>(leaf.visual)->restore_stereo_lod_state(leaf.lod);
                        const LodState state{leaf.visual,leaf.lod};(leaf.eye?rightLods:leftLods).push_back(state);if(leaf.mask==3)rightLods.push_back(state);}
                    if(leaf.mask==3){++shared;if(program.tree)++sharedTrees;}else ++maskedDraws;
                }
                ++materialPackets.groups;materialPackets.saved+=packet.recordCount-1;sharedGroups+=packet.lastStep-unsigned(stepIndex)+1;
                program.sharedOwner=nullptr;monoPass=nullptr;stepIndex=packet.lastStep;continue;
            }
            const double rowStart=rowsProfile?copvr::profileClockMs():0.;
            const auto& step=materialPlan[stepIndex];const bool both=step.left!=copvr::MaterialStereoStep::missing&&step.right!=copvr::MaterialStereoStep::missing;
            if(both&&copvrMultiviewFBO&&jointMaterial(leftRuns[step.left],rightRuns[step.right],shareTrees,mergeEnabled)){
                const auto& run=leftRuns[step.left];auto* pass=run.pass;auto& program=copvr::multiview::programs.at(pass->pp->pp);
                const auto& rightRun=rightRuns[step.right];
                const auto batch=treeStreamBatches.empty()?TreeStreamBatch{}:treeStreamBatches[stepIndex];
                const bool streamed=batch.count!=0;
                if(mergeEnabled)stereoMerge.select(step.left);
                else if(!streamed){
                    if(archParallel&&stepIndex>=archDraws.boundary&&archDraws.batches[stepIndex].ready){
                        auto& planned=archDraws.batches[stepIndex].leaves;
                        if(archVerify){
                            planSharedLeaves(run,rightRun,program.tree);
                            if(archOrder&&!program.tree&&archDraws.eligible(run)){
                                const auto saved=archDraws.counts[0];
                                archDraws.front(leafPlan,run,rightRun,0);
                                archDraws.counts[0]=saved;
                            }
                            if(planned.size()!=leafPlan.size()||!std::equal(planned.begin(),planned.end(),leafPlan.begin(),
                                [](const auto& a,const auto& b){return a.left==b.left&&a.right==b.right;}))archDraws.equal=false;
                        }
                        if(archDraws.equal)leafPlan.swap(planned);
                    }else{
                        planSharedLeaves(run,rightRun,program.tree);
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
                        // Keep the original material/normal plan and both eye LOD histories.
                        if(pairProgressive && !program.tree && !program.terrain && program.maskLocation>=0)
                            copvr::progressive::compact<FProgressive>(*run.items,*rightRun.items,
                                leafPlan,MT_PROGRESSIVE,drawLod,pmSavings);
#endif
                        if(archOrder&&!program.tree&&archDraws.eligible(run))archDraws.front(leafPlan,run,rightRun,0);
                    }
                }
                const bool earlyAlpha=(alphaEnabled||(suiteMode&copvr::suite::detail)) && program.alphaObject && (!commonGbuffer ||
                    (!std::memcmp(&hudState[0].hemi,&hudState[1].hemi,sizeof(hudState[0].hemi)) &&
                     !std::memcmp(&hudState[0].sun,&hudState[1].sun,sizeof(hudState[0].sun))));
                const bool rows=rowsEnabled && program.rowObject && (program.rowChecked||validation.active());
                bool worldLeaves=false;
                bool streamLeaves=false,compactLeaves=false;
#if defined(XR_PLATFORM_ANDROID)
                // Select once per material. A partial buffer, a dynamic copy,
                // or a changed lighting scale keeps the entire run on stock.
                // Do not mix this with the independent experimental planners.
                if (program.leafObject && !leafPlan.empty() && !rows && !earlyAlpha &&
                    !streamRequested && !packedRequested && !packetRequested && !nativeRequested &&
                    !homRequested && !mergeEnabled && !pairedRequested)
                {
                    // jointMaterial guarantees the same static s_base (.w),
                    // and packet_lmaterial sets .z to zero. Keep .xy paired too.
                    const bool lighting=!program.leafCommon || copvr::worldleaf::sameLighting(
                        hudState[0].hemi,hudState[0].sun,hudState[1].hemi,hudState[1].sun);
                    worldLeaves=lighting && std::all_of(leafPlan.begin(),leafPlan.end(),[&](const auto& leaf){
                        const auto& item=leaf.left!=copvr::MaterialStereoStep::missing ?
                            (*run.items)[leaf.left] : (*rightRun.items)[leaf.right];
                        return (item.visualType==MT_TREE_ST || item.visualType==MT_TREE_PM) &&
                            static_cast<FTreeVisual*>(item.pVisual)->worldLeafReady();
                    });
                    if (!worldLeaves) ++worldFallback;
                    compactLeaves=worldLeaves && r8Leaves && program.leafCompact;
                }
#endif
                const auto leafMask=compactLeaves?program.compactMask:program.leafMask;
                auto& leafLastMask=compactLeaves?program.compactLastMask:program.leafLastMask;
                const auto object=worldLeaves?(compactLeaves?program.leafCompact:program.leafObject):
                    (rows?program.rowObject:(streamed?program.streamed:(earlyAlpha?program.alphaObject:program.object)));
                if(earlyAlpha)++alphaGroups;
                if(program.sharedOwner!=pass||program.sharedFrame!=Device.dwFrame||program.sharedObject!=object){auto& tables=copvr::multiview::tables(pass,streamed);
                    // The linked multiview program retains both eye uniforms even
                    // across intervening mono draws (which use separate programs).
                    // Never carry cached camera data across frames or GL objects.
                    bool reuse=false;
                    if (pairedEnabled && program.sharedOwner && program.sharedFrame==Device.dwFrame &&
                        program.sharedObject==object &&
                        (!pass->M || pass->M->empty()) && (!program.sharedOwner->M || program.sharedOwner->M->empty()))
                    {
                        const auto previous=copvr::multiview::passTables.find(program.sharedOwner);
                        reuse=previous!=copvr::multiview::passTables.end() &&
                            copvr::multiview::compatiblePair(previous->second,tables);
                    }
                    if (pairedEnabled && validation.active() && !reuse && pairedFull<12)
                    {
                        char text[768];
                        std::snprintf(text,sizeof text,"frame=%u obj=%u prev=%u same_frame=%u matrices=%u checked=%u safe=%u base=%u",
                            Device.dwFrame,unsigned(object),unsigned(program.sharedOwner!=nullptr),unsigned(program.sharedFrame==Device.dwFrame),
                            pass->M ? unsigned(pass->M->size()) : 0u,unsigned(tables.paired.checked),unsigned(tables.paired.safe),unsigned(tables.paired.base!=nullptr));
                        copvr::profileEvent("validation","paired_constants_bindings",text);
                        if (tables.shared[0]) for (const auto& entry:tables.shared[0]->table)
                        {
                            std::snprintf(text,sizeof text,"obj=%u name=%s type=%u handler=%u",unsigned(object),entry->name.c_str(),
                                unsigned(entry->type),unsigned(entry->handler!=nullptr));
                            copvr::profileEvent("validation","paired_constant_slot",text);
                        }
                    }
                    if (reuse)
                    {
                        install(1);
                        auto& cmd=graph.cmd_list;
                        cmd.set_Constants(static_cast<R_constant_table*>(nullptr));
                        cmd.set_xform_world(Fidentity);
                        cmd.set_FB(copvrMultiviewFBO);
                        cmd.set_multiview_pass(pass,object,nullptr);
                        const auto& bindings=tables.paired;
                        const bool needsMaterial=bindings.base && bindings.material[0];
                        auto* texture=needsMaterial ? cmd.get_ActiveTexture(bindings.base->samp.index) : nullptr;
                        if (needsMaterial && !texture) reuse=false;
                        else
                        {
                            const float w=needsMaterial ? cmd.packet_lmaterial(texture).w : 0.f;
                            for (unsigned eye=0;eye<2;++eye)
                            {
                                if (auto* detail=bindings.detail[eye]) detail->handler->setup(cmd,detail);
                                if (auto* m=needsMaterial ? bindings.material[eye] : nullptr)
                                    cmd.set_c(m,hudState[eye].hemi,hudState[eye].sun,0.f,w);
                            }
                            ++pairedGroups;
                            pairedDraws+=unsigned(leafPlan.size());
                        }
                    }
                    if (!reuse)
                    {
                        if (pairedRequested) ++pairedFull;
                        for (int eye=0;eye<2;++eye)
                        {
                            install(eye);
                            graph.cmd_list.set_xform_world(Fidentity);
                            graph.cmd_list.set_FB(copvrMultiviewFBO);
                            graph.cmd_list.set_multiview_pass(pass,object,
                                (worldLeaves?(compactLeaves?tables.compactLeaves[eye]:tables.leaves[eye]):(rows?tables.rows[eye]:(streamed?tables.streamed[eye]:(earlyAlpha?tables.alpha[eye]:tables.shared[eye]))))._get());
                            graph.cmd_list.apply_lmaterial();
                        }
                    }
                    program.sharedOwner=pass;program.sharedFrame=Device.dwFrame;program.sharedObject=object;
                }else{graph.cmd_list.set_FB(copvrMultiviewFBO);graph.cmd_list.set_multiview_pass(pass,object,nullptr);}
                ref_constant leftTreeView;
                if(program.tree&&!streamed){
                    // Keep the original tree setters on eye1's table. Only its
                    // view-dependent local transform needs a second upload;
                    // world, wind and baked lighting remain original scalars.
                    install(1);auto& treeTables=copvr::multiview::tables(pass);
                    auto* activeTables=worldLeaves?(compactLeaves?treeTables.compactLeaves:treeTables.leaves):(rows?treeTables.rows:(earlyAlpha?treeTables.alpha:treeTables.shared));
                    graph.cmd_list.set_Constants(activeTables[1]._get());
                    if(worldLeaves){
#if defined(XR_PLATFORM_ANDROID)
                        const auto& start=leafPlan.front();
                        const auto& item=start.left!=copvr::MaterialStereoStep::missing ?
                            (*run.items)[start.left] : (*rightRun.items)[start.right];
                        // Only the shared wave, time and wind constants remain.
                        static_cast<FTreeVisual*>(item.pVisual)->FTreeVisual::Render(graph.cmd_list,0.f,false);
                        ++worldGroups;
#endif
                    }
                    else if(!rows)leftTreeView=activeTables[0]->get("m_xform_v");
                    else{
                        ++rowGroups;
                        if(validation.active())rowChecks.push_back(&program);
                    }
                }else graph.cmd_list.set_Constants(static_cast<R_constant_table*>(nullptr));
                monoPass=nullptr;
                const double rowBound=rowsProfile?copvr::profileClockMs():0.;
                const auto rowFirst=rowsProfile&&program.tree?copvr_gl_submit_count():0ull;
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
                // Only earlier terrain ranges in this FBO can contribute.
                // Leave the entire immutable leaf plan and masks in place.
                ground::Run* terrainForLeaves=worldLeaves && program.terrainLeaf && terrainRun.screens &&
                    graph.cmd_list.terrainDepthState(copvrMultiviewFBO,object,Device.dwWidth,Device.dwHeight) &&
                    terrainRun.seal(CBackend::terrainDepthStamp())?&terrainRun:nullptr;
                streamLeaves=worldLeaves && r8Leaves && program.leafCommon && leafMask>=0 && leafPlan.size()>=4;
                copvr::leafpackets::Run leafRun{nullptr,leafMask,&leafLastMask,&leafCounters};
#endif
                // Reuse the original ordered stereo leaf plan and BOTH pass tables.
                // A cold or unsupported material falls through as a whole.
                if(nativePrepared&&nativePrimary.prepare(stepIndex,*run.items,*rightRun.items,program)
                    &&nativePrimary.submit(stepIndex,graph.cmd_list,program)){
                    const auto& range=nativePrimary.steps[stepIndex];
                    for(size_t n=range.first;n<range.first+range.count;++n){
                        const auto& record=nativePrimary.records[n];
                        if(record.mask==3){++shared;if(record.tree)++sharedTrees;}
                        else ++maskedDraws;
                    }
                    ++sharedGroups;
                    continue;
                }
                if(streamed){
                    // This base-class setter uploads only frame invariants;
                    // per-object setters are absent from this program's table.
                    install(1);auto& tables=copvr::multiview::tables(pass,true);
                    graph.cmd_list.set_Constants(tables.streamed[1]._get());
                    treeStreamLeaves[batch.first].visual->FTreeVisual::Render(graph.cmd_list,0.f,false);
                    const size_t limit=batch.first+batch.count;
                    for(size_t begin=batch.first;begin<limit;){
                        size_t end=begin+1;while(end<limit&&treeStreamLeaves[begin].sameRange(treeStreamLeaves[end]))++end;
                        const auto& draw=treeStreamLeaves[begin];
                        graph.cmd_list.set_Geometry(draw.visual->rm_geom);
                        glUniform1i(program.streamBase,GLint(begin));
                        graph.cmd_list.RenderTreeInstances(draw.visual->vBase,draw.vertices,draw.first,draw.primitives,u32(end-begin));
                        for(size_t n=begin;n<end;++n){const auto& leaf=treeStreamLeaves[n];
                            graph.cmd_list.stat.r.s_flora.add(leaf.vertices);
                            if(leaf.visual->getType()==MT_TREE_PM){
                                static_cast<FTreeVisual_PM*>(leaf.visual)->restore_stereo_lod_state(leaf.lod);
                                const LodState state{leaf.visual,leaf.lod};(leaf.eye?rightLods:leftLods).push_back(state);
                                if(leaf.mask==3)rightLods.push_back(state);
                            }
                            if(leaf.mask==3){++sharedTrees;++shared;}else ++maskedDraws;
                        }
                        auto& counters=copvr::treestream::stream.counters;++counters.groups;counters.savedDraws+=end-begin-1;begin=end;
                    }
                }else for(const auto& leaf:leafPlan){const bool bothLeaf=leaf.left!=copvr::MaterialStereoStep::missing&&leaf.right!=copvr::MaterialStereoStep::missing;
                    const unsigned eye=leaf.left!=copvr::MaterialStereoStep::missing?0:1;const auto& item=eye?(*rightRun.items)[leaf.right]:(*run.items)[leaf.left];
                    const unsigned mask=cullMask(pass,item.pVisual,bothLeaf?3u:1u<<eye);
                    if(!mask)continue;
                    if(worldLeaves){
                        if(!streamLeaves && leafLastMask!=int(mask)){
                            glUniform1i(leafMask,GLint(mask));
                            leafLastMask=int(mask);
                        }
                    }else if(rows){
                        if(program.rowLastMask!=int(mask)){
                            glUniform1i(program.rowMask,GLint(mask));program.rowLastMask=int(mask);
                        }
                        // table.rows has no per-object scalar setters. Keep the
                        // stock visual draw, wind, LOD transitions and statistics.
                        copvr::treestream::Record record;
                        static_cast<FTreeVisual*>(item.pVisual)->stereo_stream_record(record.data,
                            copvr::stereo::cameras[0].view,graph.cmd_list.get_xform_view(),mask);
                        glUniform4fv(program.rowLocation,program.rowCount,record.data);
                        ++rowDraws;
                    }else if(earlyAlpha){
                        if(program.alphaLastMask!=int(mask)){
                            glUniform1i(program.alphaMask,GLint(mask));
                            program.alphaLastMask=int(mask);
                        }
                        ++alphaDraws;
                        alphaTrees+=unsigned(program.tree);
                    }else copvr::multiview::viewMask(program,mask);
                    if(program.tree&&leftTreeView){
#if defined(XR_PLATFORM_ANDROID)
                        if(batchTrees && !GLAD_GL_ARB_separate_shader_objects && !earlyAlpha && object==program.object)
                            graph.cmd_list.tree.stereoLeftView=leftTreeView._get();
                        else
#endif
                        {
                            Fmatrix view;
                            static_cast<FTreeVisual*>(item.pVisual)->stereo_view_transform(view,copvr::stereo::cameras[0].view);
                            graph.cmd_list.set_c(leftTreeView._get(),view);
                        }
                    }
#if defined(XR_PLATFORM_ANDROID)
                    if(worldLeaves){
                        static_cast<FTreeVisual*>(item.pVisual)->renderWorldLeaf(graph.cmd_list,drawLod(item.ssa),mask,
                            terrainForLeaves,streamLeaves?&leafRun:nullptr);
                        ++worldDraws;
                    }else
#endif
                        item.pVisual->Render(graph.cmd_list,drawLod(item.ssa),false);
#if defined(XR_PLATFORM_ANDROID)
                    graph.cmd_list.tree.stereoLeftView=nullptr;
#endif
                    auto& states=eye?rightLods:leftLods;
                    captureLod(states,item);
                    if(bothLeaf&&(item.visualType==MT_PROGRESSIVE || item.visualType==MT_TREE_PM))
                        rightLods.push_back(states.back());
                    if(mergeEnabled&&bothLeaf){
                        stereoMerge.terrain+=unsigned(program.terrain);
                        stereoMerge.progressive+=unsigned(item.visualType==MT_PROGRESSIVE);
                    }
                    if(bothLeaf&&program.tree)++sharedTrees;
                    if(bothLeaf)++shared;else ++maskedDraws;
                }
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
                if(streamLeaves)leafRun.flush(graph.cmd_list,g_boundVertexArray);
#endif
                if(rowsProfile){
                    const double elapsed=copvr::profileClockMs()-rowBound;
                    rowBinds+=rowBound-rowStart;
                    if(program.tree){
                        rowTrees+=elapsed;rowAllTrees+=unsigned(leafPlan.size());
                        rowCommands+=copvr_gl_submit_count()-rowFirst;
                    }else rowStatic+=elapsed;
                }
                ++sharedGroups;
            }else{
                if(step.left!=copvr::MaterialStereoStep::missing)monoRun(0,leftRuns[step.left]);
                if(step.right!=copvr::MaterialStereoStep::missing)monoRun(1,rightRuns[step.right]);
                if(rowsProfile)rowMono+=copvr::profileClockMs()-rowStart;
            }
        }
    }else{
        // Unknown visual callbacks retain their original per-eye rendering.
        // Right HUD and visibility are prepared, but its static queue is deferred.
        for(const auto& run:leftRuns)monoRun(0,run);
    }
    lease.join();
    const bool pipelineUsed=fastCamera;
    if(fastCamera){
        if(currentEye>=0)copvr::stereotarget::select(currentEye);
        fastCamera=false;currentEye=-1;monoPass=nullptr;
    }
    archJoin.finish();
    copvr::treestream::stream.finish();
    if(pipeRun && copvr::profileDetailedFrame(Device.dwFrame)){
        char msg[320];std::snprintf(msg,sizeof msg,
            "frame=%u block=%llu enabled=%u fault=%u validation=%u hits=%u gc_result=%d budget_us=%d work_ms=%.6f wait_ms=%.6f credit=%u",
            Device.dwFrame,static_cast<unsigned long long>(pipeBlocks.block()),unsigned(pipelineUsed),
            unsigned(pipeFaulted),unsigned(validation.active()),cameraHits,lease.result,lease.budget,
            lease.workMs,lease.waitMs,unsigned(lease.credit));
        copvr::profileEvent("optimization","pipeline_cost",msg);
    }
    materialPackets.finish();
    if(packedRequested&&packedTrees.uploaded)packedTrees.stream.finish();
    if(nativePrepared){nativePrimary.service();nativePrimary.end();}
    if(alphaRequested)alphaPreviousDraws=alphaDraws;
    stereoHOMLastRejected=homRemovedEyes;
    if(homPrepared)stereoOcclusion.end();
    if(rowsProfile){
        char msg[384];std::snprintf(msg,sizeof msg,
            "frame=%u block=%llu enabled=%u fault=%u tree_ms=%.6f static_ms=%.6f setup_ms=%.6f mono_ms=%.6f commands=%llu trees=%u rows=%u groups=%u validation=%u",
            Device.dwFrame,static_cast<unsigned long long>(rowBlocks.block()),unsigned(rowsEnabled),unsigned(rowsFaulted),
            rowTrees,rowStatic,rowBinds,rowMono,rowCommands,rowAllTrees,rowDraws,rowGroups,unsigned(validation.active()));
        copvr::profileEvent("optimization","tree_rows_cost",msg);
    }
    if(validation.active()&&(!rowsRun||rowDraws)&&knownState&&(!solidRequested||solidEnabled)&&(!mergeRequested||mergeEnabled)&&(!parallelRequested||parallelUsed)&&(!alphaRequested||alphaDraws>0)&&(!streamRequested||copvr::treestream::stream.counters.groups>0)&&(!packetRequested||materialPackets.groups>0)&&(!packedRequested||packedTrees.groups>0)&&(!homRequested||homRemovedEyes>0)&&(!nativeRequested||(nativePrepared&&nativePrimary.counters.draws>0))){
        if(rowsRun||pipeRun)applyLods(initialLods);
        if (pairedEnabled && pairedDraws)
        {
            char text[192];
            std::snprintf(text,sizeof text,"frame=%u groups=%u draws=%u views=2 split=1 reference_independent=1 full=%u",
                Device.dwFrame,pairedGroups,pairedDraws,pairedFull);
            copvr::profileEvent("validation","paired_constants_active",text);
            applyLods(initialLods);
        }
        if(parallelUsed){
            char text[192];
            std::snprintf(text,sizeof text,"frame=%u groups=%u draws=%u left=%u right=%u exact_order=1",Device.dwFrame,
                sharedGroups,shared+maskedDraws,leftCount,rightCount);
            copvr::profileEvent("validation","parallel_static_active",text);
            applyLods(initialLods);
        }
        if(jointClearThisFrame){
            char text[192];
            std::snprintf(text,sizeof text,"frame=%u groups=%u draws=%u views=2 split=1 reference_independent=1",Device.dwFrame,sharedGroups,shared+maskedDraws);
            copvr::profileEvent("validation","joint_clear_active",text);
            applyLods(initialLods);
        }
        if(alphaRequested){
            char text[200];
            std::snprintf(text,sizeof text,"frame=%u groups=%u draws=%u trees=%u",Device.dwFrame,alphaGroups,alphaDraws,alphaTrees);
            copvr::profileEvent("validation",commonGbuffer ? "gbuffer_shared_active" : "alpha_reject_active",text);
            applyLods(initialLods);
        }
        if(nativeRequested){
            const auto& c=nativePrimary.counters;
            char text[256];
            std::snprintf(text,sizeof text,"frame=%u groups=%llu draws=%llu trees=%llu normal=%llu progressive=%llu chunks=%llu",Device.dwFrame,
                (unsigned long long)c.groups,(unsigned long long)c.draws,(unsigned long long)c.trees,(unsigned long long)c.normal,
                (unsigned long long)c.progressive,(unsigned long long)c.chunks);
            copvr::profileEvent("validation","native_primary_active",text);
            applyLods(initialLods);
        }
        if(homRequested){char text[192];std::snprintf(text,sizeof text,"frame=%u culled_eyes=%u skipped_draws=%u reference_unculled=1 ready=%u",Device.dwFrame,homRemovedEyes,homSkippedDraws,stereoOcclusion.readyMask());copvr::profileEvent("validation","stereo_occlusion_active",text);}
        if(packedRequested){char text[192];std::snprintf(text,sizeof text,"frame=%u groups=%u records=%zu saved_draws=%u",Device.dwFrame,packedTrees.groups,packedTrees.records.size(),packedTrees.saved);copvr::profileEvent("validation","packed_tree_active",text);}
        if(packetRequested){char text[192];std::snprintf(text,sizeof text,"frame=%u groups=%u records=%zu saved_draws=%u",Device.dwFrame,materialPackets.groups,materialPackets.records.size(),materialPackets.saved);copvr::profileEvent("validation","material_packets_active",text);}
        if(streamRequested){char text[192];std::snprintf(text,sizeof(text),"frame=%u groups=%llu records=%llu enabled=%u",Device.dwFrame,
            static_cast<unsigned long long>(copvr::treestream::stream.counters.groups),
            static_cast<unsigned long long>(copvr::treestream::stream.counters.records),unsigned(streamEnabled));
            copvr::profileEvent("validation","tree_stream_active",text);}
        if(solidEnabled)solidDepth.report(true,true);
        if(mergeEnabled){
            char text[256];
            std::snprintf(text,sizeof text,"frame=%u saved=%u legacy=%u extra_pairs=%d terrain=%u progressive=%u planned=%u fallbacks=%u",
                Device.dwFrame,shared,stereoMerge.legacy,int(shared)-int(stereoMerge.legacy),stereoMerge.terrain,
                stereoMerge.progressive,stereoMerge.planned,stereoMerge.fallbacks);
            copvr::profileEvent("validation","stereo_merge_active",text);
        }
        for(int eye=0;eye<2;++eye){const auto& runs=eye?rightRuns:leftRuns;for(const auto& run:runs){bindPass(eye,run.pass,true);validation.bindReference(eye);for(const auto& item:*run.items)item.pVisual->Render(graph.cmd_list,drawLod(item.ssa),false);}validation.compare(eye);currentEye=-1;monoPass=nullptr;}
#if defined(XR_PLATFORM_ANDROID)
        copvr_batch_validation(Device.dwFrame,validation.passed());
#endif
        if(pipeRun){
            const bool pass=validation.passed() && pipelineUsed && cameraHits && cameraOk;
            char msg[184];std::snprintf(msg,sizeof msg,"frame=%u groups=%u draws=%u passed=%u camera_ok=%u",
                Device.dwFrame,cameraHits,shared,unsigned(pass),unsigned(cameraOk));
            copvr::profileEvent("validation","pipeline_check",msg);
            if(pass)++pipeChecks;
            else{
                validation.restoreReference();pipeFaulted=true;
                copvr::profileEvent("validation","pipeline_disabled","camera, GL or image mismatch");
            }
        }
        if(rowsRun){
            const bool pass=validation.passed();
            char msg[144];std::snprintf(msg,sizeof msg,"frame=%u groups=%u draws=%u passed=%u",
                Device.dwFrame,rowGroups,rowDraws,unsigned(pass));
            copvr::profileEvent("validation","tree_rows_check",msg);
            if(pass){for(auto* program:rowChecks)program->rowChecked=true;}
            else{
                validation.restoreReference();rowsFaulted=true;
                copvr::profileEvent("validation","tree_rows_disabled","image mismatch or GL error");
            }
        }
        if(solidEnabled&&(!validation.passed()||copvr::solid::worker.failed.load())){
            validation.restoreReference();
            solidDepth.faulted=true;
            copvr::profileEvent("validation","solid_depth_disabled","reference restored after worker or image mismatch");
        }
        if(mergeEnabled&&(!validation.passed()||shared!=stereoMerge.planned)){
            validation.restoreReference();
            stereoMerge.faulted=true;
            copvr::profileEvent("validation","stereo_merge_disabled","reference restored after submission or image mismatch");
        }
        if(streamRequested&&!validation.passed()){
            validation.restoreReference();treeStreamFaulted=true;
            copvr::profileEvent("validation","tree_stream_disabled","reference_restored; image mismatch or GL error; ordinary tree submission retained until process restart");
        }
        if(packetRequested&&!validation.passed()){validation.restoreReference();materialPackets.faulted=true;copvr::profileEvent("validation","material_packets_disabled","reference_restored; image mismatch or GL error; ordinary submission retained until process restart");}
        if(packedRequested&&!validation.passed()){validation.restoreReference();packedTrees.faulted=true;copvr::profileEvent("validation","packed_tree_disabled","reference_restored; image mismatch or GL error; ordinary submission retained until process restart");}
        if (pairedEnabled && !validation.passed())
        {
            validation.restoreReference();
            pairedFaulted=true;
            copvr::profileEvent("validation","paired_constants_disabled","image mismatch or GL error");
        }
        if(parallelUsed&&!validation.passed()){
            validation.restoreReference();parallel_static::session.faulted=true;
            copvr::profileEvent("validation","parallel_static_disabled","image mismatch or GL error");
        }
        if(jointClearThisFrame&&!validation.passed()){
            validation.restoreReference();jointClearFaulted=true;
            copvr::profileEvent("validation","joint_clear_disabled","image mismatch or GL error; layer clears restored");
        }
        if(alphaRequested&&!validation.passed()){
            validation.restoreReference();alphaFaulted=true;
            copvr::profileEvent("validation",commonGbuffer ? "gbuffer_shared_disabled" : "alpha_reject_disabled","image mismatch or GL error; ordinary shader restored");
        }
        if(nativeRequested&&!validation.passed()){
            validation.restoreReference();nativePrimary.faulted=true;
            copvr::profileEvent("validation","native_primary_disabled","image mismatch or GL error; ordinary submission restored");
        }
        if(homRequested&&!validation.passed()){validation.restoreReference();stereoOcclusion.faulted=true;copvr::profileEvent("validation","stereo_occlusion_disabled","unculled_reference_restored; image mismatch or GL error; original primary submission retained until level reset");}
    }
    if(archRun&&experiment.started&&!experiment.done){
        const auto& d=archDraws;
        const auto candidates=d.counts[0].candidates+d.counts[1].candidates;
        const auto swaps=d.counts[0].swaps+d.counts[1].swaps;
        const auto paired=d.counts[0].paired+d.counts[1].paired;
        const bool ok=knownState&&copvrMultiviewFBO&&d.equal&&(!archVerify||validation.passed())&&
            (!archParallel||(d.jobs==2&&d.planned))&&(!archOrder||!archVerify||(candidates&&(swaps||paired)));
        if(archVerify||copvr::profileDetailedFrame(Device.dwFrame)){
            char text[400];
            std::snprintf(text,sizeof text,"frame=%u block=%u mode=%u valid=%u equal=%u jobs=%u planned=%u candidates=%u swaps=%u pairs=%u left_ms=%.6f later_ms=%.6f wait_ms=%.6f",
                Device.dwFrame,experiment.block,archMode,unsigned(ok),unsigned(d.equal),d.jobs,d.planned,
                candidates,swaps,paired,d.leftMs,d.laterMs,archJoin.wait);
            copvr::profileEvent("optimization",archVerify?"arch_image":"arch_sample",text);
        }
        if(archVerify){
            if(!ok)validation.restoreReference();
            experiment.image(ok);
        }
    }
    applyLods(initialLods);applyLods(leftLods);
    clearStatic(graph);if(knownState)clearStatic(rightGraph);
    if(suiteRun&&!series.done){
        const unsigned applied=(solidEnabled?1u:0u)|(terrainDraws?2u:0u)|(alphaDraws?4u:0u);
        const bool ok=(!suiteVerify||validation.passed())&&(!solidEnabled||!copvr::solid::worker.failed.load());
        series.primary(ok,applied);
        if(series.check||copvr::profileDetailedFrame(Device.dwFrame)){
            char text[240];
            std::snprintf(text,sizeof text,"frame=%u block=%u mode=%u applied=%u valid=%u terrain=%u detail=%u groups=%u tris=%u cached=%u bytes=%u",
                Device.dwFrame,series.block,suiteMode,applied,unsigned(ok&&series.mode==suiteMode),
                terrainDraws,alphaDraws,solidDepth.command.frame.count,solidDepth.plan.triangles,solidDepth.plan.hits,solidDepth.plan.bytes);
            copvr::profileEvent("optimization",series.check?"suite_image":"suite_sample",text);
        }
        if(suiteVerify&&!ok&&!solidEnabled)validation.restoreReference();
    }
    install(0); Target->phase_scene_begin();
    graph.render_graph(0);
    if (!split)
    {
        graph.render_lods(true, true);
        if (Details) Details->Render(graph.cmd_list);
    }
    // Right dynamic/LOD/grass stay at their real eye1 stage. Only its static
    // depth/color and HUD are prepared early. Restore eye0 LOD side effects now;
    // replay right static LOD effects immediately before right primary remainder.
    copvrRightPrimaryState=hudState[1];copvrRightPrimaryState.world=Fidentity;
    if(!split)Target->phase_scene_end();else Target->disable_aniso();
    Lights.Update(); Lights.package = leftLights;
    Lights.restore_view_selection(leftViewSelection);
    copvrPrimaryFrame = Device.dwFrame;
    if (copvr::profileDetailedFrame(Device.dwFrame))
    {
        if(solidRequested)solidDepth.report(false,solidEnabled);
        if(mergeRequested){
            char text[448];
            const auto& camera=copvr::stereo::cameras[0];
            std::snprintf(text,sizeof text,"frame=%u enabled=%u faulted=%u saved=%u terrain=%u progressive=%u planned=%u fallbacks=%u left=%u right=%u plan_ms=%.6f pos=%.4f,%.4f,%.4f dir=%.5f,%.5f,%.5f",
                Device.dwFrame,unsigned(mergeEnabled),unsigned(stereoMerge.faulted),shared,stereoMerge.terrain,
                stereoMerge.progressive,stereoMerge.planned,stereoMerge.fallbacks,leftCount,rightCount,planMs,
                camera.position.x,camera.position.y,camera.position.z,camera.direction.x,camera.direction.y,camera.direction.z);
            copvr::profileEvent("optimization","stereo_merge_submission",text);
        }
        if (pairedRequested)
        {
            char text[208];
            std::snprintf(text,sizeof text,"frame=%u enabled=%u faulted=%u draws=%u groups=%u full=%u shared=%u",
                Device.dwFrame,unsigned(pairedEnabled),unsigned(pairedFaulted),pairedDraws,pairedGroups,pairedFull,sharedGroups);
            copvr::profileEvent("optimization","paired_constants_submission",text);
        }
        if(parallelRequested){
            const auto& session=parallel_static::session;
            const auto& l=session.eyes[0];const auto& r=session.eyes[1];
            char text[256];
            std::snprintf(text,sizeof text,"frame=%u enabled=%u faulted=%u draws=%u left_ms=%.6f right_ms=%.6f wait_left=%.6f wait_right=%.6f",
                Device.dwFrame,unsigned(parallelUsed),unsigned(session.faulted),parallelUsed?shared+maskedDraws:0u,l.workMs,r.workMs,l.waitMs,r.waitMs);
            copvr::profileEvent("optimization","parallel_static_submission",text);
        }
        if(jointClearRequested()){
            char text[200];
            std::snprintf(text,sizeof text,"frame=%u enabled=%u faulted=%u draws=%u mono=%u",Device.dwFrame,
                unsigned(jointClearThisFrame),unsigned(jointClearFaulted),jointClearThisFrame?shared+maskedDraws:0u,monoFboGroups);
            copvr::profileEvent("optimization","joint_clear_submission",text);
        }
        if(alphaRequested){
            char text[200];
            std::snprintf(text,sizeof text,"frame=%u enabled=%u faulted=%u groups=%u draws=%u trees=%u",Device.dwFrame,
                unsigned(alphaEnabled),unsigned(alphaFaulted),alphaGroups,alphaDraws,alphaTrees);
            copvr::profileEvent("optimization",commonGbuffer ? "gbuffer_shared_submission" : "alpha_reject_submission",text);
        }
        if(nativeRequested){
            const auto& camera=copvr::stereo::cameras[0];
            char text[512];
            std::snprintf(text,sizeof text,"frame=%u enabled=%u faulted=%u draws=%llu source_left=%u source_right=%u pos_x=%.6f pos_y=%.6f pos_z=%.6f dir_x=%.6f dir_y=%.6f dir_z=%.6f",
                Device.dwFrame,unsigned(nativePrepared),unsigned(nativePrimary.faulted),nativePrepared?(unsigned long long)nativePrimary.counters.draws:0ull,
                leftCount,rightCount,camera.position.x,camera.position.y,camera.position.z,camera.direction.x,camera.direction.y,camera.direction.z);
            copvr::profileEvent("optimization","native_primary_submission",text);
        }
        if(homRequested){char text[1024];std::snprintf(text,sizeof text,"frame=%u enabled=%u probe=%u prepared=%u faulted=%u culled_eyes=%u skipped_draws=%u source_left=%u source_right=%u signature_left=%llx signature_right=%llx normal_left=%u normal_right=%u tree_left=%u tree_right=%u progressive_left=%u progressive_right=%u tree_pm_left=%u tree_pm_right=%u",
            Device.dwFrame,unsigned(homEnabled),unsigned(homProbe),unsigned(homPrepared),unsigned(stereoOcclusion.faulted),homRemovedEyes,homSkippedDraws,leftCount,rightCount,
            static_cast<unsigned long long>(homSourceSignature[0]),static_cast<unsigned long long>(homSourceSignature[1]),homSourceTypes[0][0],homSourceTypes[1][0],homSourceTypes[0][1],homSourceTypes[1][1],homSourceTypes[0][2],homSourceTypes[1][2],homSourceTypes[0][3],homSourceTypes[1][3]);
            copvr::profileEvent("optimization","stereo_occlusion_submission",text);}
        if(packedRequested){const auto& c=packedTrees;const auto& k=c.cache.counters;const auto& camera=copvr::stereo::cameras[0];char text[1200];
            std::snprintf(text,sizeof text,"frame=%u enabled=%u groups=%u records=%zu saved_draws=%u drawn=%u fallback=%u requested=%u cache_hits=%llu cache_misses=%llu refused=%llu invalid=%llu failed=%llu evicted=%llu resident_bytes=%zu pending_bytes=%zu pending=%zu warm_vertices=%u warm_indices=%u warm_upload_indices=%u warm_copy_bytes=%zu warm_upload_bytes=%zu warm_ms=%.6f prepare_ms=%.6f upload_ms=%.6f pos_x=%.6f pos_y=%.6f pos_z=%.6f dir_x=%.6f dir_y=%.6f dir_z=%.6f",Device.dwFrame,unsigned(packedEnabled),c.groups,c.records.size(),c.saved,c.drawn,c.fallback,c.requested,static_cast<unsigned long long>(k.hits),static_cast<unsigned long long>(k.misses),static_cast<unsigned long long>(k.refused),static_cast<unsigned long long>(k.invalid),static_cast<unsigned long long>(k.failed),static_cast<unsigned long long>(k.evicted),c.cache.residentBytes(),c.cache.pendingBytes(),c.cache.pendingCount(),c.work.vertices,c.work.indices,c.work.uploadedIndices,c.work.copiedBytes,c.work.uploadedBytes,c.work.elapsedMs,c.prepareMs,c.uploadMs,camera.position.x,camera.position.y,camera.position.z,camera.direction.x,camera.direction.y,camera.direction.z);
            copvr::profileEvent("optimization","packed_tree",text);}
        if(packetRequested){const auto& c=materialPackets;char text[768];const auto& camera=copvr::stereo::cameras[0];
            std::snprintf(text,sizeof text,"frame=%u enabled=%u groups=%u records=%zu saved_draws=%u indices=%u fallbacks=%u busy=%u warm_vertices=%u warm_textures=%u geometry_bytes=%zu texture_bytes=%zu index_bytes=%zu index_hits=%llu index_misses=%llu index_upload_bytes=%llu prepare_ms=%.6f upload_ms=%.6f warm_ms=%.6f pos_x=%.6f pos_y=%.6f pos_z=%.6f dir_x=%.6f dir_y=%.6f dir_z=%.6f",Device.dwFrame,unsigned(packetEnabled),c.groups,c.records.size(),c.saved,c.indexCount,c.fallbacks,c.busy,c.warmVertices,c.warmTextures,c.geometry.reservedBytes(),c.textures.reservedBytes(),c.indexCache.reservedBytes(),static_cast<unsigned long long>(c.indexCache.hits-c.indexHits),static_cast<unsigned long long>(c.indexCache.misses-c.indexMisses),static_cast<unsigned long long>(c.indexCache.uploadedBytes-c.indexBytes),c.prepareMs,c.uploadMs,c.warmMs,camera.position.x,camera.position.y,camera.position.z,camera.direction.x,camera.direction.y,camera.direction.z);
            copvr::profileEvent("optimization","material_packets",text);}
        if(streamRequested){const auto& c=copvr::treestream::stream.counters;char text[768];
            const auto& camera=copvr::stereo::cameras[0];
            std::snprintf(text,sizeof(text),"frame=%u enabled=%u ready=%u records=%llu groups=%llu saved_draws=%llu uploads=%llu uploaded_bytes=%llu failures=%llu busy=%llu prepare_ms=%.6f upload_ms=%.6f pos_x=%.6f pos_y=%.6f pos_z=%.6f dir_x=%.6f dir_y=%.6f dir_z=%.6f",Device.dwFrame,unsigned(streamEnabled),unsigned(streamScope.ready),
                static_cast<unsigned long long>(c.records),static_cast<unsigned long long>(c.groups),static_cast<unsigned long long>(c.savedDraws),
                static_cast<unsigned long long>(c.uploads),static_cast<unsigned long long>(c.bytes),static_cast<unsigned long long>(c.failures),static_cast<unsigned long long>(c.busy),c.prepareMs,c.uploadMs,
                camera.position.x,camera.position.y,camera.position.z,camera.direction.x,camera.direction.y,camera.direction.z);
            copvr::profileEvent("optimization","tree_stream",text);
        }
        char text[384];
        std::snprintf(text,sizeof(text),"frame=%u left=%u right=%u shared=%u saved_draws=%u left_groups=%zu right_groups=%zu shared_groups=%u mono_groups=%u plan_ms=%.6f known_state=%u masked_draws=%u masked_groups=%u mono_fbo_groups=%u saved_trees=%u trees_enabled=%u",Device.dwFrame,leftCount,rightCount,shared,shared,leftRuns.size(),rightRuns.size(),sharedGroups,monoGroups,planMs,unsigned(knownState),maskedDraws,maskedGroups,monoFboGroups,sharedTrees,unsigned(shareTrees));
        copvr::profileEvent("optimization","joint_material_primary",text);
    }
#if defined(XR_PLATFORM_ANDROID)
    const auto& uploads=graph.cmd_list.tree.uploads;
    if(uploads.sample)
        Msg("* CoPVR XR_TREES frame=%u shared=%u candidates=%u batched=%u scalarCalls=%u packets=%u",
            Device.dwFrame,sharedTrees,uploads.candidates,uploads.batched,uploads.scalarCalls,uploads.packets);
#if defined(XR_RENDER_GLES)
    if(uploads.sample && copvr::worldleaf::linkedPrograms)
        Msg("* CoPVR XR_LEAVES frame=%u groups=%u draws=%u fallback_groups=%u r8=%u ranges=%u streamed_draws=%u uploads=%u bytes=%u fallback_draws=%u",
            Device.dwFrame,worldGroups,worldDraws,worldFallback,unsigned(r8Leaves),leafCounters.ranges,
            leafCounters.draws,leafCounters.uploads,2u*leafCounters.indices,leafCounters.fallback);
    if(terrainStats)
    {
        Msg("* CoPVR XR_PROGRESSIVE frame=%u active=%u pairs=%u saved_triangles=%u",
            Device.dwFrame,unsigned(pairProgressive),pmSavings.pairs,pmSavings.triangles);
        Msg("* CoPVR XR_TERRAIN_BATCH frame=%u active=%u ranges=%u draws=%u indices=%u",
            Device.dwFrame,unsigned(packGround),groundCounts.before,groundCounts.after,groundCounts.indices);
        const auto* screens=terrainRun.measure?groundLevel.screens.get():nullptr;
        Msg("* CoPVR XR_TERRAIN frame=%u resources=%zu active=%u started=%u sealed=%u invalidated=%u ready=%u sources=%u triangles=%u leaf_tests=%u skipped_draws=%u skipped_triangles=%u cpu_ms=%.4f",
            Device.dwFrame,groundLevel.bindings.size(),unsigned(terrainRun.measure),unsigned(terrainRun.started),
            unsigned(terrainRun.closed),unsigned(terrainRun.started&&!terrainRun.screens),
            screens?unsigned(screens[0].ready)+2u*unsigned(screens[1].ready):0u,
            screens?screens[0].stats.calls+screens[1].stats.calls:0u,
            screens?screens[0].stats.triangles+screens[1].stats.triangles:0u,
            terrainRun.attempts,terrainRun.skipped,terrainRun.triangles,terrainRun.cpuMs);
    }
#endif
#endif
    return true;
}
}
