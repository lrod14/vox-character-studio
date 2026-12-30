#include "model.hpp"
#include <algorithm>
#include <cmath>

namespace wol::studio {
LodPreview BuildLodPreview(const StudioProject& p, LodTier tier) {
    detail::require(tier<LodTier::Count,"Invalid preview LOD.");
    const int shift=int(tier);
    LodPreview result{kBaseVoxelSizeMeters*(1<<shift),p.height_voxels*kBaseVoxelSizeMeters,{}};
    auto& cells=result.cells;
    for (const auto& layer:p.layers) if (layer.visible) {
        for (auto pos:layer.cuts) cells.erase(pos);
        for (const auto& brick:layer.bricks) {
            auto c=brick.brick_coord;
            for (int i=0;i<512;++i) {
                auto v=brick.voxels[i];
                if (!v.material_id) continue;
                Vec3i pos{8*c.x+i%8,8*c.y+i/8%8,8*c.z+i/64};
                if (layer.kind==VoxelLayerKind::VoxelPaint) {
                    auto it=cells.find(pos);
                    if (it!=cells.end()) it->second.material_id=v.material_id;
                } else cells[pos]=v;
            }
        }
    }
    // Keep the turntable and camera tied to the authored bounds at every tier.
    for (const auto& [pos,v]:cells)
        result.framing_height_m=std::max(result.framing_height_m,
            3*kBaseVoxelSizeMeters*std::max(std::abs(pos.x+.5f),std::abs(pos.z+.5f)));
    if (!shift) return result;

    // Always vote directly from the visible shell. Signed shifts round down
    // across the mirror plane. Keep a real source sample for each rigid pair.
    struct Vote { int count{}; PackedVoxel sample{}; };
    using Binding=std::pair<uint8_t,uint8_t>;
    std::map<Vec3i,std::map<Binding,Vote>> bins;
    for (const auto& [pos,v]:cells) {
        Vec3i q{pos.x>>shift,pos.y>>shift,pos.z>>shift};
        auto& vote=bins[q][{v.material_id,v.bone_id}];
        if (++vote.count==1) vote.sample=v;
    }
    cells.clear();
    for (const auto& [pos,votes]:bins) {
        // Ordered keys break ties consistently across layers and frames.
        auto winner=std::ranges::max_element(votes,{},[](const auto& entry){return entry.second.count;});
        cells.emplace(pos,winner->second.sample);
    }
    return result;
}
} // namespace wol::studio
