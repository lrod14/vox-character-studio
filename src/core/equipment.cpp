#include "model.hpp"
#include <algorithm>
#include <cmath>

namespace wol::studio {
namespace {
using detail::require;
using detail::Grid;

NamedSocket chest(const StudioProject& p) {
    auto it=std::ranges::find(p.sockets,"socket_chest",&NamedSocket::socket_id);
    require(p.grid==GridProfile::Hero && p.height_voxels==317 && it!=p.sockets.end() &&
            it->parent_bone_id==4 && !it->local_euler_deg.x && !it->local_euler_deg.y &&
            !it->local_euler_deg.z,"Expected an aligned Hero chest socket.");
    return *it;
}

StudioProject bodyOnly(StudioProject p) {
    require(!p.isPiece(),"Open a Hero first.");
    std::erase_if(p.layers,[](auto& l){return l.kind==VoxelLayerKind::ModularOutfit;});
    return p;
}

// The authored shell is hollow. Include the interior between its visible
// front and rear surfaces when measuring penetration, including sculpt edits.
struct Span {
    int front=-10000, back=10000;
    void add(int z) { front=std::max(front,z); back=std::min(back,z); }
    bool contains(int z) const { return z>=back && z<=front; }
};
using Profile=std::map<std::pair<int,int>,Span>;
Profile measure(const StudioProject& body,bool torso) {
    Profile rows;
    for (auto& [pos,v]:BuildLodPreview(body,LodTier::Lod0_2_5cm).cells) {
        if (pos.y<165 || pos.y>270 || pos.x< -72 || pos.x>=72) continue;
        if (torso && v.bone_id>5 && v.bone_id!=7 && v.bone_id!=11) continue;
        rows[{pos.x,pos.y}].add(pos.z);
    }
    return rows;
}

VoxelLayer packed(const Grid& cells,bool equipped) {
    VoxelLayer layer{equipped ? "Studio Chest" : "Chest shell",
        equipped ? VoxelLayerKind::ModularOutfit : VoxelLayerKind::CustomSculpt};
    std::map<Vec3i,size_t> index;
    for (auto [pos,v]:cells) {
        auto [x,y,z]=pos;
        require(x>=-72 && x<72 && y>=165 && y<=270 && z>=-80 && z<=80 && v.bone_id==4,
                "Outside the chest socket bounds.");
        Vec3i c{x>>3,y>>3,z>>3};
        auto [it,added]=index.emplace(c,layer.bricks.size());
        if (added) layer.bricks.push_back({c});
        auto& b=layer.bricks[it->second];
        b.voxels[(x&7)+8*(y&7)+64*(z&7)]=v;
        ++b.occupied_count;
    }
    return layer;
}

Grid aligned(const StudioProject& hero,const StudioProject& piece) {
    auto to=chest(hero).local_voxel_offset, from=chest(piece).local_voxel_offset;

    require(piece.isPiece() && piece.layers.size()==2 && piece.layers[0].kind==VoxelLayerKind::CustomSculpt &&
            piece.layers[1].kind==VoxelLayerKind::VoxelPaint && piece.layers[0].visible &&
            !piece.layers[0].locked && piece.material_lut.size()<=32,"Open an editable chest piece.");
    for (auto& m:piece.material_lut) require(m.id<=32,"Unsupported piece palette.");
    for (int id=1;id<=4;++id)
        require(std::ranges::find(piece.material_lut,id,&VoxelMaterialDef::id)!=piece.material_lut.end(),
                "Missing chest palette entry.");
    require(piece.layers[0].cuts.empty() && piece.layers[1].visible && !piece.layers[1].locked,
            "Expected visible chest paint and an unmasked shell.");
    Grid result;
    for (auto& [pos,v]:BuildLodPreview(piece,LodTier::Lod0_2_5cm).cells)
        result[{pos.x+to.x-from.x,pos.y+to.y-from.y,pos.z+to.z-from.z}]=v;
    require(result.size()<=kEquipmentBudget,"Piece exceeds equipment capacity.");
    return result;
}
} // namespace

StudioProject StudioCore::CreateChest(const StudioProject& hero,int clearance,int width,bool blank) {
    require(clearance>=0 && clearance<=8 && width>=-8 && width<=8,"Invalid chest dimensions.");
    StudioProject p;
    p.grid=p.integrity.grid=GridProfile::Hero;
    p.height_voxels=kHeroHeight;
    p.schema_version="0.8.0";
    p.asset_category="modular_part";
    p.asset_name="Forged chest";
    p.sockets={chest(hero)};
    p.clearance=clearance;
    p.widthAdjustment=width;
    p.material_lut={{1,"plate","Petrol steel","metal",{.06f,.38f,.48f},.36f,.48f},
                    {2,"edge","Brushed gold","metal",{1,.64f,.24f},.36f,.5f},
                    {3,"lining","Midnight","cloth",{.055f,.1f,.2f}},
                    {4,"rune","Frost","emissive",{.23f,.95f,1},.4f,0,1.2f}};
    auto rows=measure(bodyOnly(hero),true);
    Grid cells;
    auto put=[&](int x,int y,int z,int m) {
        Vec3i pos{x,y,z};
        cells[pos]={uint8_t(m),detail::jitterAt(pos),4};
    };
    if (blank) {
        auto row=rows.at({0,228});
        for (int x=-1;x<=0;++x) put(x,228,row.front+clearance+1,1);
    } else {
        // Dilate each cross section in X and Z. Close the lower ribs, but
        // leave the upper sides open for the two independent arms.
        for (int y=183;y<=253;++y) {
            int half=0;
            for (int a=0;a<48;++a)
                if (rows.contains({a,y}) || rows.contains({-1-a,y})) half=a+1;
            if (!half) continue;
            int radius=clearance+1;
            bool wrap=y<=207;
            int extent=wrap ? half+radius+2 :
                std::min(half+radius,34+width-std::max(0,y-244)/2);
            for (int x=-extent;x<extent;++x) {
                int a=x<0 ? -1-x : x;
                int bottom=183+a/4, top=253-std::max(0,16-a)*2/3;
                if (y<bottom || y>top) continue;
                Span span;
                for (int i=x-radius-2;i<=x+radius+2;++i) {
                    auto it=rows.find({i,y});
                    if (it!=rows.end()) { span.add(it->second.front); span.add(it->second.back); }
                }
                if (span.front<span.back) { span.add(0); span.add(2); }
                int edge=std::min({top-y,y-bottom,extent-1-a});
                int r=2*a+std::abs(y-226);
                int stripe=y-212-a/2;
                int m=edge<2 || stripe==0 || stripe==6 || stripe==7 ? 2 :
                    stripe<0 && (stripe+42)%7<2 ? 3 : 1;
                if (r<15) m=r<6 ? 4 : r<9 || r>=13 ? 2 : 3;
                int front=span.front+radius,back=span.back-radius;
                if (wrap && a>=half+radius) {
                    // Turn back tightly around the flank beyond the last body column.
                    front=std::min(front,5+radius);
                    back=std::max(back,-5-radius);
                }
                for (int i=0;i<3+(m==2 ? 1 : m==4 ? 2 : 0);++i) put(x,y,front+i,m);
                for (int i=0;i<3;++i) put(x,y,back-i,edge<2 || a==1 ? 2 : a<4 ? 3 : 1);
                if (y==253 && a>=16 && a<=20) {
                    // Trace the top of the shoulder, joining consecutive steps
                    // on their outer side so no strap cell enters the body.
                    int previous=y;
                    for (int z=back;z<=front;++z) {
                        int crown=y;
                        for (int h=y;h<=270;++h) {
                            auto it=rows.find({x,h});
                            if (it!=rows.end() && z>=it->second.back-clearance && z<=it->second.front+clearance)
                                crown=std::max(crown,h+radius);
                        }
                        int strap=a==16 || a==20 ? 2 : 3;
                        for (int h=std::min(previous,crown);h<=std::max(previous,crown)+1;++h)
                            put(x,h,previous<crown ? z-1 : z,strap);
                        put(x,crown,z,strap);
                        put(x,crown+1,z,strap);
                        previous=crown;
                    }
                }
                if (wrap && a>=extent-2)
                    for (int z=back;z<=front;++z) put(x,y,z,y==207 || y-bottom<2 ? 2 : 3);
            }
        }
    }
    require(!cells.empty() && cells.size()<=kEquipmentBudget,"No usable torso surface.");
    p.layers={packed(cells,false),{"Chest paint",VoxelLayerKind::VoxelPaint}};
    p.integrity.total_shell_voxels=uint32_t(cells.size());
    return p;
}

bool StudioCore::MoveChest(StudioProject& piece,int delta,const StudioProject* alignTo) {
    try {
        require(piece.isPiece() && delta>=-20 && delta<=20 && std::abs(piece.depthOffset+delta)<=20,
                "Depth offset is limited to 20 cells.");
        auto next=piece;
        next.depthOffset+=delta;
        auto from=chest(piece).local_voxel_offset;
        if (alignTo) next.sockets={chest(*alignTo)};
        auto to=chest(next).local_voxel_offset;
        for (auto& layer:next.layers) {
            Grid moved;
            for (auto& b:layer.bricks) for (int i=0;i<512;++i) {
                auto v=b.voxels[i];
                if (!v.material_id) continue;
                auto [x,y,z]=b.brick_coord;
                moved[{8*x+i%8+to.x-from.x,8*y+i/8%8+to.y-from.y,
                       8*z+i/64+to.z-from.z+delta}]=v;
            }
            layer.bricks=packed(moved,false).bricks;
        }
        piece=std::move(next);
        return true;
    } catch (const std::exception& e) { last_error=e.what(); return false; }
}

bool StudioCore::FitChest(const StudioProject& hero,const StudioProject& piece,StudioProject& result,bool ghost,int& clips) {
    try {
        auto cells=aligned(hero,piece);
        auto body=bodyOnly(hero);
        auto rows=measure(body,false);
        clips=0;
        for (auto& [pos,v]:cells) if (rows[{pos.x,pos.y}].contains(pos.z)) {
            v.material_id=34;
            ++clips;
        }
        auto layer=packed(cells,false);
        auto preview=piece;
        preview.layers.clear();
        preview.material_lut.push_back({33,"ghost","Fit guide","mineral",{.32f,.48f,.65f},.8f,0,0,.68f});
        preview.material_lut.push_back({34,"clip","Penetration","emissive",{1,.015f,.03f},.5f,0,.8f});
        if (ghost) for (auto& l:body.layers) if (l.kind!=VoxelLayerKind::VoxelPaint) {
            for (auto& b:l.bricks) for (auto& v:b.voxels) if (v.material_id) v.material_id=33;
            preview.layers.push_back(std::move(l));
        }
        preview.layers.push_back(std::move(layer));
        result=std::move(preview);
        return true;
    } catch (const std::exception& e) { last_error=e.what(); return false; }
}

bool StudioCore::AttachChest(StudioProject& hero,const StudioProject& piece) {
    try {
        auto next=hero;
        auto cells=aligned(hero,piece);
        require(!cells.empty(),"Sculpt a piece first.");
        auto rows=measure(bodyOnly(hero),false);
        for (auto& [pos,v]:cells)
            require(!rows[{pos.x,pos.y}].contains(pos.z),"Resolve the red clipping cells before equipping.");
        if (!Equip(next,Slot::Chest,0)) return false;
        require(next.equipmentCells()+cells.size()<=kEquipmentBudget,"Equipment exceeds 300,000 cells.");
        require(std::ranges::find(next.layers,"Studio Chest",&VoxelLayer::name)==next.layers.end(),"Chest layer conflict.");
        std::array<uint8_t,256> ids{};
        for (auto& [pos,v]:cells) {
            auto& id=ids[v.material_id];
            if (!id) {
                auto it=std::ranges::find(piece.material_lut,v.material_id,&VoxelMaterialDef::id);
                require(it!=piece.material_lut.end(),"Unknown piece material.");
                auto m=*it;
                auto& lut=next.material_lut;
                int n=255;
                while (n && std::ranges::find(lut,n,&VoxelMaterialDef::id)!=lut.end()) --n;
                require(n>0,"No free material IDs.");
                m.id=id=uint8_t(n);
                m.key="voxel_"+std::to_string(n);
                lut.push_back(m);
            }
            v.material_id=id;
        }
        next.layers.push_back(packed(cells,true));
        next.attached_modular_parts["socket_chest"]="crafted_chest";
        next.integrity.total_shell_voxels+=uint32_t(cells.size());
        hero=std::move(next);
        return true;
    } catch (const std::exception& e) { last_error=e.what(); return false; }
}
} // namespace wol::studio
