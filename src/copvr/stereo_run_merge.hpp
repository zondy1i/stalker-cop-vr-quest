// Included inside the renderer after the legacy material/leaf predicates.
// Reuse per-frame scratch. Ranges refer to indices, never to temporary pointers.
struct StereoRunMerge {
    using Step=copvr::MaterialStereoStep;
    struct Range { size_t begin{},end{}; };
    copvr::StereoAlignment materials,leaves;
    std::vector<Range> ranges;
    std::vector<Step> storage,reference;
    unsigned terrain{},progressive{},fallbacks{},legacy{},planned{};
    bool faulted{};
    static bool sameLeaf(const mapNormalItems& a,const mapNormalItems& b,size_t l,size_t r){
        const auto& x=a[l];const auto& y=b[r];
        if(x.pVisual!=y.pVisual)return false;
        const auto type=x.pVisual->getType();
        if(type==MT_NORMAL||type==MT_TREE_ST)return true;
        const float u=drawLod(x.ssa),v=drawLod(y.ssa);
        if(!std::isfinite(u)||!std::isfinite(v)||u<0.f||v<0.f)return false;
        if(type==MT_TREE_PM){
            const auto* tree=static_cast<FTreeVisual_PM*>(x.pVisual);
            return tree->stereo_selected_lod(u)==tree->stereo_selected_lod(v);
        }
        if(type!=MT_PROGRESSIVE)return false;
        // Render(...,false) always selects the ordinary slide window.
        const auto* mesh=static_cast<FProgressive*>(x.pVisual);
        u32 first{},vertices{},triangles{},left{},right{};
        return mesh->stereo_packet_range(u,first,vertices,triangles,left)&&
            mesh->stereo_packet_range(v,first,vertices,triangles,right)&&left==right;
    }
    static unsigned pairs(const std::vector<Step>& steps){
        unsigned n=0;
        for(auto step:steps)n+=unsigned(step.left!=Step::missing&&step.right!=Step::missing);
        return n;
    }
    static copvr::StereoKey key(const MaterialRun& run){
        return {reinterpret_cast<std::uintptr_t>(run.pass),run.index};
    }
    size_t prepare(size_t i,size_t j,bool trees){
        const auto& left=leftRuns[i];const auto& right=rightRuns[j];
        if(!jointMaterial(left,right,trees,true))return 0;
        const auto& a=*left.items;const auto& b=*right.items;
        const auto begin=storage.size();
        // Many small/singleton groups are already identical.
        bool identical=a.size()==b.size();
        if(identical)for(size_t k=0;k<a.size();++k)if(!sameLeaf(a,b,k,k)){identical=false;break;}
        if(identical){
            for(size_t k=0;k<a.size();++k)storage.push_back({k,k});
        }else{
            if(!leaves.plan(a.size(),b.size(),leafPlan,
                [&](size_t k){return copvr::StereoKey{reinterpret_cast<std::uintptr_t>(a[k].pVisual),0};},
                [&](size_t k){return copvr::StereoKey{reinterpret_cast<std::uintptr_t>(b[k].pVisual),0};},
                [&](size_t l,size_t r){return sameLeaf(a,b,l,r);})){
                ++fallbacks;
                planSharedLeaves(left,right,copvr::multiview::programs.at(left.pass->pp->pp).tree);
            }
            storage.insert(storage.end(),leafPlan.begin(),leafPlan.end());
        }
        ranges[i]={begin,storage.size()};
        return a.size()+b.size()-(storage.size()-begin);
    }
    void reset(){terrain=progressive=fallbacks=legacy=planned=0;}
    bool build(bool trees,bool compare){
        storage.clear();
        ranges.assign(leftRuns.size(),Range{});
        size_t n=0;
        for(const auto& run:leftRuns)n+=run.items->size();
        for(const auto& run:rightRuns)n+=run.items->size();
        storage.reserve(n);
        if(!materials.plan(leftRuns.size(),rightRuns.size(),materialPlan,
            [](size_t i){return key(leftRuns[i]);},[](size_t j){return key(rightRuns[j]);},
            [&](size_t i,size_t j){return prepare(i,j,trees);}))return false;
        for(auto step:materialPlan)if(step.left!=Step::missing&&step.right!=Step::missing){
            const auto span=ranges[step.left];
            planned+=unsigned(leftRuns[step.left].items->size()+rightRuns[step.right].items->size()-(span.end-span.begin));
        }
        if(!compare)return true;
        // Same input, no extra GL work. Only run this oracle on validation frames.
        copvr::materialStereoPlan(leftRuns,rightRuns,reference,[](const auto& a,const auto& b){return a.pass==b.pass&&a.index==b.index;});
        for(auto step:reference)if(step.left!=Step::missing&&step.right!=Step::missing){
            const auto& a=leftRuns[step.left];const auto& b=rightRuns[step.right];
            if(!jointMaterial(a,b,trees))continue;
            planSharedLeaves(a,b,copvr::multiview::programs.at(a.pass->pp->pp).tree);
            legacy+=pairs(leafPlan);
        }
        return planned>=legacy;
    }
    void select(size_t i){
        const auto span=ranges[i];
        leafPlan.assign(storage.begin()+span.begin,storage.begin()+span.end);
    }
};
StereoRunMerge stereoMerge;
