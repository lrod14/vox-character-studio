#include "voxel_character_studio.hpp"
#include <algorithm>
#include <utility>

namespace wol::studio {
namespace {
class MaterialEdit final : public IStudioCommand {
    size_t index;
    VoxelMaterialDef other;
public:
    MaterialEdit(size_t i,const VoxelMaterialDef& value) : index(i),other(value) {}
    const char* GetLabel() const override { return "Material edit"; }
    void Execute(StudioProject& p) override { std::swap(p.material_lut.at(index),other); }
    void Undo(StudioProject& p) override { Execute(p); }
};

// Assembly can reorder layers, add sockets and recycle material IDs. Swap a
// single staged state so the whole operation succeeds or fails together.
class ProjectEdit final : public IStudioCommand {
    StudioProject other;
    const char* label;
public:
    ProjectEdit(StudioProject&& next,const char* name) : other(std::move(next)),label(name) {}
    const char* GetLabel() const override { return label; }
    void Execute(StudioProject& p) override { std::swap(p,other); }
    void Undo(StudioProject& p) override { Execute(p); }
};
} // namespace

void CommandHistory::Commit(StudioProject& p,std::unique_ptr<IStudioCommand> command) {
    done.push_back(std::move(command));
    done.back()->Execute(p);
    undone.clear();
    if (done.size()>128) done.erase(done.begin());
}

bool CommandHistory::EditMaterial(StudioProject& p,const VoxelMaterialDef& value) {
    auto it=std::ranges::find(p.material_lut,value.id,&VoxelMaterialDef::id);
    if (it==p.material_lut.end() || *it==value || it->key!=value.key) return false;
    Commit(p,std::make_unique<MaterialEdit>(it-p.material_lut.begin(),value));
    return true;
}

bool CommandHistory::Equip(StudioCore& core,StudioProject& p,Slot slot,int variant,bool wholeSet) {
    auto next=p;
    bool changed=false;
    for (int i=0;i<int(Slot::Count);++i) {
        if (!wholeSet && Slot(i)!=slot) continue;
        if (core.Equipped(next,Slot(i))==variant && variant>=0 && variant<=2) continue;
        if (!core.Equip(next,Slot(i),variant)) return false;
        changed=true;
    }
    if (changed) Commit(p,std::make_unique<ProjectEdit>(std::move(next),wholeSet ? "Outfit set" : "Equipment change"));
    return true;
}

int CommandHistory::MakeUnique(StudioCore& core,StudioProject& p,Vec3i pos) {
    auto next=p;
    int index=core.MaterialAt(next,pos,true);
    if (index>=0 && next.material_lut.size()!=p.material_lut.size())
        Commit(p,std::make_unique<ProjectEdit>(std::move(next),"Unique material"));
    return index;
}

bool CommandHistory::Undo(StudioProject& p) {
    if (done.empty()) return false;
    done.back()->Undo(p);
    undone.push_back(std::move(done.back()));
    done.pop_back();
    return true;
}

bool CommandHistory::Redo(StudioProject& p) {
    if (undone.empty()) return false;
    undone.back()->Execute(p);
    done.push_back(std::move(undone.back()));
    undone.pop_back();
    return true;
}
} // namespace wol::studio
