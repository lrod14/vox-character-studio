#include "model.hpp"
#include <algorithm>
#include <utility>

namespace wol::studio {
namespace {
int reservedEnd(const StudioProject& p) {
    return p.isPiece() ? 4 : p.grid==GridProfile::Hero ? 3 : 11;
}

class PaletteEdit final : public IStudioCommand {
    std::vector<VoxelMaterialDef> other;
public:
    explicit PaletteEdit(std::vector<VoxelMaterialDef> next) : other(std::move(next)) {}
    const char* GetLabel() const override { return "Palette change"; }
    void Execute(StudioProject& p) override { p.material_lut.swap(other); }
    void Undo(StudioProject& p) override { Execute(p); }
};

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
    dirty=true;
    undone.clear();
    if (done.size()>128) done.erase(done.begin());
}

// The detail launcher starts with a fresh Hero. Stage ordinary one-cell
// brush edits so the entire sample can be undone as a single command.
bool CommandHistory::AddHeroSample(StudioProject& p) {
    if (p.grid!=GridProfile::Hero || p.material_lut.size()!=3) return false;
    auto next=p;
    next.material_lut.push_back({4,"obsidian","Obsidian","metal",{.05f,.12f,.2f},.35f,.55f});
    next.material_lut.push_back({5,"brass","Sun brass","metal",{1.f,.63f,.19f},.32f,.45f});
    next.material_lut.push_back({6,"aqua","Arc light","emissive",{.04f,.83f,1.f},.3f,0,1.5f});
    auto cells=BuildLodPreview(p,LodTier::Lod0_2_5cm).cells;
    CommandHistory strokes;
    SculptBrushState paint{SculptTool::PaintColor,1,BrushShape::Cube,true};
    SculptBrushState raise{SculptTool::Extrude,1,BrushShape::Cube,true};
    for (int x=0;x<26;++x) for (int y=-14;y<=14;++y) {
        int radius=x+std::abs(y)*3/4;
        int stripe=y-x/3;
        bool wing=x>=10 && stripe>=-6 && stripe<=3 && x<=25+std::min(0,stripe);
        if (radius>10 && !wing) continue;
        int z=30;
        while (z>0 && !cells.contains({x,230+y,z})) --z;
        if (!z) return false;
        paint.active_material_id=radius<=3 ? 6 : radius==6 || radius==9 ? 5 :
                                 wing && (stripe==2 || stripe==-1 || stripe==-4) ? 5 : 4;
        int depth=radius<=3 ? 3 : paint.active_material_id==5 ? 2 : 1;
        for (int i=0;i<depth;++i,++z)
            if (!strokes.Apply(next,{{x,230+y,z},{x,230+y,z+1}},raise)) return false;
        if (!strokes.Apply(next,{{x,230+y,z},{x,230+y,z+1}},paint)) return false;
    }
    Commit(p,std::make_unique<ProjectEdit>(std::move(next),"Winged crest"));
    return true;
}

int AvailableMaterials(const StudioProject& p) {
    int count=(p.isPiece() ? 32 : 255)-reservedEnd(p);
    for (auto& m:p.material_lut) count-=m.id>reservedEnd(p);
    return count;
}

int CommandHistory::AddMaterial(StudioProject& p,VoxelMaterialDef value) {
    detail::validateSwatchName(value);
    detail::validateMaterial(value);
    auto next=p.material_lut;
    int id=reservedEnd(p)+1;
    while (id<=255 && std::ranges::find(next,id,&VoxelMaterialDef::id)!=next.end()) ++id;
    detail::require(id<=(p.isPiece() ? 32 : 255),p.isPiece() ?
        "Piece full (32). Clean unused swatches." : "Project full (255 including reserved). Clean unused swatches.");
    value.id=uint8_t(id);
    value.key="swatch_"+std::to_string(id);
    while (std::ranges::find(next,value.key,&VoxelMaterialDef::key)!=next.end()) value.key+="_";
    next.push_back(std::move(value));
    Commit(p,std::make_unique<PaletteEdit>(std::move(next)));
    return int(p.material_lut.size()-1);
}

size_t CommandHistory::CleanMaterials(StudioProject& p) {
    auto used=detail::referencedMaterials(p);
    auto next=p.material_lut;
    auto removed=std::erase_if(next,[&](const auto& m) {
        return m.id>reservedEnd(p) && !used[m.id] &&
               (p.isPiece() || m.key.starts_with("swatch_") || m.key.starts_with("voxel_") ||
                m.key.starts_with("sampled_kit_"));
    });
    if (removed) Commit(p,std::make_unique<PaletteEdit>(std::move(next)));
    return removed;
}

bool CommandHistory::EditMaterial(StudioProject& p,const VoxelMaterialDef& value) {
    auto it=std::ranges::find(p.material_lut,value.id,&VoxelMaterialDef::id);
    if (it==p.material_lut.end() || *it==value || it->key!=value.key) return false;
    if (it->display_name!=value.display_name) detail::validateSwatchName(value);
    detail::validateMaterial(value);
    Commit(p,std::make_unique<MaterialEdit>(it-p.material_lut.begin(),value));
    return true;
}

bool CommandHistory::SetHeroFinish(StudioProject& p,HeroFinish finish) {
    const char* key="meridian_trim";
    std::array<float,3> rgb;
    switch (finish) {
        case HeroFinish::Gold: rgb={1,.63f,.2f}; break;
        case HeroFinish::Coral: rgb={1,.12f,.25f}; break;
        case HeroFinish::Teal: key="meridian_blue"; rgb={.055f,.36f,.46f}; break;
        case HeroFinish::Violet: key="meridian_blue"; rgb={.36f,.16f,.62f}; break;
        case HeroFinish::Ice: key="meridian_light"; rgb={.14f,.94f,1}; break;
        case HeroFinish::Ember: key="meridian_light"; rgb={1,.33f,.04f}; break;
        default: return false;
    }
    auto it=std::ranges::find(p.material_lut,key,&VoxelMaterialDef::key);
    if (p.grid!=GridProfile::Hero || it==p.material_lut.end() || it->albedo_rgb==rgb) return false;
    auto value=*it;
    value.albedo_rgb=rgb;
    auto armor=[](const VoxelLayer& l) {
        return l.kind==VoxelLayerKind::ModularOutfit &&
               std::ranges::any_of(kSlots,[&](auto& s){ return l.name==std::string("Studio ")+s.label; });
    };
    bool shared=false, worn=false;
    for (auto& l:p.layers) for (auto& b:l.bricks)
        if (std::ranges::find(b.voxels,it->id,&PackedVoxel::material_id)!=b.voxels.end()) {
            if (armor(l)) worn=true;
            else shared=true;
        }
    if (!worn) return false;
    if (!shared) return EditMaterial(p,value);

    // A brush may have sampled the kit onto the body. Separate the kit
    // material without touching any painted cell or changing its color.
    int id=255;
    while (id && std::ranges::find(p.material_lut,id,&VoxelMaterialDef::id)!=p.material_lut.end()) --id;
    if (!id) return false;
    auto next=p;
    next.material_lut[it-p.material_lut.begin()].key="sampled_kit_"+std::to_string(it->id);
    value.id=uint8_t(id);
    next.material_lut.push_back(value);
    for (auto& l:next.layers) if (armor(l))
        for (auto& b:l.bricks) for (auto& v:b.voxels)
            if (v.material_id==it->id) v.material_id=value.id;
    Commit(p,std::make_unique<ProjectEdit>(std::move(next),"Separate kit material"));
    return true;
}

void CommandHistory::ReplaceDraft(StudioProject& p,StudioProject next) {
    Commit(p,std::make_unique<ProjectEdit>(std::move(next),"Equipment fit"));
}

bool CommandHistory::WearChest(StudioCore& core,StudioProject& p,const StudioProject& piece) {
    auto next=p;
    if (!core.AttachChest(next,piece)) return false;
    Commit(p,std::make_unique<ProjectEdit>(std::move(next),"Equip crafted piece"));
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
    dirty=true;
    return true;
}

bool CommandHistory::Redo(StudioProject& p) {
    if (undone.empty()) return false;
    undone.back()->Execute(p);
    done.push_back(std::move(undone.back()));
    undone.pop_back();
    dirty=true;
    return true;
}
} // namespace wol::studio
