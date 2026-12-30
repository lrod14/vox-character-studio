#include "model.hpp"
#include <algorithm>
#include <ranges>
#include <cstdlib>

namespace wol::studio {
namespace {
Vec3i brickOf(Vec3i p) { return {p.x>>3,p.y>>3,p.z>>3}; }
int offset(Vec3i p) { return (p.x&7)+8*(p.y&7)+64*(p.z&7); }

struct Surface {
    const VoxelLayer* layer{};
    PackedVoxel voxel{};
};

Surface surface(const StudioProject& p, Vec3i pos) {
    for (auto& l : p.layers | std::views::reverse) if (l.visible) {
        for (auto& b : l.bricks) if (b.brick_coord==brickOf(pos)) {
            auto v=b.voxels[offset(pos)];
            if (v.material_id) return {&l,v};
        }
        if (l.cuts.contains(pos)) break;
    }
    return {};
}

// The host resets history when replacing the project or changing its layer layout.
class SculptCommand final : public IStudioCommand {
    size_t layer;
    Vec3i pos;
    PackedVoxel voxel;
    bool add, mask;

    void write(StudioProject& p, bool insert) const {
        auto& l=p.layers.at(layer);
        if (mask) {
            if (insert) l.cuts.erase(pos);
            else l.cuts.insert(pos);
            return;
        }
        auto& bricks=l.bricks;
        auto coord=brickOf(pos);
        int i=offset(pos);
        auto it=std::ranges::find_if(bricks,[&](auto& b) {
            if (b.brick_coord!=coord) return false;
            if (!insert) return b.voxels[i].material_id!=0;
            // Bricks at the same coordinate can belong to distinct bones.
            return std::ranges::all_of(b.voxels,[&](auto v) {
                return !v.material_id || v.bone_id==voxel.bone_id;
            });
        });
        if (insert) {
            if (it==bricks.end()) {
                bricks.push_back({coord});
                it=bricks.end()-1;
            }
            it->voxels[i]=voxel;
            ++it->occupied_count;
            ++p.integrity.total_shell_voxels;
        } else {
            it->voxels[i]={};
            if (!--it->occupied_count) bricks.erase(it);
            --p.integrity.total_shell_voxels;
        }
    }
public:
    SculptCommand(size_t index,Vec3i target,PackedVoxel v,bool adding,bool cutting)
        : layer(index),pos(target),voxel(v),add(adding),mask(cutting) {}
    const char* GetLabel() const override { return add ? "Add voxel" : "Subtract voxel"; }
    void Execute(StudioProject& p) override { write(p,add); }
    void Undo(StudioProject& p) override { write(p,!add); }
};

std::optional<SculptCommand> plan(const StudioProject& p, CellHit hit, SculptTool tool) {
    bool add=tool==SculptTool::AddBrush;
    if (!add && tool!=SculptTool::SubtractChisel) return {};
    auto l=std::ranges::find(p.layers,VoxelLayerKind::CustomSculpt,&VoxelLayer::kind);
    if (l==p.layers.end() || !l->visible || l->locked) return {};
    auto source=surface(p,hit.position);
    if (!source.layer || source.layer->locked || (source.voxel.flags&2) || source.layer > &*l) return {};
    auto pos=add ? hit.adjacent : hit.position;
    bool mask=!add && source.layer!=&*l;
    if (mask && l->cuts.size()>=kMaxCharacterShellVoxels) return {};
    if (add) {
        auto a=hit.position;
        if (std::abs(pos.x-a.x)+std::abs(pos.y-a.y)+std::abs(pos.z-a.z)!=1 ||
            pos.y<0 || surface(p,pos).layer || p.integrity.total_shell_voxels>=kMaxCharacterShellVoxels)
            return {};
        source.voxel.color_jitter=detail::jitterAt(pos);
    }
    return SculptCommand(l-p.layers.begin(),pos,source.voxel,add,mask);
}
} // namespace

bool SculptHistory::CanApply(const StudioProject& p, CellHit hit, SculptTool tool) {
    return plan(p,hit,tool).has_value();
}

bool SculptHistory::Apply(StudioProject& p, CellHit hit, SculptTool tool) {
    auto command=plan(p,hit,tool);
    if (!command) return false;
    done.push_back(std::make_unique<SculptCommand>(*command));
    done.back()->Execute(p);
    undone.clear();
    return true;
}

bool SculptHistory::Undo(StudioProject& p) {
    if (done.empty()) return false;
    done.back()->Undo(p);
    undone.push_back(std::move(done.back()));
    done.pop_back();
    return true;
}

bool SculptHistory::Redo(StudioProject& p) {
    if (undone.empty()) return false;
    undone.back()->Execute(p);
    done.push_back(std::move(undone.back()));
    undone.pop_back();
    return true;
}
} // namespace wol::studio
