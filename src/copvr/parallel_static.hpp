#pragma once
#include "copvr/renderer_profile.hpp"
#include "copvr/perf_ab_experiment.hpp"
#include "copvr/render_pass_order.hpp"
#include "xrCore/Threading/TaskManager.hpp"
#include <algorithm>
#include <vector>

// The producer retains all visibility, shader selection, marker, LOD and
// gameplay callbacks. The worker only groups pointer values and sorts copied
// SSA values. It cannot dereference a visual, shader, camera or graph.
namespace xray::render::RENDER_NAMESPACE::parallel_static {
using namespace R_dsgraph;
struct Item { SPass* pass; dxRender_Visual* visual; float ssa; u32 index,visualType; };
struct Work {
    std::vector<Item> items;
    mapNormalPasses_T staging;
    std::vector<mapNormalItems> ordered[SHADER_PASSES_MAX];
    u32 frame{};
    bool ready{};
    double workMs{},waitMs{};
    void build(){
        const double t=copvr::profileClockMs();
        for(const auto& item:items){
            auto& dst=staging[item.index][item.pass];
            dst.emplace_back(_NormalItem{item.ssa,item.visualType,item.visual});
            if(item.ssa>dst.ssa)dst.ssa=item.ssa;
        }
        for(unsigned i=0;i<SHADER_PASSES_MAX;i++){
            auto& map=staging[i];
            auto& orderedPass=ordered[i];
            if(orderedPass.size()<map.size())orderedPass.resize(map.size());
            for(size_t n=0;n<map.size();n++){
                auto& sorted=orderedPass[n];
                auto& raw=map.at_index(n).second;
                sorted.assign(raw.begin(),raw.end());
                sorted.ssa=raw.ssa;
                std::sort(sorted.begin(),sorted.end(),[](const auto& a,const auto& b){return a.ssa>b.ssa;});
            }
        }
        workMs=copvr::profileClockMs()-t;
    }
    void reset(){
        ready=false;items.clear();workMs=waitMs=0;
        for(auto& map:staging){
            for(auto& node:map){node.second.clear();node.second.ssa=0;}
            map.clear();
        }
    }
};
struct Session {
    Work eyes[2];
    R_dsgraph_structure* owner{};
    Task* task{};
    Work* recording{};
    bool enabled{},faulted{};
    void start(R_dsgraph_structure& graph,int eye){
        if(!eye){
            static const bool ab=std::strstr(Core.Params,"-copvr_parallel_static_ab")!=nullptr;
            enabled=!faulted;
            if(ab){
                static copvr::PerfABBlocks blocks;
                if(blocks.update(copvr::profileClockMs()/2.)){
                    char text[160];
                    std::snprintf(text,sizeof text,"frame=%u block=%llu control=%u block_ms=16000",Device.dwFrame,
                        static_cast<unsigned long long>(blocks.block()),unsigned(blocks.control()));
                    copvr::profileEvent("optimization","parallel_static_ab_block",text);
                }
                enabled=enabled&&!blocks.control();
            }
        }
        auto& w=eyes[eye];w.reset();
        if(!enabled||faulted||graph.val_feedback||graph.val_recorder||graph.preserve_for_stereo_eye1)return;
        for(auto& m:graph.mapNormalPasses[0])if(!m.empty())return;
        owner=&graph;recording=&w;w.frame=Device.dwFrame;
    }
    void publish(){
        if(!recording)return;
        auto* job=recording;recording=nullptr;
        if(job->items.size()>=256)task=&TaskScheduler->AddTask([job]{job->build();});
        else job->build();
    }
    void finish(R_dsgraph_structure& graph,int eye){
        if(owner!=&graph)return;
        auto& w=eyes[eye];
        if(task){
            const auto t=copvr::profileClockMs();
            TaskScheduler->Wait(*task);task=nullptr;
            w.waitMs=copvr::profileClockMs()-t;
        }
        owner=nullptr;
        // A dynamic callback can append more static geometry. Preserve that
        // suffix and use ordinary sorting for the entire eye in such a frame.
        bool clean=true;
        for(unsigned i=0;i<SHADER_PASSES_MAX;i++){
            auto& dst=w.staging[i];
            auto& suffix=graph.mapNormalPasses[0][i];
            for(auto& node:suffix){
                clean=false;
                auto& values=dst[node.first];
                values.insert(values.end(),node.second.begin(),node.second.end());
                values.ssa=std::max(values.ssa,node.second.ssa);
            }
            dst.swap_storage(suffix);
        }
        w.ready=clean&&!w.items.empty();
    }
    bool check(R_dsgraph_structure& graph,int eye,bool validate){
        auto& w=eyes[eye];
        if(!w.ready||w.frame!=Device.dwFrame)return false;
        for(unsigned i=0;i<SHADER_PASSES_MAX;i++){
            auto& map=graph.mapNormalPasses[0][i];
            if(map.size()>w.ordered[i].size())return false;
            for(size_t n=0;n<map.size();n++){
                auto& raw=map.at_index(n).second;
                auto& sorted=w.ordered[i][n];
                if(raw.size()!=sorted.size()||raw.ssa!=sorted.ssa)return false;
            }
        }
        if(!validate)return true;
        mapNormalPasses_T baseline;
        for(const auto& item:w.items){
            auto& bucket=baseline[item.index][item.pass];
            bucket.emplace_back(_NormalItem{item.ssa,item.visualType,item.visual});
            if(item.ssa>bucket.ssa)bucket.ssa=item.ssa;
        }
        for(unsigned i=0;i<SHADER_PASSES_MAX;i++){
            auto& map=graph.mapNormalPasses[0][i];
            if(baseline[i].size()!=map.size())return false;
            for(size_t n=0;n<map.size();n++){
                auto& ref=baseline[i].at_index(n);
                if(ref.first!=map.at_index(n).first||ref.second.ssa!=map.at_index(n).second.ssa)return false;
                const auto& sorted=w.ordered[i][n];
                if(ref.second.size()!=sorted.size())return false;
                std::sort(ref.second.begin(),ref.second.end(),[](const auto& a,const auto& b){return a.ssa>b.ssa;});
                for(size_t j=0;j<sorted.size();j++)
                    if(sorted[j].pVisual!=ref.second[j].pVisual||sorted[j].ssa!=ref.second[j].ssa||
                       sorted[j].visualType!=ref.second[j].visualType)return false;
            }
        }
        return true;
    }
    void apply(R_dsgraph_structure& graph,int eye){
        auto& w=eyes[eye];
        for(unsigned i=0;i<SHADER_PASSES_MAX;i++){
            auto& map=graph.mapNormalPasses[0][i];
            for(size_t n=0;n<map.size();n++)map.at_index(n).second.swap(w.ordered[i][n]);
        }
        w.ready=false;
    }
};
inline bool requested(){
    static const bool on=std::strstr(Core.Params,"-copvr_parallel_static")&&std::strstr(Core.Params,"-copvr_joint_static_tree");
    return on;
}
inline thread_local Session session;
}
