#include "model.hpp"
#include <algorithm>
#include <cmath>

namespace wol::studio {
namespace {
void reduce(detail::Grid& cells,int shift,const std::array<int,256>& priority,bool legacy) {
    // Each candidate is a real rigid binding. Signed shifts floor negative coordinates.
    struct Vote { int count{},rank{}; PackedVoxel sample{}; };
    using Binding=std::pair<uint8_t,uint8_t>;
    std::map<Vec3i,std::map<Binding,Vote>> bins;
    for (const auto& [pos,v]:cells) {
        Vec3i q{pos.x>>shift,pos.y>>shift,pos.z>>shift};
        auto& vote=bins[q][{v.material_id,v.bone_id}];
        int rank=legacy ? 0 : (v.flags&1) ? 2 : priority[v.material_id];
        if (++vote.count==1 || rank>vote.rank) {
            vote.rank=rank;
            vote.sample=v;
        }
    }
    cells.clear();
    for (const auto& [pos,votes]:bins) {
        auto winner=std::ranges::max_element(votes,{},[](const auto& entry){
            return std::pair{entry.second.count,entry.second.rank};
        });
        cells.emplace(pos,winner->second.sample);
    }
}
} // namespace

LodPreview detail::buildLod(const StudioProject& p, LodTier tier,bool legacyDirect,std::set<Vec3i>* equipment,
                            bool bodyOnly) {
    detail::require(tier<LodTier::Count,"Invalid preview LOD.");
    const int shift=int(tier);
    LodPreview result{p.voxelMeters()*(1<<shift),p.height_voxels*p.voxelMeters(),{}};
    auto& cells=result.cells;
    for (const auto& layer:p.layers) if (layer.visible) {
        if (bodyOnly && layer.kind==VoxelLayerKind::ModularOutfit) continue;
        for (auto pos:layer.cuts) {
            cells.erase(pos);
            if (equipment) equipment->erase(pos);
        }
        for (const auto& brick:layer.bricks) {
            auto c=brick.brick_coord;
            for (int i=0;i<512;++i) {
                auto v=brick.voxels[i];
                if (!v.material_id) continue;
                Vec3i pos{8*c.x+i%8,8*c.y+i/8%8,8*c.z+i/64};
                if (layer.kind==VoxelLayerKind::VoxelPaint) {
                    auto it=cells.find(pos);
                    if (it!=cells.end()) it->second.material_id=v.material_id;
                } else {
                    cells[pos]=v;
                    if (equipment) {
                        if (layer.kind==VoxelLayerKind::ModularOutfit) equipment->insert(pos);
                        else equipment->erase(pos);
                    }
                }
            }
        }
    }
    // Keep the turntable and camera tied to the authored bounds at every tier.
    for (const auto& [pos,v]:cells)
        result.framing_height_m=std::max(result.framing_height_m,
            3*p.voxelMeters()*std::max(std::abs(pos.x+.5f),std::abs(pos.z+.5f)));
    if (!shift) return result;

    std::array<int,256> priority{};
    for (const auto& m:p.material_lut) {
        bool eye=m.key=="inset" || m.key=="eye" || m.category=="eye";
        priority[m.id]=m.emissive>0 ? 2 : (eye || m.metallic>0 ? 1 : 0);
    }
    if (legacyDirect) reduce(cells,shift,priority,true);
    else for (int i=0;i<shift;++i) reduce(cells,1,priority,false);
    return result;
}

LodPreview BuildLodPreview(const StudioProject& p,LodTier tier) {
    return detail::buildLod(p,tier,false);
}
} // namespace wol::studio
