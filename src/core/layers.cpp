#include "model.hpp"
#include <algorithm>

namespace wol::studio {
namespace {
class LayerCommand final : public IStudioCommand {
    size_t index;
    LayerAction action;
    VoxelLayer saved;
    uint32_t count{};
    bool removePart{};
    std::map<size_t,std::vector<SparseBrick8x8x8>> paintChanges;
    void swapPaint(StudioProject& p) {
        for (auto& [i,bricks]:paintChanges) p.layers.at(i).bricks.swap(bricks);
    }
    decltype(StudioProject::attached_modular_parts) attachments;

public:
    LayerCommand(size_t i, LayerAction op) : index(i), action(op) {}
    const char* GetLabel() const override { return "Layer edit"; }

    // A paint override belongs to the underlying body or sculpt, even when
    // an outfit obscures it. Clearing unrelated layers must leave it intact.
    bool prepareClear(const StudioProject& p) {
        auto kind=p.layers[index].kind;
        if (kind==VoxelLayerKind::VoxelPaint || kind==VoxelLayerKind::ModularOutfit) return true;
        std::set<Vec3i> removed, remaining;
        auto position=[](Vec3i c,int i) { return Vec3i{8*c.x+i%8,8*c.y+i/8%8,8*c.z+i/64}; };
        for (size_t j=0;j<p.layers.size();++j) {
            auto& l=p.layers[j];
            if (l.kind==VoxelLayerKind::VoxelPaint || l.kind==VoxelLayerKind::ModularOutfit) continue;
            auto& cells=j==index ? removed : remaining;
            // Hidden or cut supports can reappear when visibility changes.
            for (auto& b:l.bricks) for (int i=0;i<512;++i)
                if (b.voxels[i].material_id) cells.insert(position(b.brick_coord,i));
        }
        for (size_t j=0;j<p.layers.size();++j) {
            auto& l=p.layers[j];
            if (l.kind!=VoxelLayerKind::VoxelPaint) continue;
            auto next=l.bricks;
            bool changed=false;
            for (auto& b:next) for (int i=0;i<512;++i) {
                auto& v=b.voxels[i];
                if (!v.material_id) continue;
                auto pos=position(b.brick_coord,i);
                if (!removed.contains(pos) || remaining.contains(pos)) continue;
                if (!l.visible || l.locked || (v.flags&2)) return false;
                v={};
                --b.occupied_count;
                changed=true;
            }
            if (changed) {
                std::erase_if(next,[](const auto& b){ return !b.occupied_count; });
                paintChanges.emplace(j,std::move(next));
            }
        }
        return true;
    }

    void Execute(StudioProject& p) override {
        auto& layer=p.layers.at(index);
        if (action==LayerAction::Visibility) { layer.visible=!layer.visible; return; }
        if (action==LayerAction::Lock) { layer.locked=!layer.locked; return; }

        swapPaint(p);
        count=p.integrity.total_shell_voxels;
        if (layer.kind!=VoxelLayerKind::VoxelPaint)
            for (auto& b:layer.bricks) p.integrity.total_shell_voxels-=b.occupied_count;
        saved=std::move(layer);
        // Catalog slots must become available again. Keep palette IDs stable for undo.
        if (saved.kind==VoxelLayerKind::ModularOutfit) {
            for (auto& slot:kSlots) if (saved.name==std::string("Studio ")+slot.label) {
                removePart=true;
                attachments=p.attached_modular_parts;
                p.attached_modular_parts.erase(slot.socket);
                if (slot.socket==std::string("socket_shoulder_l"))
                    p.attached_modular_parts.erase("socket_shoulder_r");
                p.layers.erase(p.layers.begin()+index);
                return;
            }
        }
        layer={saved.name,saved.kind,saved.visible,saved.locked};
    }
    void Undo(StudioProject& p) override {
        if (action!=LayerAction::Clear) { Execute(p); return; }
        if (removePart) {
            p.layers.insert(p.layers.begin()+index,std::move(saved));
            p.attached_modular_parts=std::move(attachments);
        } else p.layers.at(index)=std::move(saved);
        swapPaint(p);
        p.integrity.total_shell_voxels=count;
    }
};
} // namespace

bool CommandHistory::EditLayer(StudioProject& p,size_t index,LayerAction action) {
    if (index>=p.layers.size()) return false;
    auto& layer=p.layers[index];
    if (action==LayerAction::Clear) {
        if (layer.locked || (layer.bricks.empty() && layer.cuts.empty())) return false;
        uint32_t cells=0;
        for (auto& b:layer.bricks) {
            cells+=b.occupied_count;
            for (auto v:b.voxels) if (v.material_id && (v.flags&2)) return false;
        }
        if (layer.kind!=VoxelLayerKind::VoxelPaint && cells>=(layer.kind==VoxelLayerKind::ModularOutfit ? p.integrity.total_shell_voxels : p.bodyCells())) return false;
    }
    auto command=std::make_unique<LayerCommand>(index,action);
    if (action==LayerAction::Clear && !command->prepareClear(p)) return false;
    Commit(p,std::move(command));
    return true;
}

bool StudioCore::ExportLayerJson(const StudioProject& p,size_t index,size_t socket,const std::string& path) const {
    if (p.grid==GridProfile::Hero) {
        last_error="Layer parts require Classic. Save the Hero project as JSON.";
        return false;
    }
    if (index>=p.layers.size() || socket>=p.sockets.size() || p.layers[index].bricks.empty()) {
        last_error="Select a layer with voxels and an attachment socket.";
        return false;
    }
    // A standalone part contains positive cells only. Paint becomes a materialized
    // patch and subtraction masks remain in the source project.
    auto& layer=p.layers[index];
    auto part=detail::baseProject(p.height_voxels);
    part.grid=p.grid;
    part.asset_category="modular_part";
    part.asset_name=layer.name;
    part.base_source=BaseAssetSource::LoadedProject;
    part.sockets={p.sockets[socket]};
    part.layers.front().bricks=layer.bricks;
    std::array<bool,256> used{};
    for (auto& b:layer.bricks)
        for (auto v:b.voxels) used[v.material_id]=true;
    for (auto& m:p.material_lut) if (used[m.id]) part.material_lut.push_back(m);
    return SaveProjectJson(part,path);
}
} // namespace wol::studio
