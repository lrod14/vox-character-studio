#include "model.hpp"
#include <algorithm>
#include <bitset>
#include <climits>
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
void warnBridge(RigIntegrityReport& report,Vec3i pos,const char* zone) {
    ++report.joint_bridge_count;
    if (!report.first_bridge) {
        report.first_bridge=pos;
        report.bridge_zone=zone;
    }
}

// A socket permits an air gap, but cannot join disconnected islands. There
// is no saved mount cell. Use the largest face-connected panel per binding,
// breaking ties by distance to the rest joint, independent of brick order.
void inspectGear(detail::Grid& cells,RigIntegrityReport& report,const StudioProject& p,Slot slot) {
    const int height=p.height_voxels;
    std::bitset<kStandardRigJointCount> mounted;
    auto socket=[&](const char* name,int bone) {
        auto it=std::ranges::find(p.sockets,name,&NamedSocket::socket_id);
        return it!=p.sockets.end() && it->parent_bone_id==bone &&
               !it->local_euler_deg.x && !it->local_euler_deg.y && !it->local_euler_deg.z;
    };
    if (slot!=Slot::Count) {
        auto& def=kSlots[size_t(slot)];
        auto bound=[&](const char* name) {
            auto it=p.attached_modular_parts.find(name);
            return p.isPiece() || (it!=p.attached_modular_parts.end() && !it->second.empty());
        };
        bool legacyHair=slot==Slot::Hair && !p.isPiece() &&
            std::ranges::find(p.sockets,"socket_hair",&NamedSocket::socket_id)==p.sockets.end();
        if (bound(def.socket) && socket(legacyHair ? "socket_head" : def.socket,def.bone)) {
            if (slot==Slot::Legs) mounted.set(1).set(15).set(16).set(17).set(19).set(20).set(21);
            else if (slot==Slot::Arms) mounted.set(8).set(9);
            else if (slot==Slot::Chest) mounted.set(1).set(2).set(3).set(4);
            else mounted.set(def.bone);
        }
        if (slot==Slot::Arms && bound("socket_shoulder_r") && socket("socket_shoulder_r",12)) mounted.set(12).set(13);
    }
    struct Panel {
        size_t size{};
        double distance=1e100;
        uint32_t count{};
        std::optional<Vec3i> first;
    };
    std::array<Panel,kStandardRigJointCount> main{};
    std::vector<Vec3i> pending;
    while (!cells.empty()) {
        auto [start,value]=*cells.begin();
        auto bone=value.bone_id;
        auto pivot=RigPivot(bone,height);
        Panel panel;
        int low=start.y;
        std::vector<std::pair<Vec3i,Vec3i>> ankleLip;
        pending.push_back(start);
        while (!pending.empty()) {
            auto pos=pending.back();
            pending.pop_back();
            auto it=cells.find(pos);
            if (it==cells.end() || it->second.bone_id!=bone) continue;
            ++panel.size;
            low=std::min(low,pos.y);
            double x=pos.x+.5-pivot.x,y=pos.y+.5-pivot.y,z=pos.z+.5-pivot.z;
            panel.distance=std::min(panel.distance,x*x+y*y+z*z);
            if (!(it->second.flags&4)) {
                ++panel.count;
                if (!panel.first) panel.first=pos;
            }
            // Hand-held props can extend past the wrist without binding the arm.
            // Only a continuous rigid guard across a flex plane is a span.
            if (bone==8 || bone==9 || bone==12 || bone==13 ||
                bone==15 || bone==16 || bone==17 || bone==19 || bone==20 || bone==21) {
                for (auto joint:flex) {
                    if (bone!=joint.child && bone!=parents[joint.child]) continue;
                    int plane=RigPivot(joint.child,height).y;
                    if (pos.y!=plane && pos.y!=plane-1) continue;
                    auto other=cells.find({pos.x,pos.y==plane ? plane-1 : plane,pos.z});
                    if (other!=cells.end() && other->second.bone_id==bone) {
                        if ((joint.child==17 || joint.child==21) && bone==parents[joint.child]) {
                            ankleLip.emplace_back(pos,other->first);
                            continue;
                        }
                        warnBridge(report,pos,joint.name);
                        warnBridge(report,other->first,joint.name);
                    }
                }
            }
            cells.erase(it);
            for (auto d:sides) pending.push_back(adjacent(pos,d));
        }
        // A fitted greave ends on the stepped ankle cap. Only warn
        // when the same panel continues below that one-cell lip.
        if (!ankleLip.empty() && low<RigPivot(bone+1,height).y-1) {
            for (auto [a,b]:ankleLip) {
                const char* zone=bone==16 ? "Left ankle" : "Right ankle";
                warnBridge(report,a,zone);
                warnBridge(report,b,zone);
            }
        }
        auto& anchor=main[bone];
        if (mounted[bone] && (panel.size>anchor.size || (panel.size==anchor.size && panel.distance<anchor.distance)))
            std::swap(panel,anchor);
        report.orphan_voxel_count+=panel.count;
        if (!report.first_orphan) report.first_orphan=panel.first;
    }
}
} // namespace

Vec3i RigPivot(uint8_t bone,int height) {
    // Rest heights from sockets_and_rig.json, X/Z centerlines from mannequin().
    constexpr Vec3f pivots[kStandardRigJointCount]={
        {0,0,0},{0,34,0},{0,39,0},{0,46,0},{0,52,0},{0,57,0},{0,60,0},
        {5,54,0},{9,53,0},{12.5f,43,-.4f},{15,34,1},
        {-5,54,0},{-9,53,0},{-12.5f,43,-.4f},{-15,34,1},
        {4,33,0},{5,18,0},{6,4,0},{6,1,3},
        {-4,33,0},{-5,18,0},{-6,4,0},{-6,1,3},{0,51,0}
    };
    if (bone>=kStandardRigJointCount) return {};
    auto [x,y,z]=pivots[bone];
    auto scale=[height](float n){return int(std::round(n*height/70.));};
    return {scale(x),scale(y),scale(z)};
}

// A lining must wrap both sides of the hinge. A nearby strap, a single
// greave or a metal plate is not evidence that the joint itself is covered.
static uint8_t lining(const LodPreview& preview,const LodPreview& body,const StudioProject& project,
                      uint8_t child,Vec3i pivot,int reach,int step) {
    std::bitset<256> fabric;
    for (auto& m:project.material_lut)
        if (m.category=="cloth" && !m.metallic && !m.emissive) fabric.set(m.id);
    struct Wrap { std::bitset<4> quadrants[2]; int count[2]{}; };
    std::array<Wrap,256> wraps{};
    int radius=2*reach;
    auto it=preview.cells.lower_bound({int(std::floor(float(pivot.x-radius)/step)),INT_MIN,INT_MIN});
    for (;it!=preview.cells.end();++it) {
        auto& [p,v]=*it;
        float x=(p.x+.5f)*step-pivot.x;
        if (x>radius) break;
        if (!fabric[v.material_id]) continue;
        float y=(p.y+.5f)*step-pivot.y,z=(p.z+.5f)*step-pivot.z;
        if (std::abs(y)>reach*.75f || std::abs(z)>radius || x < -radius) continue;
        // Sleeves wrap the upper arm below the shoulder, with a separate
        // torso mount. Sample two bands on the sleeve itself.
        bool sleeve=child==8 || child==12;
        int side=sleeve ? y>=-reach*.4f : y>=0;
        if (v.bone_id!=(side && !sleeve ? parents[child] : child)) continue;
        auto base=body.cells.find(p);
        if (base!=body.cells.end() && base->second==v) continue;
        auto& wrap=wraps[v.material_id];
        wrap.quadrants[side].set((x>=0)+2*(z>=0));
        ++wrap.count[side];
    }
    int best=0;
    uint8_t id=0;
    for (int i=1;i<256;++i) {
        auto& w=wraps[i];
        if (w.quadrants[0].count()<3 || w.quadrants[1].count()<3) continue;
        int score=std::min(w.count[0],w.count[1]);
        if (score>best) { best=score; id=uint8_t(i); }
    }
    return id;
}

// Sample a short section below each hinge. The resting limb can be offset
// from the rig pivot, especially at the elbow. Leave its outer shell exposed.
using Linings=std::array<uint8_t,kStandardRigJointCount>;
static void fitCaps(LodPreview& preview,const LodPreview& body,const StudioProject* project=nullptr,
                    Linings* linings=nullptr) {
    struct Cap { uint8_t child; int reach; };
    constexpr Cap caps[]={{8,13},{9,10},{12,13},{13,10},{15,14},{16,12},{17,9},{19,14},{20,12},{21,9}};
    int step=int(std::round(preview.meters_per_voxel/kHeroVoxelMeters));
    if (step<1 || step>8) return;
    for (auto [child,reach]:caps) {
        auto pivot=RigPivot(child,kHeroHeight);
        int left=INT_MAX,right=INT_MIN,back=INT_MAX,front=INT_MIN,top=INT_MIN;
        std::array<int,256> votes{};
        PackedVoxel sample{};
        int best=0;
        for (auto& [p,v]:body.cells) {
            if (v.bone_id!=child) continue;
            float depth=pivot.y-(p.y+.5f)*step;
            if (depth<0 || depth>reach+step ||
                std::abs((p.x+.5f)*step-pivot.x)>2*reach ||
                std::abs((p.z+.5f)*step-pivot.z)>2*reach) continue;
            left=std::min(left,p.x);
            right=std::max(right,p.x);
            back=std::min(back,p.z);
            front=std::max(front,p.z);
            top=std::max(top,p.y);
            if (++votes[v.material_id]>best) {
                best=votes[v.material_id];
                sample=v;
            }
        }
        if (!best || left==right || back==front) continue;
        float cx=(left+right+1)*.5f,cy=float(pivot.y)/step,cz=(back+front+1)*.5f;
        float limit=float(reach)/step;
        float rx=std::min(limit,.4f*(right-left+1)),rz=std::min(limit,.4f*(front-back+1));
        float ry=std::min(rx,rz);
        auto material=project ? lining(preview,body,*project,child,pivot,reach,step) : uint8_t{};
        if (linings) (*linings)[child]=material;
        if (material) sample.material_id=material;
        // The toe pulls the foot section forward. Use only the shared heel
        // depth at the ankle, keeping the vertical extent and grounding fixed.
        if (material && (child==17 || child==21) && step<=2) {
            int lo[2]={INT_MAX,INT_MAX},hi[2]={INT_MIN,INT_MIN};
            auto it=body.cells.lower_bound({left,INT_MIN,INT_MIN});
            for (;it!=body.cells.end() && it->first.x<=right;++it) {
                auto& [p,v]=*it;
                float y=(p.y+.5f)*step-pivot.y;
                int side=y>=0;
                if (std::abs(y)>3 || v.bone_id!=(side ? parents[child] : child)) continue;
                lo[side]=std::min(lo[side],p.z);
                hi[side]=std::max(hi[side],p.z);
            }
            int low=std::max(lo[0],lo[1]),high=std::min(hi[0],hi[1]);
            if (low<high) {
                cz=(low+high+1)*.5f;
                rz=std::min(limit,.4f*(high-low+1));
            }
        }
        // The shoulder and hip pivots sit above the limb on some builds.
        // Seat these plugs inside the socket instead of crowning the limb.
        if (child==8 || child==12 || child==15 || child==19) {
            cy=top+1-ry;
            rz=std::min(rz,ry);
        }
        for (int x=left;x<=right;++x) for (int z=back;z<=front;++z)
            for (int y=int(cy-ry);y<=cy+ry;++y) {
                float dx=(x+.5f-cx)/rx,dy=(y+.5f-cy)/ry,dz=(z+.5f-cz)/rz;
                if (dx*dx+dy*dy+dz*dz<=1) preview.cells.try_emplace(Vec3i{x,y,z},sample);
            }
    }
}

void AddInspectionCaps(LodPreview& preview) {
    fitCaps(preview,preview);
}

void AddInspectionCaps(LodPreview& preview,const StudioProject& p,LodTier tier) {
    // Only the body determines size. Worn cloth can supply a lining.
    if (p.equipmentCells()) fitCaps(preview,detail::buildLod(p,tier,false,nullptr,true),&p);
    else AddInspectionCaps(preview);
}

ArticulatedLod BuildArticulatedLod(const StudioProject& p,LodTier tier) {
    ArticulatedLod out{BuildLodPreview(p,tier),{}};
    if (p.grid!=GridProfile::Hero || p.isPiece()) return out;
    auto& shell=out.shell.cells;
    int step=1<<int(tier);
    auto capped=out.shell;
    Linings linings{};
    if (p.equipmentCells()) fitCaps(capped,detail::buildLod(p,tier,false,nullptr,true),&p,&linings);
    else fitCaps(capped,capped);
    // Sagittal hinges preserve X. Measure the actual back/front of each
    // segment along Z, including the outer finish of a fitted garment.
    struct Section {
        int lo=INT_MAX,hi=INT_MIN;
        PackedVoxel back{},front{};
        PackedVoxel at(int z) const { return z-lo<hi-z ? back : front; }
    };
    std::map<Vec3i,Section> sections; // x, y, binding
    for (auto& [pos,v]:shell) {
        auto& s=sections[{pos.x,pos.y,v.bone_id}];
        if (pos.z<s.lo) {s.lo=pos.z; s.back=v;}
        if (pos.z>s.hi) {s.hi=pos.z; s.front=v;}
    }
    auto put=[&](Vec3i pos,PackedVoxel v,int joint) {
        auto it=shell.find(pos);
        if (it!=shell.end() && (it->second.bone_id==v.bone_id ||
            (it->second.bone_id!=joint && it->second.bone_id!=parents[joint]))) return;
        if (linings[joint]) v.material_id=linings[joint];
        out.joints.try_emplace(pos,v);
    };
    // Seal opposing cuts on their own bones, including the vertical return
    // at the inner thigh and shoulder. A pivot is not necessarily on the cut.
    for (auto& [key,a]:sections) {
        auto [x,y,bone]=key;
        bool hip=bone==15 || bone==19;
        bool ankle=bone==17 || bone==21;
        bool shoulder=bone==8 || bone==12;
        bool elbow=bone==9 || bone==13;
        bool knee=bone==16 || bone==20;
        if (!hip && !ankle && !shoulder && !elbow && !knee && bone!=3 && bone!=5) continue;
        auto pivot=RigPivot(uint8_t(bone),kHeroHeight);
        if (std::abs((y+.5f)*step-pivot.y)>(hip ? 34 : shoulder ? 44 : 22) ||
            std::abs((x+.5f)*step-pivot.x)>(bone==3 ? 42 : 30)) continue;
        for (int axis=0;axis<2;++axis) {
            int dx=axis ? (x<0 ? 1 : -1) : 0;
            int dy=axis ? 0 : (bone==3 || bone==5 ? -1 : 1);
            if (axis && !hip && !shoulder) continue;
            auto other=sections.find({x+dx,y+dy,parents[bone]});
            // Clavicle, chest and upper spine share the same transform.
            // Follow their real contacts down to the sleeve opening.
            if (shoulder && axis && other==sections.end()) other=sections.find({x+dx,y,4});
            if (shoulder && axis && other==sections.end()) other=sections.find({x+dx,y,3});
            if (other==sections.end()) continue;
            auto& b=other->second;
            int lo=std::max(a.lo,b.lo),hi=std::min(a.hi,b.hi);
            if (hi-lo<1 || (hi-lo)*step>64 || lo*step>pivot.z+24 || hi*step<pivot.z-24) continue;
            // On a vertical return the two profiles can be very different
            // sizes. Close the whole side wall, not just their intersection.
            if (axis && (a.hi-a.lo)*step<=64 && (b.hi-b.lo)*step<=64) {
                for (int z=a.lo;z<=a.hi;++z) put({x,y,z},a.at(z),bone);
                for (int z=b.lo;z<=b.hi;++z) put({x+dx,y,z},b.at(z),bone);
            } else for (int z=lo;z<=hi;++z) {
                put({x,y,z},a.at(z),bone);
                put({x+dx,y+dy,z},b.at(z),bone);
            }
            if (axis && !(shoulder && linings[bone])) continue;
            if ((knee || ankle || elbow) && std::abs((y+1)*step-pivot.y)>step) continue;
            // The flat foot counter-rotates away from the calf. Continue
            // the rear heel inside the calf, tapering towards the hinge.
            if (ankle && y+1==pivot.y/step && lo<0) {
                for (int i=1;i*step<=13;++i) {
                    auto row=sections.find({x,y+i,parents[bone]});
                    if (row==sections.end()) break;
                    int edge=std::max(lo,row->second.lo)+i*i*step/80;
                    for (int z=edge;z<=std::min({0,hi,row->second.hi});++z)
                        put({x,y+i,z},a.back,bone);
                }
            }
            // A wrapped shin has a second, forward-facing lip. Seat it
            // inside the trouser leg above the knee so it turns with the
            // shin. Stop at the measured contour, even on a wide cuff.
            if (knee && linings[bone] && y+1==pivot.y/step) {
                for (int i=1;i*step<=10;++i) {
                    auto row=sections.find({x,y+i,parents[bone]});
                    if (row==sections.end()) break;
                    int edge=std::min(hi,row->second.hi)-1-i*i*step/18;
                    for (int z=std::max({lo,row->second.lo,pivot.z/step});z<=edge;++z)
                        put({x,y+i,z},a.front,bone);
                }
            }
            // Inset stepped overlap follows the receiving limb's contour.
            // The two closed ends remain independent when the joint bends.
            int depth=axis ? 4 : hip ? 12 : knee || ankle ? 8 : elbow ? 7 : 5;
            for (int i=0;i*step<depth;++i) {
                auto row=sections.find({x-i*dx,y-i*dy,bone});
                if (row==sections.end()) break;
                int inset=1+i*i*step/depth;
                int back=std::max(lo,row->second.lo)+inset;
                int front=std::min(hi,row->second.hi)-inset;
                for (int z=back;z<=front;++z) put({x-i*dx,y-i*dy,z},b.at(z),bone);
            }
        }
    }
    for (auto& [pos,v]:capped.cells) if (!shell.contains(pos)) out.joints.try_emplace(pos,v);
    return out;
}

HeroPose InspectHeroPose(const LodPreview& preview,ViewportPose stance) {
    HeroPose pose{};
    if (stance!=ViewportPose::Walk && stance!=ViewportPose::Combat) return pose;
    // Local flexion, in degrees. Feet counter-rotate for flat support.
    std::array<int,kStandardRigJointCount> angle{};
    if (stance==ViewportPose::Walk) {
        angle[8]=22; angle[9]=-12;
        angle[12]=-24; angle[13]=-18;
        angle[15]=-22; angle[16]=10; angle[17]=12;
        angle[19]=18; angle[20]=24; angle[21]=-42;
    } else {
        angle[3]=9; angle[5]=-9;
        angle[8]=-39; angle[9]=-73;
        angle[12]=-24; angle[13]=-95;
        angle[15]=-32; angle[16]=40; angle[17]=-8;
        angle[19]=-8; angle[20]=40; angle[21]=-32;
    }
    for (int i=1;i<int(pose.size());++i) {
        int parent=parents[i];
        angle[i]+=angle[parent];
        float radians=angle[i]*.01745329252f;
        auto& t=pose[i];
        t.cosine=std::cos(radians);
        t.sine=std::sin(radians);
        auto [x,y,z]=RigPivot(uint8_t(i),kHeroHeight);
        Vec3f pivot{float(x),float(y),float(z)};
        auto target=pose[parent].Apply(pivot), rotated=t.Apply(pivot);
        t.translation={0,target.y-rotated.y,target.z-rotated.z};
    }
    float step=preview.meters_per_voxel/kHeroVoxelMeters;
    float floor=INFINITY;
    for (auto& [p,v]:preview.cells) {
        if (v.bone_id!=17 && v.bone_id!=18 && v.bone_id!=21 && v.bone_id!=22) continue;
        auto& t=pose[v.bone_id];
        floor=std::min(floor,t.Apply({0,step*(p.y+(t.cosine<0)),step*(p.z+(t.sine>0))}).y);
    }
    if (std::isfinite(floor)) for (auto& t:pose) t.translation.y-=floor;
    return pose;
}

RigIntegrityReport StudioCore::ValidateRig(const StudioProject& p) {
    RigIntegrityReport report;
    report.grid=p.grid;
    report.allow_floating_voxels=p.allow_floating_voxels;
    detail::Grid grid;
    std::set<Vec3i> sculpt;
    struct Part { Slot slot; detail::Grid cells; };
    std::vector<Part> gear;
    std::bitset<kStandardRigJointCount> joints;
    for (auto& layer:p.layers) {
        if (layer.kind==VoxelLayerKind::VoxelPaint) continue;
        bool worn=!p.isPiece() && p.grid==GridProfile::Hero && layer.kind==VoxelLayerKind::ModularOutfit;
        if (worn && layer.visible && !layer.bricks.empty()) {
            auto def=std::ranges::find_if(kSlots,[&](const auto& s){return layer.name==std::string("Studio ")+s.label;});
            // Unslotted modular geometry retains ordinary body connectivity.
            worn=def!=kSlots.end();
            if (worn) gear.push_back({Slot(def-kSlots.begin())});
        }
        if (layer.visible) for (auto pos:layer.cuts) {
            grid.erase(pos);
            for (auto& part:gear) part.cells.erase(pos);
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
                if (worn) {
                    gear.back().cells[pos]=v;
                    continue;
                }
                grid[pos]=v;
                if (!p.isPiece() && layer.kind==VoxelLayerKind::CustomSculpt) sculpt.insert(pos);
                else sculpt.erase(pos);
            }
        }
    }
    // A neighboring plate must neither anchor a loose cell nor split a
    // continuous panel at a shared coordinate. Coverage uses the final stack.
    for (auto& part:gear) inspectGear(part.cells,report,p,part.slot);
    if (gear.empty()) {
        for (auto& [pos,v]:grid) joints.set(v.bone_id);
        report.visible_voxels=uint32_t(grid.size());
    } else {
        auto visible=BuildLodPreview(p,LodTier::Lod0_2_5cm);
        for (auto& [pos,v]:visible.cells) if (v.bone_id<joints.size()) joints.set(v.bone_id);
        report.visible_voxels=uint32_t(visible.cells.size());
    }
    if (!p.isPiece()) {
        // Root and the optional back anchor do not require dedicated shell cells.
        if (joints[1]) joints.set(0);
        for (auto& s:p.sockets)
            if (s.socket_id=="socket_back" && s.parent_bone_id==23 && joints[4]) joints.set(23);
    }
    report.valid_joints=uint32_t(joints.count());
    if (p.isPiece()) {
        report.required_joints=std::max(1u,report.valid_joints);
        Slot slot=Slot::Count;
        try {
            slot=PieceSlot(p);
            for (auto& [pos,v]:grid) if (!PieceCell(slot,pos,v.bone_id)) {
                report.valid_joints=0;
                break;
            }
        } catch (const std::runtime_error&) { report.valid_joints=0; }
        inspectGear(grid,report,p,slot);
    }
    // Authored step caps are intentional. Inspect only new rigid spans.
    if (!p.isPiece()) for (auto pos:sculpt) if (auto name=bridge(pos,grid.at(pos).bone_id,grid,p.height_voxels)) {
        warnBridge(report,pos,name);
    }
    report.has_joint_bridge_warning=report.joint_bridge_count!=0;
    // Composed packages have no source panels. Socket gaps are legal and
    // connectivity is checked on the editable layers before compilation.
    if (p.runtimePreview || grid.empty()) return report;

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
