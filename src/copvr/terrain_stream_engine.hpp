#pragma once
// Included next to terrain_occlusion_pass.hpp, inside the renderer.
struct GroundPackets
{
    struct Choice {
        const ground::Range* row;
        unsigned selected, offset, count, vertices;
    };
    Choice choices[copvr::indexpackets::maxRanges];
    copvr::indexpackets::Packet<std::uint32_t> packet;
    struct Counts { unsigned before{}, after{}, indices{}; };

    // Preserve the sorted list, each eye's slide windows, all pass bindings
    // and current matrices. On any failure submit the whole run normally.
    bool submit(CBackend& cmd,const MaterialRun& batch,ground::Run& terrain,
        bool track,unsigned eye,Counts& counts)
    {
        const auto& items=*batch.items;
        if(items.size()<4 || items.size()>copvr::indexpackets::maxRanges || !terrain.screens ||
            batch.index || batch.families!=1 || !batch.pass || !batch.pass->pp)return false;
        if(!track){
            const auto shader=copvr::multiview::programs.find(batch.pass->pp->pp);
            if(shader==copvr::multiview::programs.end() || !shader->second.groundOccluder)return false;
        }
        auto& store=copvr::terrainstream::stream;
        packet.begin(store.indices);
        const auto& level=ground::level;
        for(const auto& item:items){
            const auto* visual=item.pVisual;
            if(!visual || (item.visualType!=MT_NORMAL && item.visualType!=MT_PROGRESSIVE) ||
                visual->getType()!=item.visualType)return false;
            const auto known=level.bindings.find(visual);
            if(known==level.bindings.end())return false;
            const auto* slot=store.staging.lookup(known->second);
            if(!slot || known->second>=level.ranges.size())return false;
            const auto& row=level.ranges[known->second];
            const auto* mesh=static_cast<const Fvisual*>(visual);
            if(!mesh->rm_geom || mesh->rm_geom._get()!=row.geometry || (mesh->m_fast && ps_r1_force_geomx) ||
                mesh->iBase!=row.first || mesh->iCount!=row.count || mesh->vBase!=row.base ||
                mesh->vCount!=row.vertices)return false;
            unsigned first=mesh->iBase,vertices=mesh->vCount,tris=mesh->dwPrimitives,selected{};
            if(item.visualType==MT_PROGRESSIVE){
                const float lod=drawLod(item.ssa);
                if(!std::isfinite(lod) || lod<0.f || !static_cast<const FProgressive*>(visual)->
                    stereo_packet_range(lod,first,vertices,tris,selected))return false;
            }
            if(!copvr::terrainstream::acceptsWindow(row,first,vertices,tris))return false;
            const auto offset=first-row.first;
            choices[packet.count()]={&row,selected,offset,tris*3,vertices};
            if(!packet.add(store.vao,row.source.indices.data()+offset,tris*3,slot->base,vertices))return false;
        }
        if(!packet.submit(cmd,g_boundVertexArray))return false;
        counts.before+=packet.count();
        counts.after+=packet.calls();
        counts.indices+=packet.indices();
        const double t=track && terrain.measure?ground::Run::clock():0.;
        auto& states=eye?rightLods:leftLods;
        for(unsigned n=0;n<packet.count();++n){
            const auto& item=items[n];
            const auto& c=choices[n];
            cmd.stat.r.s_static.add(c.vertices);
            if(item.visualType==MT_PROGRESSIVE){
                static_cast<FProgressive*>(item.pVisual)->restore_stereo_lod_state(c.selected);
                captureLod(states,item);
            }
            // Only successfully submitted windows can become occluders.
            if(track)terrain.screens[eye].submit(c.row->source,c.offset,c.count);
        }
        if(track && terrain.measure)terrain.cpuMs+=ground::Run::clock()-t;
        return true;
    }
};
GroundPackets groundPackets;
