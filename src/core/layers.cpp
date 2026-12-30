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
    decltype(StudioProject::attached_modular_parts) attachments;

public:
    LayerCommand(size_t i, LayerAction op) : index(i), action(op) {}
    const char* GetLabel() const override { return "Layer edit"; }

    void Execute(StudioProject& p) override {
        auto& layer=p.layers.at(index);
        if (action==LayerAction::Visibility) { layer.visible=!layer.visible; return; }
        if (action==LayerAction::Lock) { layer.locked=!layer.locked; return; }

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
        p.integrity.total_shell_voxels=count;
    }
};
} // namespace

bool SculptHistory::EditLayer(StudioProject& p,size_t index,LayerAction action) {
    if (index>=p.layers.size()) return false;
    auto& layer=p.layers[index];
    if (action==LayerAction::Clear) {
        if (layer.locked || (layer.bricks.empty() && layer.cuts.empty())) return false;
        uint32_t cells=0;
        for (auto& b:layer.bricks) {
            cells+=b.occupied_count;
            for (auto v:b.voxels) if (v.material_id && (v.flags&2)) return false;
        }
        if (layer.kind!=VoxelLayerKind::VoxelPaint && cells>=p.integrity.total_shell_voxels) return false;
    }
    done.push_back(std::make_unique<LayerCommand>(index,action));
    done.back()->Execute(p);
    undone.clear();
    return true;
}

bool StudioCore::ExportLayerJson(const StudioProject& p,size_t index,size_t socket,const std::string& path) const {
    if (index>=p.layers.size() || socket>=p.sockets.size() || p.layers[index].bricks.empty()) {
        last_error="Select a layer with voxels and an attachment socket.";
        return false;
    }
    // A standalone part contains positive cells only. Paint becomes a materialized
    // patch and subtraction masks remain in the source project.
    auto& layer=p.layers[index];
    auto part=detail::baseProject(p.height_voxels);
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
