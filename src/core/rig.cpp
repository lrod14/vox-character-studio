#include "model.hpp"
#include <algorithm>
#include <bitset>
#include <cmath>

namespace wol::studio {
namespace {
// Parent IDs and high-flexion rest heights from data/sockets_and_rig.json.
constexpr int parents[] = {-1,0,1,2,3,4,5,4,7,8,9,4,11,12,13,1,15,16,17,1,19,20,21,4};
static_assert(std::size(parents)==kStandardRigJointCount);
struct Pivot { int child, height; const char* name; };
constexpr Pivot flex[] = {
    {9,43,"Left elbow"},{13,43,"Right elbow"},{10,34,"Left wrist"},{14,34,"Right wrist"},
    {16,18,"Left knee"},{20,18,"Right knee"},{17,4,"Left ankle"},{21,4,"Right ankle"}
};
constexpr Vec3i sides[]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
Vec3i adjacent(Vec3i a,Vec3i b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }

const char* bridge(Vec3i pos,int bone,const detail::Grid& grid,int height) {
    for (auto delta:sides) {
        auto q=adjacent(pos,delta);
        auto it=grid.find(q);
        if (it==grid.end()) continue;
        int other=it->second.bone_id;
        if (bone!=other && parents[bone]!=other && parents[other]!=bone) return "Non-adjacent bones";
        for (auto joint:flex) {
            int parent=parents[joint.child];
            if (bone!=joint.child && bone!=parent) continue;
            if (other!=joint.child && other!=parent) continue;
            int pivot=int(std::round(joint.height*height/70.0));
            if ((pos.y<pivot)!=(q.y<pivot)) return joint.name;
        }
    }
    return nullptr;
}
} // namespace

RigIntegrityReport StudioCore::ValidateRig(const StudioProject& p) {
    RigIntegrityReport report;
    report.grid=p.grid;
    report.allow_floating_voxels=p.allow_floating_voxels;
    detail::Grid grid;
    std::set<Vec3i> sculpt;
    std::map<std::pair<size_t,uint8_t>,Vec3i> anchors;
    std::bitset<kStandardRigJointCount> joints;
    for (auto& layer:p.layers) {
        if (layer.kind==VoxelLayerKind::VoxelPaint) continue;
        if (layer.visible) for (auto pos:layer.cuts) {
            grid.erase(pos);
            sculpt.erase(pos);
        }
        for (auto& brick:layer.bricks) {
            report.total_shell_voxels+=brick.occupied_count;
            if (p.isPiece() || (p.grid==GridProfile::Hero && layer.kind==VoxelLayerKind::ModularOutfit))
                report.equipment_voxels+=brick.occupied_count;
            if (!layer.visible) continue;
            auto c=brick.brick_coord;
            for (int i=0;i<512;++i) {
                auto v=brick.voxels[i];
                if (!v.material_id || v.bone_id>=kStandardRigJointCount) continue;
                Vec3i pos{8*c.x+i%8,8*c.y+i/8%8,8*c.z+i/64};
                grid[pos]=v;
                if (p.isPiece() || (p.grid==GridProfile::Hero && layer.kind==VoxelLayerKind::ModularOutfit &&
                                    !layer.palette.empty()) || (layer.name=="Studio Chest" &&
                                    p.attached_modular_parts.contains("socket_chest") &&
                                    p.attached_modular_parts.at("socket_chest")=="crafted_chest"))
                    anchors.try_emplace({size_t(&layer-p.layers.data()),v.bone_id},pos);
                if (layer.kind==VoxelLayerKind::CustomSculpt) sculpt.insert(pos);
                else sculpt.erase(pos);
            }
        }
    }
    // Count only the final cells, after masks and overlapping equipment.
    for (auto& [pos,v]:grid) joints.set(v.bone_id);
    report.visible_voxels=uint32_t(grid.size());
    // Root and the optional back anchor do not require dedicated shell cells.
    if (joints[1]) joints.set(0);
    for (auto& s:p.sockets)
        if (s.socket_id=="socket_back" && s.parent_bone_id==23 && joints[4]) joints.set(23);
    report.valid_joints=uint32_t(joints.count());
    if (p.isPiece()) {
        auto slot=std::ranges::find_if(kSlots,[&](auto& def){
            return !p.sockets.empty() && p.sockets.front().socket_id==def.socket &&
                   p.sockets.front().parent_bone_id==def.bone;
        });
        report.required_joints=std::max(1u,report.valid_joints);
        if (slot==kSlots.end() || std::ranges::any_of(grid,[&](auto& entry){
            return !PieceCell(Slot(slot-kSlots.begin()),entry.first,entry.second.bone_id);
        })) report.valid_joints=0;
    }

    // Authored step caps are intentional. Inspect only new rigid spans.
    for (auto pos:sculpt) if (auto name=bridge(pos,grid.at(pos).bone_id,grid,p.height_voxels)) {
        ++report.joint_bridge_count;
        if (!report.first_bridge) {
            report.first_bridge=pos;
            report.bridge_zone=name;
        }
    }
    report.has_joint_bridge_warning=report.joint_bridge_count!=0;
    if (grid.empty()) return report;

    // Pick a real torso shell cell nearest the lower spine, not the hollow center.
    // Isolated parts without torso bones fall back to the nearest occupied cell.
    auto root=grid.begin();
    double best=1e100;
    for (auto it=grid.begin();it!=grid.end();++it) {
        auto [x,y,z]=it->first;
        auto bone=it->second.bone_id;
        double dy=y+.5-39.*p.height_voxels/70;
        double score=(x+.5)*(x+.5)+dy*dy+(z+.5)*(z+.5);
        if (bone<1 || bone>4) score+=1e16;
        if (score<best) { best=score; root=it; }
    }
    std::vector<Vec3i> pending{root->first};
    grid.erase(root);
    // A fitted shell is joined to the rig by its socket across an air gap.
    for (auto& [key,pos]:anchors) if (grid.erase(pos)) pending.push_back(pos);
    while (!pending.empty()) {
        auto pos=pending.back();
        pending.pop_back();
        for (auto d:sides) {
            auto q=adjacent(pos,d);
            if (grid.erase(q)) pending.push_back(q);
        }
    }
    for (auto& [pos,v]:grid) if (!(v.flags&4)) {
        ++report.orphan_voxel_count;
        if (!report.first_orphan) report.first_orphan=pos;
    }
    return report;
}
} // namespace wol::studio
