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

PackedVoxel cellAt(const VoxelLayer& l, Vec3i pos) {
    for (auto& b:l.bricks) if (b.brick_coord==brickOf(pos)) {
        auto v=b.voxels[offset(pos)];
        if (v.material_id) return v;
    }
    return {};
}

Surface surface(const StudioProject& p, Vec3i pos) {
    for (auto& l : p.layers | std::views::reverse) if (l.visible) {
        if (l.kind==VoxelLayerKind::VoxelPaint) continue;
        auto v=cellAt(l,pos);
        if (v.material_id) return {&l,v};
        if (l.cuts.contains(pos)) break;
    }
    return {};
}

// Structural commands restore the layer order before earlier strokes replay.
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
            if (l.kind!=VoxelLayerKind::VoxelPaint) ++p.integrity.total_shell_voxels;
        } else {
            it->voxels[i]={};
            if (!--it->occupied_count) bricks.erase(it);
            if (l.kind!=VoxelLayerKind::VoxelPaint) --p.integrity.total_shell_voxels;
        }
    }
public:
    Vec3i Position() const { return pos; }
    SculptCommand(size_t index,Vec3i target,PackedVoxel v,bool adding,bool cutting)
        : layer(index),pos(target),voxel(v),add(adding),mask(cutting) {}
    const char* GetLabel() const override { return add ? "Add voxel" : "Subtract voxel"; }
    void Execute(StudioProject& p) override { write(p,add); }
    void Undo(StudioProject& p) override { write(p,!add); }
};

class Stroke final : public IStudioCommand {
public:
    std::vector<SculptCommand> edits;
    const char* GetLabel() const override { return "Sculpt stroke"; }
    void Execute(StudioProject& p) override {
        for (auto& edit:edits) edit.Execute(p);
    }
    void Undo(StudioProject& p) override {
        for (auto& edit:edits | std::views::reverse) edit.Undo(p);
    }
};

Vec3i mirror(Vec3i pos) { return {-pos.x-1,pos.y,pos.z}; }

// Only trim exposed tips and corners with solid backing on the same segment.
// A flat, hollow mannequin shell and straight ridges must survive smoothing.
bool canErode(const StudioProject& p, Vec3i cell, Vec3i normal, uint8_t bone) {
    auto at=[&](Vec3i delta,int sign) {
        return surface(p,{cell.x+sign*delta.x,cell.y+sign*delta.y,cell.z+sign*delta.z});
    };
    auto backing=at(normal,-1);
    if (!backing.layer || backing.voxel.bone_id!=bone || at(normal,1).layer) return false;
    constexpr Vec3i axes[]={{1,0,0},{0,1,0},{0,0,1}};
    for (auto axis:axes) {
        if (axis.x*normal.x || axis.y*normal.y || axis.z*normal.z) continue;
        if (at(axis,-1).layer && at(axis,1).layer) return false;
    }
    return true;
}

Stroke plan(const StudioProject& p, std::span<const CellHit> hits, const SculptBrushState& brush,
            const VisibilityTest& visible,StrokeFeedback* feedback=nullptr) {
    auto reject=[&](Vec3i pos,const char* reason) {
        if (!feedback) return;
        feedback->rejected.insert(pos);
        if (feedback->reason.empty()) feedback->reason=reason;
    };
    auto abortStroke=[&](const char* reason) {
        if (feedback) {
            feedback->rejected.clear();
            feedback->reason=reason;
            for (auto h:hits) feedback->rejected.insert(h.position);
        }
        return Stroke{};
    };
    bool extrude=brush.active_tool==SculptTool::Extrude;
    bool smooth=brush.active_tool==SculptTool::SmoothErode;
    bool add=brush.active_tool==SculptTool::AddBrush || extrude;
    int n=brush.brush_size_voxels;
    bool paint=brush.active_tool==SculptTool::PaintColor;
    bool erase=brush.active_tool==SculptTool::Erase;
    if ((!add && !smooth && !paint && !erase && brush.active_tool!=SculptTool::SubtractChisel) || n<1 || n>7) return {};
    auto overlay=std::ranges::find(p.layers,VoxelLayerKind::VoxelPaint,&VoxelLayer::kind);
    if ((paint || erase) && (overlay==p.layers.end() || !overlay->visible || overlay->locked))
        return abortStroke("Show and unlock the paint layer");
    if (paint && std::ranges::find(p.material_lut,brush.active_material_id,&VoxelMaterialDef::id)==p.material_lut.end())
        return abortStroke("Select an available paint material");
    auto l=p.layers.begin()+p.sculptIndex();
    if (l==p.layers.end() || ((!paint && !erase) && (!l->visible || l->locked)))
        return abortStroke("Show and unlock the sculpt layer");
    auto editable=[&](Surface s) {
        return s.layer && s.layer<=&*l && !s.layer->locked && !(s.voxel.flags&2);
    };
    auto visibleVoxel=[&](Surface s,Vec3i pos) {
        if (overlay!=p.layers.end() && overlay->visible) {
            if (auto v=cellAt(*overlay,pos); v.material_id) s.voxel.material_id=v.material_id;
        }
        return s.voxel;
    };
    // Anchor at the selected face. Add grows outwards, Subtract cuts inwards.
    Stroke stroke;
    std::set<Vec3i> seen;
    size_t cuts=l->cuts.size(), count=p.bodyCells();
    bool overBudget=false;
    const auto slot=p.isPiece() ? StudioCore::PieceSlot(p) : Slot::Count;
    // All stamps see the same pre-gesture geometry. Count each target once.
    std::map<std::pair<Vec3i,Vec3i>,bool> visibility;
    int slices=(extrude || smooth || paint || erase) ? 1 : n;
    for (auto hit:hits) {
        auto a=hit.position, b=hit.adjacent;
        Vec3i normal{b.x-a.x,b.y-a.y,b.z-a.z};
        if (std::abs(normal.x)+std::abs(normal.y)+std::abs(normal.z)!=1) continue;
        if (p.isPiece() && brush.equipmentSide && (a.x<0 ? -1 : 1)!=brush.equipmentSide) {
            reject(a,"Switch sides or select Both"); continue;
        }
        auto source=surface(p,a);
        if (!editable(source)) { reject(a,"Unlock this surface or edit the equipped piece"); continue; }
        auto opposite=brush.symmetry_x ? surface(p,mirror(a)) : Surface{};
        if (brush.symmetry_x && !editable(opposite)) { reject(a,"No editable opposite cell - turn off mirror"); continue; }
        // A large stamp cannot skip an empty or occluded column to reach
        // a disconnected coplanar surface beyond it.
        auto connected=[&](Vec3i pos) {
            int steps=std::max({std::abs(pos.x-a.x),std::abs(pos.y-a.y),std::abs(pos.z-a.z)});
            for (int k=1;k<=steps;++k) {
                Vec3i c{a.x+(pos.x-a.x)*k/steps,a.y+(pos.y-a.y)*k/steps,a.z+(pos.z-a.z)*k/steps};
                if (!editable(surface(p,c)) || surface(p,{c.x+normal.x,c.y+normal.y,c.z+normal.z}).layer) return false;
                if (visible) {
                    auto [it,fresh]=visibility.try_emplace(std::pair{c,normal});
                    if (fresh) it->second=visible({c,{c.x+normal.x,c.y+normal.y,c.z+normal.z}});
                    if (!it->second) return false;
                }
            }
            return true;
        };
        for (int depth=0;depth<slices;++depth) for (int u=0;u<n;++u) for (int v=0;v<n;++v) {
            auto square=[](int x){ return x*x; };
            int radius2=square(2*u-n+1)+square(2*v-n+1);
            if (brush.shape==BrushShape::Sphere && radius2+(slices==1 ? 0 : square(2*depth-n+1))>n*n) continue;
            if (brush.shape==BrushShape::Cylinder && radius2>n*(n-1)) continue;
            int d=add ? depth+1 : -depth;
            int i=u-(n-1)/2, j=v-(n-1)/2;
            Vec3i pos{a.x+(normal.x ? d*normal.x : i),
                      a.y+(normal.y ? d*normal.y : normal.x ? i : j),
                      a.z+(normal.z ? d*normal.z : j)};
            if ((paint || erase) && !seen.contains(pos) && !connected(pos)) {
                if (auto s=surface(p,pos); s.layer && !editable(s)) reject(pos,"Unlock the surface or reduce brush size");
                continue;
            }
            for (int side=0;side<=(brush.symmetry_x ? 1 : 0);++side) {
                Vec3i cell=side ? mirror(pos) : pos;
                if (seen.contains(cell)) continue;
                if (!p.selected(cell)) { reject(cell,"Outside selection - clear the mask"); continue; }
                if (cell.y<0) { reject(cell,"Below ground - move up"); continue; }
                if (slot!=Slot::Count && !StudioCore::PieceVolume(slot,brush.equipmentSide).contains(cell)) {
                    reject(cell,StudioCore::PieceVolume(slot).contains(cell) ? "Switch sides or select Both" :
                           "Outside slot - move inward or reduce brush size");
                    continue;
                }
                auto current=surface(p,cell);
                if (add && std::any_of(l+1,p.layers.end(),[&](auto& above){
                    return above.visible && above.cuts.contains(cell);
                })) { reject(cell,"Masked by a higher layer"); continue; }
                if (add && current.layer) { reject(cell,"Occupied - choose an open face"); continue; }
                if (!add && !editable(current)) {
                    if (current.layer) reject(cell,"Unlock the surface or reduce brush size");
                    continue;
                }
                Vec3i outward{side ? -normal.x : normal.x,normal.y,normal.z};
                if ((paint || erase) && cell!=(side ? mirror(a) : a)) {
                    Vec3i front{cell.x+outward.x,cell.y+outward.y,cell.z+outward.z};
                    if (surface(p,front).layer) continue;
                }
                if (smooth && !canErode(p,cell,outward,current.voxel.bone_id)) {
                    reject(cell,"Smooth needs a backed corner - try Subtract"); continue;
                }
                auto voxel=current.voxel;
                if (extrude) {
                    // Each destination needs its own backing face. Never span gaps.
                    Vec3i base{cell.x-outward.x,cell.y-outward.y,cell.z-outward.z};
                    auto support=surface(p,base);
                    if (!editable(support)) { reject(cell,"Extrude needs a backing face - use Add"); continue; }
                    voxel=visibleVoxel(support,base);
                } else if (add) {
                    voxel=side ? visibleVoxel(opposite,mirror(a)) : visibleVoxel(source,a);
                }
                if (slot!=Slot::Count && !StudioCore::PieceCell(slot,cell,voxel.bone_id)) {
                    reject(cell,"Wrong rigid bone - stay on the same limb"); continue;
                }
                auto previous=overlay!=p.layers.end() ? cellAt(*overlay,cell) : PackedVoxel{};
                if (previous.material_id && (!overlay->visible || overlay->locked || (previous.flags&2)))
                    return abortStroke("Show and unlock existing paint");
                if (paint && (previous.material_id ? previous : current.voxel).material_id==brush.active_material_id)
                    continue;
                seen.insert(cell);
                // In a layered stack the same coordinate may still have another
                // support, even while it is hidden or cut. Keep its paint.
                bool retainPaint=false;
                if (previous.material_id && !paint && !erase && p.grid==GridProfile::Hero) {
                    retainPaint=std::ranges::any_of(p.layers,[&](auto& other){
                        return &other!=&*l && other.kind!=VoxelLayerKind::VoxelPaint &&
                               other.kind!=VoxelLayerKind::ModularOutfit && cellAt(other,cell).material_id;
                    });
                }
                if (previous.material_id && !retainPaint)
                    stroke.edits.emplace_back(overlay-p.layers.begin(),cell,previous,false,false);
                if (erase) continue;
                if (paint) {
                    if (current.voxel.material_id!=brush.active_material_id) {
                        auto value=current.voxel;
                        value.material_id=brush.active_material_id;
                        stroke.edits.emplace_back(overlay-p.layers.begin(),cell,value,true,false);
                    }
                    continue;
                }
                bool mask=!add && current.layer!=&*l;
                if ((mask && ++cuts>p.shellBudget()) || (add && ++count>p.shellBudget())) {
                    if (!feedback) return {};
                    // Finish collecting target coordinates for an atomic rejection.
                    overBudget=true;
                    continue;
                }
                if (add) voxel.color_jitter=detail::jitterAt(cell);
                stroke.edits.emplace_back(l-p.layers.begin(),cell,voxel,add,mask);
            }
        }
    }
    if (overBudget) {
        feedback->rejected=std::move(seen);
        feedback->reason="Cell limit - undo edits or reduce the stroke";
        return {};
    }
    return stroke;
}
} // namespace

std::vector<Vec3i> CommandHistory::Preview(const StudioProject& p, CellHit hit, const SculptBrushState& brush) {
    return PreviewStroke(p,{&hit,1},brush);
}

std::vector<Vec3i> CommandHistory::PreviewStroke(const StudioProject& p,std::span<const CellHit> hits,
                                                  const SculptBrushState& brush,const VisibilityTest& visible,
                                                  StrokeFeedback* feedback) {
    if (feedback) *feedback={};
    std::vector<Vec3i> cells;
    if (brush.active_tool==SculptTool::Eyedropper && !hits.empty()) return {hits.front().position};
    const auto stroke=plan(p,hits,brush,visible,feedback);
    for (const auto& edit:stroke.edits)
        if (cells.empty() || cells.back()!=edit.Position()) cells.push_back(edit.Position());
    if (feedback) {
        for (auto c:cells) feedback->rejected.erase(c);
        if (cells.empty() && feedback->rejected.empty() && !hits.empty()) {
            feedback->rejected.insert(hits.front().position);
            feedback->reason="No change - check material, paint or exposed faces";
        }
    }
    return cells;
}

bool CommandHistory::Apply(StudioProject& p, CellHit hit, SculptTool tool) {
    return Apply(p,hit,SculptBrushState{tool,1,BrushShape::Cube,false});
}

bool CommandHistory::Apply(StudioProject& p, CellHit hit, const SculptBrushState& brush) {
    return ApplyStroke(p,{&hit,1},brush);
}

bool CommandHistory::ApplyStroke(StudioProject& p,std::span<const CellHit> hits,
                                 const SculptBrushState& brush,const VisibilityTest& visible) {
    auto stroke=plan(p,hits,brush,visible);
    if (stroke.edits.empty()) return false;
    Commit(p,std::make_unique<Stroke>(std::move(stroke)));
    return true;
}

// Flood only the exposed plane under the cursor. A hidden face, a material
// change or a locked cell stops the flood. Never commit a truncated region.
static std::vector<CellHit> fillRegion(const StudioProject& p,CellHit hit,const SculptBrushState& brush,
                                       const VisibilityTest& visible,StrokeFeedback* feedback) {
    auto deny=[&](const char* message) {
        if (feedback) *feedback={{hit.position},message};
        return std::vector<CellHit>{};
    };
    if (brush.active_tool!=SculptTool::PaintColor && brush.active_tool!=SculptTool::Erase)
        return deny("Select Paint or Erase for fill");
    auto a=hit.position,b=hit.adjacent;
    Vec3i n{b.x-a.x,b.y-a.y,b.z-a.z};
    auto overlay=std::ranges::find(p.layers,VoxelLayerKind::VoxelPaint,&VoxelLayer::kind);
    auto sculpt=p.layers.begin()+p.sculptIndex();
    if (overlay==p.layers.end() || !overlay->visible || overlay->locked || sculpt==p.layers.end())
        return deny("Show and unlock the paint layer");
    auto allowed=[&](Vec3i c) {
        auto s=surface(p,c);
        auto override=cellAt(*overlay,c);
        return p.selected(c) && s.layer && s.layer<=&*sculpt && !s.layer->locked && !(s.voxel.flags&2) &&
               !(override.flags&2) && (!p.isPiece() || !brush.equipmentSide ||
                                     (c.x<0 ? -1 : 1)==brush.equipmentSide);
    };
    auto material=[&](Vec3i pos) {
        auto paint=cellAt(*overlay,pos);
        return paint.material_id ? paint.material_id : surface(p,pos).voxel.material_id;
    };
    auto target=material(a);
    if (!target || !allowed(a)) return deny("Choose an unlocked face on the active side");
    if (brush.symmetry_x && !allowed(mirror(a))) return deny("No editable opposite cell - turn off mirror");
    if (brush.active_tool==SculptTool::PaintColor && target==brush.active_material_id)
        return deny("Already this color - choose another material");
    if (brush.active_tool==SculptTool::Erase && !cellAt(*overlay,a).material_id)
        return deny("Choose a painted seed to erase");
    std::vector<CellHit> hits;
    std::set<Vec3i> visited{a};
    std::vector<Vec3i> queue{a};
    for (size_t i=0;i<queue.size();++i) {
        auto c=queue[i];
        CellHit face{c,{c.x+n.x,c.y+n.y,c.z+n.z}};
        if (material(c)!=target || surface(p,face.adjacent).layer ||
            !allowed(c) || (brush.symmetry_x && !allowed(mirror(c))) ||
            (brush.active_tool==SculptTool::Erase && !cellAt(*overlay,c).material_id) ||
            (i && visible && !visible(face))) continue;
        if (hits.size()==kFillLimit) return deny("Over 4096 fill cells - split the region with a line");
        hits.push_back(face);
        constexpr Vec3i steps[]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
        for (auto d:steps) {
            if (n.x*d.x || n.y*d.y || n.z*d.z) continue;
            Vec3i next{c.x+d.x,c.y+d.y,c.z+d.z};
            if (visited.insert(next).second) queue.push_back(next);
        }
    }
    if (hits.empty()) return deny("Choose an exposed face");
    return hits;
}

std::vector<Vec3i> CommandHistory::PreviewFill(const StudioProject& p,CellHit hit,const SculptBrushState& brush,
                                              const VisibilityTest& visible,StrokeFeedback& feedback) {
    auto hits=fillRegion(p,hit,brush,visible,&feedback);
    if (hits.empty()) return {};
    auto one=brush;
    one.brush_size_voxels=1;
    return PreviewStroke(p,hits,one,visible,&feedback);
}

bool CommandHistory::Fill(StudioProject& p,CellHit hit,const SculptBrushState& brush,const VisibilityTest& visible) {
    auto hits=fillRegion(p,hit,brush,visible,nullptr);
    auto one=brush;
    one.brush_size_voxels=1;
    return !hits.empty() && ApplyStroke(p,hits,one,visible);
}

} // namespace wol::studio
