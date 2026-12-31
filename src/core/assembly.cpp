#include "model.hpp"
#include <algorithm>
#include <cmath>

namespace wol::studio {
namespace {
using detail::require;
enum Color : uint8_t { Navy=6, Blue, Gold, Ice, Copper, Wine };
const std::array<VoxelMaterialDef,6> palette{{
    {Navy,"kit_ink","Midnight","cloth",{.08f,.14f,.25f}},
    {Blue,"kit_blue","Ocean steel","metal",{.12f,.38f,.61f},.4f,.45f},
    {Gold,"kit_brass","Brass","metal",{1.f,.65f,.22f},.35f,.6f},
    {Ice,"kit_ice","Sky crystal","mineral",{.32f,.92f,1.f},.24f,.15f,.24f},
    {Copper,"kit_copper","Copper","organic",{.71f,.25f,.11f}},
    {Wine,"kit_wine","Mulberry","cloth",{.52f,.13f,.28f}}
}};

const NamedSocket* findSocket(const StudioProject& p, const char* id, int bone) {
    auto it = std::ranges::find(p.sockets,id,&NamedSocket::socket_id);
    if (it == p.sockets.end() || it->parent_bone_id != bone) return nullptr;
    auto r = it->local_euler_deg;
    auto [x,y,z] = it->local_voxel_offset;
    int limit=p.grid==GridProfile::Hero ? 145 : 32;
    if (r.x || r.y || r.z || x < -limit || x > limit || y < -limit || y > limit || z < -limit || z > limit)
        return nullptr;
    return &*it;
}

const char* heroPart(Slot slot) {
    constexpr std::array<const char*,8> parts{"meridian_helm","meridian_braid","meridian_plate",
        "meridian_guards","meridian_greaves","meridian_wings","meridian_shield","meridian_blade"};
    return parts.at(size_t(slot));
}

// Native Hero coordinates. Each mirrored column includes the backing at
// depth steps so even a one-cell filigree line stays face-connected.
detail::Grid meridian(StudioProject& p,Slot slot) {
    auto def=kSlots.at(size_t(slot));
    auto socket=findSocket(p,def.socket,def.bone);
    require(socket,"Missing or rotated Hero socket.");
    auto right=slot==Slot::Arms ? findSocket(p,"socket_shoulder_r",12) : socket;
    require(right,"Missing or rotated right shoulder socket.");
    auto scale=[](int n){ return int(std::round(n*kHeroHeight/70.f)); };
    auto rest=def.restOffset;
    Vec3i anchor{scale(rest.x),scale(rest.y),scale(rest.z)};

    auto material=[&](VoxelMaterialDef m) {
        auto it=std::ranges::find(p.material_lut,m.key,&VoxelMaterialDef::key);
        if (it!=p.material_lut.end()) return it->id;
        for (int i=255;i>0;--i) {
            if (std::ranges::find(p.material_lut,i,&VoxelMaterialDef::id)!=p.material_lut.end()) continue;
            m.id=uint8_t(i);
            p.material_lut.push_back(m);
            return m.id;
        }
        throw std::runtime_error("No free Hero material IDs.");
    };
    auto ink=material({0,"meridian_ink","Carbon","metal",{.055f,.085f,.15f},.42f,.35f});
    auto blue=material({0,"meridian_blue","Peacock steel","metal",{.055f,.36f,.46f},.37f,.48f});
    auto trim=material({0,"meridian_trim","Meridian trim","metal",{1.f,.63f,.2f},.32f,.5f});
    auto light=material({0,"meridian_light","Polar glass","emissive",{.14f,.94f,1.f},.3f,0,1.15f});
    detail::Grid grid;
    auto cell=[&](int x,int y,int z,uint8_t id) {
        auto joint=x<0 ? right : socket;
        auto t=joint->local_voxel_offset;
        Vec3i pos{x+t.x-anchor.x,y+t.y-anchor.y,z+t.z-anchor.z};
        uint8_t bone=slot==Slot::Legs ? (x<0 ? 20 : 16) : joint->parent_bone_id;
        grid[pos]={id,detail::jitterAt(pos),bone};
    };
    auto put=[&](int a,int y,int z,uint8_t id) {
        cell(a,y,z,id);
        cell(-a-1,y,z,id);
    };
    if (slot==Slot::Head) {
        // Faceted vault, split luminous visor and swept temple vanes.
        for (int a=0;a<=23;++a) {
            int d=27-a/3-std::max(0,a-15);
            int bottom=269+a/3;
            for (int z=-d;z<=d;++z) {
                int roof=322-a/4-std::abs(z)/5;
                auto c=a<2 ? trim : a<4 ? ink : blue;
                put(a,roof,z,c);
                if (a%4==3 || std::abs(z)%5==4) put(a,roof-1,z,c);
                if (a==23) for (int y=bottom;y<roof;++y)
                    put(a,y,z,y==bottom || y==302 || z==-6 ? trim : y<286 ? ink : blue);
            }
            for (int y=bottom;y<=322-a/4-d/5;++y) {
                int eye=y-290-a/3;
                int gem=2*a+std::abs(y-307);
                auto c=eye>=-3 && eye<=3 ? ink : blue;
                if (eye>=0 && eye<=1 && a>=3 && a<=16) c=light;
                if (eye==4 || y==bottom || a==1 || gem==7) c=trim;
                if (gem<5) c=light;
                if (y<286 && a>=4 && a<=12 && a%3==1 && y>274+a/3) c=ink;
                int step=(a+1)/3-a/3+(a>=15);
                for (int i=0;i<=step;++i) {
                    put(a,y,d-i,c);
                    put(a,y,-d+i,y==bottom || y==300 || a<2 ? trim : ink);
                }
                if (c==trim || gem<6) put(a,y,d+1,c);
            }
        }
        for (int a=23;a<=32;++a) {
            int t=a-23;
            for (int y=291+3*t;y<=309+2*t;++y)
                for (int z=-3;z<=-2;++z)
                    put(a,y,z,z==-2 || y>=307+2*t ? trim : z==-3 ? light : ink);
        }
        // Seat the crown on the vertex of the head.
        for (int y=317;y<=322;++y) put(0,y,0,ink);
    } else if (slot==Slot::Chest) {
        // A fluted breastplate with a raised compass and graduated feather bars.
        for (int a=0;a<=39;++a) {
            int bottom=188+a/2+std::max(0,a-27);
            int top=244+std::min(a/2,10)-std::max(0,a-28);
            for (int y=bottom;y<=top;++y) {
                int z=31-a/4-std::max(0,a-26)/3-std::abs(y-224)/7;
                int r=3*a/2+std::abs(y-227);
                int bar=y-216-a/2;
                int edge=std::min({y-bottom,top-y,39-a});
                auto c=bar<0 && (bar+60)%7<2 ? ink : blue;
                if (edge<=1 || bar==0 || bar==1 || bar==6 || bar==12 || a<1) c=trim;
                if (r<=15) c=r<=6 ? light : r<=9 || r>=14 ? trim : ink;
                if (edge==4 && a%6==2) c=light;
                int relief=r<=6 ? 4 : r<=9 ? 3 : c==trim ? 1 : 0;
                // Back the inward steps, leaving flat spans one cell thick.
                bool step=(a+1)%4==0 || (a>=26 && (a-26)%3==2) || (std::abs(y-224)%7==6);
                for (int i=step ? -1 : 0;i<=relief;++i) put(a,y,z+i,c);
            }
            if (a>=22 && a<=23) {
                for (int z=-19;z<=22;++z)
                    put(a,253,z,a==22 ? trim : ink);
                for (int y=222;y<=253;++y)
                    put(a,y,-19,a==22 ? trim : blue);
            }
        }
    } else if (slot==Slot::Hair) {
        // A bound queue passes through the rear of the helm.
        for (int z=-30;z<=-17;++z) put(0,302,z,trim);
        for (int y=257;y<=305;++y) for (int a=0;a<=2;++a)
            put(a,y,-30,y%10<2 ? trim : (y/3+a)%2 ? ink : blue);
    } else if (slot==Slot::Arms) {
        for (int z=10;z<=18;++z) put(45,236,z,ink);
        for (int x=-10;x<=10;++x)
            for (int y=222+std::abs(x)/2;y<=245-std::abs(x)/2;++y) {
                int edge=y-222-std::abs(x)/2;
                put(45+x,y,18,edge==0 || edge==5 || y==245-std::abs(x)/2 ? trim :
                    std::abs(x)+std::abs(y-236)<4 ? light : edge<5 ? ink : blue);
            }
    } else if (slot==Slot::Legs) {
        for (int z=5;z<=14;++z) put(22,55,z,ink);
        for (int x=-7;x<=7;++x) for (int y=29+std::abs(x);y<=77-std::abs(x);++y) {
            int edge=77-y-std::abs(x);
            put(22+x,y,14,edge==0 || edge==6 || std::abs(x)==7 ? trim :
                x==0 && y>40 ? light : edge%9==0 ? ink : blue);
        }
    } else if (slot==Slot::Back) {
        for (int z=-26;z<=-18;++z) put(0,230,z,trim);
        for (int a=0;a<=75;++a) {
            int ridge=230+a*2/3;
            for (int i=0;i<6-a/20;++i) put(a,ridge-i,-26,i==0 ? trim : i==2 ? light : blue);
            // Taper the flight feathers toward the outer point.
            if (a>=42 && a%6<4) {
                int length=26-(a-42)/2-a%6;
                for (int i=3;i<=length;++i)
                    put(a,ridge-i,-26,i==length ? trim : a%6==0 ? light : blue);
            }
        }
    } else if (slot==Slot::Offhand) {
        for (int z=10;z<=25;++z) cell(71,136,z,ink);
        for (int x=-13;x<=13;++x) for (int y=-22;y<=18;++y) {
            int edge=std::min({13-std::abs(x),y+22-std::abs(x),18-y-std::abs(x)/2});
            if (edge<0) continue;
            int r=2*std::abs(x)+std::abs(y);
            cell(71+x,136+y,25,edge<2 || r==10 ? trim : r<6 ? light : edge==3 ? ink : blue);
        }
    } else if (slot==Slot::MainHand) {
        for (int z=9;z<=21;++z) cell(-72,136,z,ink);
        for (int y=120;y<=157;++y) for (int x=-1;x<=1;++x) cell(-72+x,y,21,y%6 ? ink : trim);
        for (int x=-12;x<=12;++x) for (int y=153;y<=155;++y) cell(-72+x,y,21,trim);
        for (int y=156;y<=242;++y) {
            int width=std::min(4,(242-y)/5);
            for (int x=-width;x<=width;++x)
                cell(-72+x,y,21,x==0 ? light : std::abs(x)==width ? trim : blue);
        }
    }
    return grid;
}

// Geometry is authored in the mannequin rest pose. Rebase each piece from
// its canonical anchor to the project's socket, preserving segment weights.
detail::Grid generate(const StudioProject& p, Slot slot, bool alt) {
    auto def = kSlots.at(size_t(slot));
    auto left = findSocket(p,def.socket,def.bone);
    auto right = findSocket(p,"socket_shoulder_r",12);
    require(left && (slot != Slot::Arms || right), "Missing or rotated outfit socket.");
    detail::Grid grid;
    auto put = [&](int x,int y,int z,Color color,int bone=0) {
        auto socket = slot == Slot::Arms && x < 0 ? right : left;
        auto t = socket->local_voxel_offset;
        if (slot==Slot::MainHand) z+=4;
        auto a = def.restOffset;
        Vec3i pos{x+t.x-a.x,y+t.y-a.y,z+t.z-a.z};
        grid[pos] = {color,detail::jitterAt(pos),uint8_t(bone ? bone : socket->parent_bone_id)};
    };
    if (slot == Slot::Chest || slot == Slot::Legs || slot == Slot::Arms) {
        auto base = std::ranges::find(p.layers,VoxelLayerKind::BaseBody,&VoxelLayer::kind);
        require(base != p.layers.end(),"Missing mannequin body.");
        for (auto& brick : base->bricks) for (int i=0;i<512;++i) {
            auto v = brick.voxels[i];
            if (!v.material_id) continue;
            auto c = brick.brick_coord;
            int x=c.x*8+i%8, y=c.y*8+i/8%8, z=c.z*8+i/64;
            int a = x<0 ? -x-1 : x, side = x<0 ? 4 : 0;
            int bone = v.bone_id;
            Color color = alt ? Wine : Blue;
            bool raised = false;
            if (slot == Slot::Chest) {
                if (!((bone>=1 && bone<=4) || bone==7 || bone==11) || y<34) continue;
                if (y<46 || y>=55) color=Navy;
                if (y==36 || y==38 || y==54 || y==46+a/2) color=Gold;
                if (z>=3 && a+std::abs(y-50)<=2) color=a+std::abs(y-50)==2 ? Gold : Ice;
                raised = y>=46 && y<=53 && std::abs(z)>=3;
            } else if (slot == Slot::Arms) {
                if (bone!=8+side && bone!=9+side) continue;
                if (y<34) continue;
                if (y>41 && (alt || y<48)) {
                    put(x,y,z,Navy,bone);
                    continue;
                }
                if (y==34 || y==41 || y==48 || y==52) color=Gold;
                if (y>=53 || y==36) color=Navy;
                raised = a>=11 && y>=48;
            } else {
                if (bone==1 && y<34) {
                    put(x,y,z,Navy,bone);
                    continue;
                }
                if (bone<15 || bone>22) continue;
                if (y>=21 || y<=4) color=Navy;
                if (y==20 || y==5 || y==31 || y==1) color=Gold;
                if (alt && y>15 && y<31) color=Wine;
                raised = !alt && y>=15 && y<=20 && z>=1;
            }
            put(x,y,z,color,bone);
            if (raised) {
                if (slot==Slot::Arms) put(x+(x<0?-1:1),y,z,color,bone);
                else put(x,y,z+(z<0?-1:1),color,bone);
            }
        }
    } else if (slot == Slot::Hair) {
        for (int x=-5;x<5;++x) for (int z=-6;z<5;++z) {
            int a=std::abs(2*x+1), b=std::abs(2*z+1), r=a*a+b*b;
            if (r>122) continue;
            int top=70-r/32;
            int bottom=z<-2 ? 58+a/3 : a>=7 && z<=2 ? 61+z : 66+a/4;
            for (int y=bottom;y<=top;++y)
                if (y>=68 || r>=74 || (z<-2 && y<=61))
                    put(x,y,z,alt ? Navy : (a==7 ? Wine : Copper));
        }
        if (alt) for (int y=48;y<=61;++y) for (int x=-2;x<2;++x)
            for (int z=-8;z<=-6;++z) put(x+(y/2)%2,y,z,y%5==0 ? Gold : Navy);
    } else if (slot == Slot::Back) {
        if (alt) {
            for (int y=13;y<=53;++y) {
                int w=7+(53-y)/6;
                for (int x=-w;x<w;++x) {
                    int a=x<0?-x-1:x;
                    int z=-6-(53-y)/7;
                    for (int d=0;d<=1;++d)
                        put(x,y,z-d,y==14 || a==w-1 ? Gold : a%4==0 ? Navy : Wine);
                }
            }
        } else {
            for (int sign : {-1,1}) for (int a=0;a<28;++a) {
                int ridge=51+a*2/3;
                for (int y=43-a/3;y<=ridge;++y) {
                    int distance=ridge-y;
                    if (distance>5 && (a+distance/3)%6==0) continue;
                    if (distance>5 && a+distance/3>27) continue;
                    for (int d=0;d<=1;++d)
                        put(sign>0?a:-1-a,y,-6-a/5-d,distance==0 ? Gold : distance<4 ? Navy :
                            (a+distance/3)%6==1 ? Ice : Blue);
                }
            }
        }
    } else if (slot == Slot::Offhand) {
        for (int z=1;z<=5;++z) for (int y=30;y<=32;++y) put(16,y,z,Navy);
        for (int x=-7;x<=7;++x) for (int y=-12;y<=10;++y) {
            int a=std::abs(x);
            int edge=alt ? 64-x*x-y*y : std::min({7-a,10-y-a/2,12+y-a*2});
            if (edge<0) continue;
            Color c=edge<(alt?14:1) ? Gold : alt ? Wine : Blue;
            if (a*2+std::abs(y)<=6) c=a*2+std::abs(y)<=3 ? Ice : Gold;
            for (int z=5;z<=7-a/4;++z) put(16+x,31+y,z,c);
        }
    } else if (slot == Slot::MainHand) {
        for (int z=-3;z<=1;++z) for (int y=30;y<=32;++y) put(-16,y,z,Gold);
        for (int y=alt?2:25;y<=(alt?58:36);++y)
            for (int x=-17;x<=-16;++x) put(x,y,1,y%9==0 ? Gold : Navy);
        if (alt) {
            for (int y=-6;y<=6;++y) for (int x=-4;x<=4;++x) {
                int r=std::abs(x)*3+std::abs(y)*2;
                if (r<=13) put(-16+x,61+y,1,r>=9 ? Gold : Ice);
            }
        } else {
            for (int x=-5;x<=5;++x) for (int z=0;z<=2;++z)
                for (int y=36;y<=36+std::abs(x)/4;++y) put(-16+x,y,z,Gold);
            for (int y=37;y<=62;++y) for (int x=-2;x<=2;++x)
                if (std::abs(x)*2<=62-y) for (int z=0;z<=1;++z)
                    put(-16+x,y,z,x==0 ? Ice : std::abs(x)==1 ? Blue : Ice);
        }
    }
    return grid;
}
} // namespace

int StudioCore::Equipped(const StudioProject& p, Slot slot) {
    if (p.grid==GridProfile::Hero) {
        if (int(slot)<0 || slot>=Slot::Count || p.height_voxels!=kHeroHeight ||
            p.base_source!=BaseAssetSource::ProceduralPlaceholder) return 3;
        auto def=kSlots.at(size_t(slot));
        auto part=p.attached_modular_parts.find(def.socket);
        if (slot==Slot::Arms) {
            auto right=p.attached_modular_parts.find("socket_shoulder_r");
            if (right==p.attached_modular_parts.end() ? part!=p.attached_modular_parts.end() :
                part==p.attached_modular_parts.end() || part->second!=right->second) return 3;
        }
        if (part==p.attached_modular_parts.end()) return 0;
        return part->second==heroPart(slot) || part->second==CraftedId(slot) ? 1 : 3;
    }
    if (slot==Slot::Head) return int(GetHeadItem(p));
    auto def=kSlots.at(size_t(slot));
    if (p.base_source!=BaseAssetSource::ProceduralPlaceholder || p.height_voxels!=70) return 3;
    auto get=[&](const char* id) {
        auto it=p.attached_modular_parts.find(id);
        if (it==p.attached_modular_parts.end()) return 0;
        return it->second==def.first ? 1 : it->second==def.second ? 2 : 3;
    };
    int value=get(def.socket);
    if (slot==Slot::Arms && get("socket_shoulder_r")!=value) return 3;
    return value;
}

bool StudioCore::Equip(StudioProject& project, Slot slot, int variant) {
    last_error.clear();
    try {
        require(variant>=0 && variant<=2 && slot<Slot::Count && int(slot)>=0,"Invalid outfit selection.");
        bool hero=project.grid==GridProfile::Hero;
        require(!hero || variant<=1,"Unknown Hero kit.");
        if (!hero && slot==Slot::Head) return SetHeadItem(project,HeadItem(variant));
        int current=Equipped(project,slot);
        require(current!=3,"This slot is unavailable.");
        if (current==variant) return true;
        auto p=project;
        auto def=kSlots.at(size_t(slot));
        std::string name=std::string("Studio ")+def.label;
        auto old=std::ranges::find(p.layers,name,&VoxelLayer::name);
        if (current) {
            require(old!=p.layers.end() && old->kind==VoxelLayerKind::ModularOutfit && !old->locked,
                    "Outfit layer missing or locked.");
            detail::removePartLayer(p,old);
            p.attached_modular_parts.erase(def.socket);
            if (slot==Slot::Arms) p.attached_modular_parts.erase("socket_shoulder_r");
        }
        if (variant) {
            require(std::ranges::find(p.layers,name,&VoxelLayer::name)==p.layers.end(),"Layer name in use.");
            // Older mannequins have a single head anchor. Add a sibling for independent hair.
            if (slot==Slot::Hair && std::ranges::find(p.sockets,def.socket,&NamedSocket::socket_id)==p.sockets.end()) {
                auto head=findSocket(p,"socket_head",6);
                require(head!=nullptr,"Missing head socket.");
                p.sockets.push_back({def.socket,6,head->local_voxel_offset});
            }
            auto grid=hero ? meridian(p,slot) : generate(p,slot,variant==2);
            StudioProject kit;
            // Retain enclosed emissive and translucent cells, including edited materials.
            kit.grid=p.grid;
            kit.asset_category="modular_part";
            kit.material_lut=p.material_lut;
            for (auto& m:palette)
                if (!hero && std::ranges::find(kit.material_lut,m.id,&VoxelMaterialDef::id)==kit.material_lut.end())
                    kit.material_lut.push_back(m);
            kit.layers.push_back({name,VoxelLayerKind::ModularOutfit});
            auto body=hero ? p.bodyCells() : 0u;
            kit.integrity.total_shell_voxels=p.integrity.total_shell_voxels-body;
            detail::packShell(kit,grid,true);
            p.integrity.total_shell_voxels=body+kit.integrity.total_shell_voxels;
            // Stable overlap priority, independent of the order of swaps.
            auto rank=[](const VoxelLayer& l) {
                if (l.kind==VoxelLayerKind::ModularOutfit)
                    for (size_t i=0;i<kSlots.size();++i)
                        if (l.name==std::string("Studio ")+kSlots[i].label) return int(i);
                return int(Slot::Count);
            };
            auto at=std::ranges::find_if(p.layers,[&](const auto& l){ return rank(l)<int(slot); });
            p.layers.insert(at,std::move(kit.layers.front()));
            p.attached_modular_parts[def.socket]=hero ? heroPart(slot) : variant==1 ? def.first : def.second;
            if (slot==Slot::Arms) p.attached_modular_parts["socket_shoulder_r"]=p.attached_modular_parts.at(def.socket);
        }
        if (hero) {
            require(p.equipmentStorage()<=kEquipmentBudget,"Equipment exceeds 300,000 cells.");
            project=std::move(p);
            return true;
        }
        std::array<bool,256> used{};
        for (auto& layer:p.layers) for (auto& b:layer.bricks)
            for (auto v:b.voxels) used[v.material_id]=true;
        for (auto& m:palette) {
            auto it=std::ranges::find(p.material_lut,m.id,&VoxelMaterialDef::id);
            if (used[m.id]) {
                if (it==p.material_lut.end()) p.material_lut.push_back(m);
                else require(it->key==m.key,"Outfit palette conflict.");
            } else if (it!=p.material_lut.end() && *it==m) p.material_lut.erase(it);
        }
        project=std::move(p);
        return true;
    } catch (const std::exception& e) {
        last_error=e.what();
        return false;
    }
}
} // namespace wol::studio
