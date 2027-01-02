#include "model.hpp"
#include <algorithm>
#include <cmath>
#include <climits>

namespace wol::studio {
namespace {
using detail::require;
using detail::Grid;

NamedSocket anchor(const StudioProject& p,Slot slot,bool right=false) {
    auto def=kSlots.at(size_t(slot));
    auto id=right ? "socket_shoulder_r" : def.socket;
    auto it=std::ranges::find(p.sockets,id,&NamedSocket::socket_id);
    if (it==p.sockets.end() && slot==Slot::Hair && !p.isPiece()) {
        auto hair=anchor(p,Slot::Head);
        hair.socket_id=id;
        return hair;
    }
    require(p.grid==GridProfile::Hero && p.height_voxels==317 && it!=p.sockets.end() &&
            it->parent_bone_id==(right ? 12 : def.bone) && !it->local_euler_deg.x &&
            !it->local_euler_deg.y && !it->local_euler_deg.z,"Missing or rotated Hero equipment socket.");
    return *it;
}

uint8_t binding(Slot slot,Vec3i c) {
    if (slot==Slot::Chest && c.y<165) return 1;
    if (slot==Slot::Arms) return c.x<0 ? 12 : 8;
    if (slot==Slot::Legs) return c.x<0 ? 20 : 16;
    return kSlots.at(size_t(slot)).bone;
}

Vec3i translate(Vec3i pos,uint8_t bone,Slot slot,const StudioProject& from,const StudioProject& to) {
    bool right=slot==Slot::Arms && (bone==12 || bone==13);
    auto a=anchor(from,slot,right).local_voxel_offset;
    auto b=anchor(to,slot,right).local_voxel_offset;
    return {pos.x+b.x-a.x,pos.y+b.y-a.y,pos.z+b.z-a.z};
}

StudioProject bodyOnly(StudioProject p) {
    require(!p.isPiece(),"Open a Hero first.");
    std::erase_if(p.layers,[](auto& l){return l.kind==VoxelLayerKind::ModularOutfit;});
    return p;
}

// Flood face-connected air runs instead of allocating the body bounding box.
// Each occupied XY column contributes at most one more run than solid cells.
// A missing neighboring column is exterior all the way along Z.
class BodyFit {
    struct Run { int low,high; bool outside=false; };
    using Column=std::pair<int,int>;
    std::map<Column,std::vector<Run>> air;
public:
    explicit BodyFit(const StudioProject& hero):BodyFit(BuildLodPreview(bodyOnly(hero),LodTier{})) {}
    explicit BodyFit(const LodPreview& surface) {
        // Grid is sorted by X, Y, Z. Keep the last run open as cells arrive.
        for (auto& [c,v]:surface.cells) {
            require(c.x>INT_MIN && c.x<INT_MAX && c.y>INT_MIN && c.y<INT_MAX &&
                    c.z>INT_MIN && c.z<INT_MAX,"Body coordinates exceed fit bounds.");
            auto& runs=air[{c.x,c.y}];
            if (runs.empty()) runs.push_back({INT_MIN,INT_MAX});
            if (runs.back().low==c.z) runs.back().low=c.z+1;
            else {
                runs.back().high=c.z-1;
                runs.push_back({c.z+1,INT_MAX});
            }
        }
        struct Visit { Column column; Run* run; };
        std::vector<Visit> queue;
        auto mark=[&](Column xy,Run& run) {
            if (!run.outside) {
                run.outside=true;
                queue.push_back({xy,&run});
            }
        };
        auto neighbors=[](Column xy) {
            auto [x,y]=xy;
            return std::array{Column{x-1,y},Column{x+1,y},Column{x,y-1},Column{x,y+1}};
        };
        for (auto& [xy,runs]:air) {
            mark(xy,runs.front());
            mark(xy,runs.back());
            if (std::ranges::any_of(neighbors(xy),[&](auto n){return !air.contains(n);}))
                for (auto& run:runs) mark(xy,run);
        }
        for (size_t i=0;i<queue.size();++i) {
            auto [xy,run]=queue[i];
            for (auto n:neighbors(xy)) {
                auto it=air.find(n);
                if (it==air.end()) continue;
                auto& runs=it->second;
                auto r=std::ranges::lower_bound(runs,run->low,{},&Run::high);
                for (;r!=runs.end() && r->low<=run->high;++r) mark(n,*r);
            }
        }
    }
    bool blocks(Vec3i c) const {
        auto it=air.find({c.x,c.y});
        if (it==air.end()) return false;
        auto r=std::ranges::lower_bound(it->second,c.z,{},&Run::high);
        return r->low>c.z || !r->outside;
    }
};

// Depth profiles are only for generating initial shells.
struct Span {
    int front=-10000, back=10000;
    void add(int z) { front=std::max(front,z); back=std::min(back,z); }
    bool contains(int z) const { return z>=back && z<=front; }
};
using Profile=std::map<std::pair<int,int>,Span>;
Profile measure(const StudioProject& body,bool torso) {
    Profile rows;
    for (auto& [pos,v]:BuildLodPreview(body,LodTier::Lod0_2_5cm).cells) {
        if (torso && (pos.y<165 || pos.y>270 || pos.x< -72 || pos.x>=72)) continue;
        if (torso && v.bone_id>5 && v.bone_id!=7 && v.bone_id!=11) continue;
        rows[{pos.x,pos.y}].add(pos.z);
    }
    return rows;
}

// Size the guards from the current rigid segment. Sample the whole body
// behind each panel so nearby sculpted features also affect clearance.
Grid fitted(const StudioProject& hero,Slot slot,int gap,int width,bool blank) {
    auto body=bodyOnly(hero);
    auto surface=BuildLodPreview(body,LodTier::Lod0_2_5cm);
    auto rows=measure(body,false);
    Grid cells;
    bool paired=slot==Slot::Arms || slot==Slot::Legs;
    for (int side=0;side<=int(paired);++side) {
        auto bone=kSlots[size_t(slot)].bone;
        if (paired) bone=uint8_t((slot==Slot::Arms ? 8 : 16)+side*4);
        Span xs,ys,zs;
        for (auto& [pos,v]:surface.cells) if (v.bone_id==(slot==Slot::Back ? 4 : bone)) {
            xs.add(pos.x); ys.add(pos.y); zs.add(pos.z);
        }
        require(xs.front>=xs.back,"Missing Hero surface for this slot.");
        int cx=(xs.front+xs.back)>>1, cy=(ys.front+ys.back)/2;
        // Round mirrored centers toward the same face of the symmetry plane.
        if (paired && side) cx=(xs.front+xs.back+1)>>1;
        int w=(xs.front-xs.back+1)/2, h=(ys.front-ys.back+1)/2;
        bool rear=slot==Slot::Back || slot==Slot::Hair;
        switch (slot) {
        case Slot::Head: cy=ys.front-10; h=8; w+=gap+2; break;
        case Slot::Hair: cy=ys.back+6; h+=6; w=w*2/3; break;
        case Slot::Arms: cy=ys.front-16; h=17; w=std::min(w,14); break;
        case Slot::Legs: h=std::max(9,h-4); break;
        case Slot::Back: cy=ys.front-12; w+=46; h=30; break;
        case Slot::Offhand: w+=13; h+=22; break;
        case Slot::MainHand: w=10; h=60; cy-=32; break;
        default: break;
        }
        w=std::clamp(w+width,3,110);
        h=std::clamp(h,5,80);
        int z=rear ? zs.back : zs.front;
        for (auto& [xy,span]:rows)
            if (std::abs(xy.first-cx)<=w+gap && std::abs(xy.second-cy)<=h+gap)
                z=rear ? std::min(z,span.back) : std::max(z,span.front);
        int dir=rear ? -1 : 1;
        z+=dir*(gap+1);
        auto rest=kSlots[size_t(slot)].restOffset;
        auto offset=anchor(hero,slot,side && slot==Slot::Arms).local_voxel_offset;
        auto scale=[](int n){ return int(std::round(n*kHeroHeight/70.f)); };
        auto put=[&](int x,int y,int relief,int m) {
            Vec3i pos{x+offset.x-scale(rest.x),y+offset.y-scale(rest.y),z+dir*relief+offset.z-scale(rest.z)};
            cells[pos]={uint8_t(m),detail::jitterAt({x,y,z+dir*relief}),bone};
        };
        if (blank) {
            put(cx,cy,0,1);
            if (!paired && slot!=Slot::Offhand && slot!=Slot::MainHand) put(-1-cx,cy,0,1);
            continue;
        }
        for (int i=-w;i<=w;++i) {
            int x=cx+i;
            if (slot==Slot::Back || slot==Slot::Head || slot==Slot::Hair) x=i;
            int a=x<0 ? -1-x : x;
            if (!paired && slot!=Slot::Offhand && slot!=Slot::MainHand && a>=w) continue;
            if (paired || slot==Slot::Offhand || slot==Slot::MainHand) a=std::abs(i);
            int low=-h+a/2,high=h-a/3,curve=(w-a)/3;
            if (slot==Slot::Back) {
                high=5+a/2;
                low=high-12-(w-a)/3-(a%8)*2;
                curve=a/5;
            } else if (slot==Slot::Hair) {
                low=-h+a+(a%5)*2; high=h-a/2; curve=(w-a)/3+a%3;
            } else if (slot==Slot::Head) {
                low=-h+std::min(4,a/3); high=h-a/4; curve=(w-a)/3;
            } else if (slot==Slot::Offhand) low=-h+a;
            else if (slot==Slot::MainHand) { low=-h+a*4; high=h-a/2; curve=0; }
            for (int j=low;j<=high;++j) {
                int edge=std::min({j-low,high-j,w-a});
                int gem=2*a+std::abs(j);
                int m=edge<2 || high-j==6 ? 2 : gem<5 ? 4 : gem<8 ? 2 : (j+100-a/2)%12<2 ? 3 : 1;
                if (slot==Slot::Hair) m=j==8 || j==9 ? 2 : a%4==0 ? 3 : 1;
                if (slot==Slot::Back) m=high-j<2 || j==low ? 2 : a%8==0 ? 3 : high-j==4 ? 4 : 1;
                if (slot==Slot::MainHand) {
                    if (j>19 && a>2 && std::abs(j-22)>2) continue;
                    if (j<20 && a>(w+1)/2) continue;
                    m=std::abs(j-22)<=2 || j>high-4 || j<low+3 ? 2 : j>22 ? 3 : a==0 ? 4 : 1;
                }
                int thickness=slot==Slot::Hair ? 5 : m==2 ? 4 : 3;
                for (int d=0;d<thickness;++d) put(x,cy+j,curve+d,m);
                // Wrap the temples and outer guard edges toward the body.
                // Stop short of the nearest sculpted column, even on an asymmetric Hero.
                bool temple=slot==Slot::Head && a>=w-2 && std::abs(j)<=2;
                bool flank=paired && (side ? -i : i)>=w-1;
                if (temple || flank) {
                    int stop=temple ? -5 : 0;
                    for (int dx=-gap;dx<=gap;++dx) {
                        auto row=rows.find({x+dx,cy+j});
                        if (row!=rows.end()) stop=std::max(stop,row->second.front+gap+1);
                    }
                    for (int d=stop;d<z+curve;++d)
                        put(x,cy+j,d-z,(temple ? std::abs(j)==2 : j-low<2 || high-j<2) ? 2 : 3);
                }
            }
        }
    }
    return cells;
}

VoxelLayer packed(const Grid& cells,Slot slot,bool equipped=false) {
    VoxelLayer layer{std::string(equipped ? "Studio " : "Draft ")+kSlots[size_t(slot)].label,
        equipped ? VoxelLayerKind::ModularOutfit : VoxelLayerKind::CustomSculpt};
    std::map<Vec3i,size_t> index;
    for (auto [pos,v]:cells) {
        auto [x,y,z]=pos;
        require(StudioCore::PieceCell(slot,pos,v.bone_id),"Outside equipment bounds or wrong rigid bone.");
        Vec3i c{x>>3,y>>3,z>>3};
        auto [it,added]=index.emplace(c,layer.bricks.size());
        if (added) layer.bricks.push_back({c});
        auto& b=layer.bricks[it->second];
        b.voxels[(x&7)+8*(y&7)+64*(z&7)]=v;
        ++b.occupied_count;
    }
    return layer;
}

StudioProject pieceTemplate(const StudioProject& hero,Slot slot,int clearance,int width) {
    require(!hero.isPiece(),"Open a Hero first.");
    require(clearance>=0 && clearance<=8 && width>=-8 && width<=8,"Invalid equipment dimensions.");
    StudioProject p;
    p.grid=p.integrity.grid=GridProfile::Hero;
    p.height_voxels=kHeroHeight;
    p.schema_version="0.8.0";
    p.asset_category="modular_part";
    p.asset_name=std::string("Forged ")+kSlots.at(size_t(slot)).label;
    p.sockets={anchor(hero,slot)};
    if (slot==Slot::Arms) p.sockets.push_back(anchor(hero,slot,true));
    p.clearance=clearance;
    p.widthAdjustment=width;
    p.material_lut={{1,"plate","Petrol steel","metal",{.06f,.38f,.48f},.36f,.48f},
                    {2,"edge","Brushed gold","metal",{1,.64f,.24f},.36f,.5f},
                    {3,"lining","Midnight","cloth",{.055f,.1f,.2f}},
                    {4,"rune","Frost","emissive",{.23f,.95f,1},.4f,0,1.2f}};
    p.layers={{"Draft",VoxelLayerKind::CustomSculpt},{"Piece paint",VoxelLayerKind::VoxelPaint}};
    return p;
}

Grid aligned(const StudioProject& hero,const StudioProject& piece,std::map<Vec3i,PiecePaint>* paint=nullptr) {
    auto slot=StudioCore::PieceSlot(piece);
    for (bool right:{false,true}) {
        if (right && slot!=Slot::Arms) break;
        anchor(hero,slot,right);
    }

    require(piece.layers.size()>=2 && piece.layers.size()<=65 &&
            piece.layers.back().kind==VoxelLayerKind::VoxelPaint &&
            piece.material_lut.size()<=32,"Open an editable equipment piece.");
    std::array<bool,33> seen{};
    for (auto& m:piece.material_lut) {
        require(m.id && m.id<=32 && !seen[m.id],"Invalid or duplicate piece material ID.");
        seen[m.id]=true;
        detail::validateMaterial(m);
    }
    for (int id=1;id<=4;++id)
        require(std::ranges::find(piece.material_lut,id,&VoxelMaterialDef::id)!=piece.material_lut.end(),
                "Missing piece palette entry.");
    // Reopening a layered source rebases even its hidden cuts and selection.
    // Validate them here too, before preview or equip accepts the placement.
    auto maskPosition=[&](Vec3i c) {
        auto bone=binding(slot,c);
        auto dst=translate(c,bone,slot,piece,hero);
        require(StudioCore::PieceCell(slot,dst,slot==Slot::Chest ? binding(slot,dst) : bone),
                "Mask crosses the center or slot boundary.");
        return dst;
    };
    for (auto c:piece.selection) maskPosition(c);
    Grid result;
    size_t stored=0;
    for (auto& layer:piece.layers) {
        bool sculpt=layer.kind==VoxelLayerKind::CustomSculpt;
        require(sculpt || &layer==&piece.layers.back(),"Expected sculpt layers followed by paint.");
        for (auto c:layer.cuts) {
            auto pos=maskPosition(c);
            if (layer.visible) result.erase(pos);
        }
        for (auto& b:layer.bricks) for (int i=0;i<512;++i) {
            auto v=b.voxels[i];
            if (!v.material_id) continue;
            require(v.material_id<=32 && seen[v.material_id],"Unknown piece material.");
            auto [x,y,z]=b.brick_coord;
            Vec3i source{8*x+i%8,8*y+i/8%8,8*z+i/64};
            auto pos=translate(source,v.bone_id,slot,piece,hero);
            if (slot==Slot::Legs && v.bone_id==1)
                require((source.x<0)==(pos.x<0),"Belt crosses the paired placement center.");
            require(StudioCore::PieceCell(slot,pos,v.bone_id),"Outside equipment bounds or wrong rigid bone.");
            if (sculpt) require(++stored<=kEquipmentBudget,"Piece exceeds equipment capacity.");
            if (!layer.visible) continue;
            if (sculpt) result[pos]=v;
            else {
                auto base=result.find(pos);
                if (base==result.end()) continue; // Hidden support, retained in editable source.
                require(base->second.bone_id==v.bone_id,"Paint needs a matching rigid sculpt cell.");
                if (paint) paint->emplace(pos,PiecePaint{base->second.material_id,v.color_jitter,v.bone_id,v.flags});
                base->second.material_id=v.material_id;
            }
        }
    }
    require(result.size()<=kEquipmentBudget,"Piece exceeds equipment capacity.");
    return result;
}
} // namespace

// Only the visible non-outfit stack contributes to BodyFit. Keep an exact
// snapshot because projects can be edited in place without a revision counter.
struct StudioCore::FitCache {
    struct Layer {
        VoxelLayerKind kind;
        std::vector<SparseBrick8x8x8> bricks;
        std::set<Vec3i> cuts;
    };
    BodyFit body;
    std::vector<Layer> layers;

    static bool contributes(const VoxelLayer& l) {
        return l.visible && l.kind!=VoxelLayerKind::ModularOutfit;
    }
    explicit FitCache(const StudioProject& hero) : body(hero) {
        for (const auto& l:hero.layers) if (contributes(l))
            layers.push_back({l.kind,l.bricks,l.cuts});
    }
    bool matches(const StudioProject& hero) const {
        if (hero.isPiece()) return false;
        auto it=layers.begin();
        for (const auto& l:hero.layers) if (contributes(l)) {
            if (it==layers.end() || it->kind!=l.kind || it->cuts!=l.cuts || it->bricks!=l.bricks)
                return false;
            ++it;
        }
        return it==layers.end();
    }
};
PoseFit InspectHeroFit(const StudioProject& hero,ViewportPose stance) {
    require(hero.grid==GridProfile::Hero && !hero.isPiece(),"Pose fit requires a Hero.");
    std::set<Vec3i> gear;
    auto visible=detail::buildLod(hero,LodTier{},false,&gear);
    PoseFit result{gear.size()};
    if (gear.empty()) return result;
    auto body=BuildLodPreview(bodyOnly(hero),LodTier{});
    BodyFit rest(body);
    // Grounding is a shared translation. Preview-only joint caps aren't authored body.
    auto pose=InspectHeroPose(visible,stance);
    struct Square { double y,z; const PoseTransform* t; };
    auto square=[&](Vec3i p,PackedVoxel v) {
        auto& t=pose.at(v.bone_id);
        double y=p.y+.5,z=p.z+.5;
        return Square{t.cosine*y-t.sine*z+t.translation.y,t.sine*y+t.cosine*z+t.translation.z,&t};
    };
    // Sagittal rotations preserve X. Overlapping centers differ by at most
    // sqrt(2) in Y/Z, so only nine neighboring two-cell bins can contribute.
    auto bin=[](double v){ return int(std::floor(v*.5)); };
    std::map<Vec3i,std::vector<Square>> bins;
    if (stance!=ViewportPose::TPose) for (auto& [p,v]:body.cells) {
        auto s=square(p,v);
        bins[{p.x,bin(s.y),bin(s.z)}].push_back(s);
    }
    auto overlaps=[](Square a,Square b) {
        // Separating axes of both unit squares. Ignore face contact and
        // sub-0.0001-cell differences from float pivot transforms.
        auto& u=*a.t;
        auto& v=*b.t;
        double radius=.5*(1+std::abs(u.cosine*v.cosine+u.sine*v.sine)
                            +std::abs(u.sine*v.cosine-u.cosine*v.sine))-.0001;
        double y=a.y-b.y,z=a.z-b.z;
        for (auto t:{a.t,b.t})
            if (std::abs(y*t->cosine+z*t->sine)>=radius ||
                std::abs(z*t->cosine-y*t->sine)>=radius) return false;
        return true;
    };
    size_t remaining=8000000;
    for (auto p:gear) {
        if (rest.blocks(p)) { ++result.restBlocked; continue; }
        if (bins.empty()) continue;
        auto a=square(p,visible.cells.at(p));
        bool hit=false;
        for (int y=bin(a.y)-1;y<=bin(a.y)+1 && !hit;++y)
            for (int z=bin(a.z)-1;z<=bin(a.z)+1 && !hit;++z) {
                auto it=bins.find({p.x,y,z});
                if (it==bins.end()) continue;
                for (auto b:it->second) {
                    if (!remaining) { result.complete=false; return result; }
                    --remaining;
                    if (overlaps(a,b)) { hit=true; break; }
                }
            }
        if (hit) ++result.newClips;
    }
    return result;
}

void detail::validatePieceSource(const StudioProject& hero,const VoxelLayer& layer) {
    auto& piece=*layer.source;
    auto palette=piece.material_lut;
    std::ranges::sort(palette,{},&VoxelMaterialDef::id);
    require(piece.offsets==layer.offsets && palette.size()==layer.palette.size() &&
            layer.fit==std::array{piece.clearance,piece.widthAdjustment,piece.offsets[0].z},"Invalid source fit or palette.");
    std::array<uint8_t,256> ids{};
    for (size_t i=0;i<palette.size();++i) ids[palette[i].id]=layer.palette[i];
    std::map<Vec3i,PiecePaint> paint;
    auto cells=aligned(hero,piece,&paint);
    for (auto& [pos,v]:paint) v.baseMaterial=ids[v.baseMaterial];
    require(paint==layer.piecePaint,"Piece paint disagrees with source.");
    for (auto& b:layer.bricks) for (int i=0;i<512;++i) if (b.voxels[i].material_id) {
        auto [x,y,z]=b.brick_coord;
        auto it=cells.find({8*x+i%8,8*y+i/8%8,8*z+i/64});
        require(it!=cells.end(),"Missing piece source cell.");
        it->second.material_id=ids[it->second.material_id];
        require(it->second==b.voxels[i],"Worn cell disagrees with source.");
        cells.erase(it);
    }
    require(cells.empty(),"Missing worn cells.");
}

Slot StudioCore::PieceSlot(const StudioProject& p) {
    require(p.isPiece() && !p.sockets.empty(),"Expected a socketed Hero piece.");
    for (size_t i=0;i<kSlots.size();++i) {
        if (std::ranges::find(p.sockets,kSlots[i].socket,&NamedSocket::socket_id)==p.sockets.end()) continue;
        auto slot=Slot(i);
        require(p.sockets.size()==(slot==Slot::Arms ? 2 : 1),"Unexpected piece sockets.");
        anchor(p,slot);
        if (slot==Slot::Arms) anchor(p,slot,true);
        return slot;
    }
    throw std::runtime_error("Unknown equipment socket.");
}

CellVolume StudioCore::PieceVolume(Slot slot,int side) {
    if (slot==Slot::Chest) return {{-72,154,-80},{72,271,81}};
    if (slot!=Slot::Arms && slot!=Slot::Legs) side=0;
    return {{side>0 ? 0 : -200,0,-160},{side<0 ? 0 : 200,400,161}};
}

bool StudioCore::PieceCell(Slot slot,Vec3i pos,uint8_t bone) {
    if (!PieceVolume(slot).contains(pos)) return false;
    if (slot==Slot::Chest) {
        // Existing plates use the chest mount throughout their original volume.
        if (bone==4) return pos.y>=165;
        return bone==(pos.y<172 ? 1 : pos.y<195 ? 2 : pos.y<215 ? 3 : 4);
    }
    // Explicit cell IDs opt in. Generated and imported pieces keep their defaults.
    auto primary=binding(slot,pos);
    if (slot==Slot::Arms) return bone==primary || bone==primary+1;
    if (slot==Slot::Legs) return bone==1 || (bone>=primary-1 && bone<=primary+1);
    return bone==primary;
}

StudioProject StudioCore::ImportPieceVox(const StudioProject& hero,Slot slot,const std::string& file,int yawTurns) {
    auto piece=pieceTemplate(hero,slot,2,0);
    std::array<VoxelMaterialDef,256> palette;
    auto cells=detail::readVox(file,true,palette);
    require(cells.size()<=kEquipmentBudget,"VOX exceeds 300,000 equipment cells.");
    require(yawTurns>=0 && yawTurns<4,"Expected a quarter turn.");
    auto rotate=[=](Vec3i c) {
        for (int i=0;i<yawTurns;++i) c={c.z,c.y,-c.x};
        return c;
    };
    auto lo=rotate(cells.begin()->first),hi=lo;
    for (auto& [c,v]:cells) {
        auto [x,y,z]=rotate(c);
        lo={std::min(lo.x,x),std::min(lo.y,y),std::min(lo.z,z)};
        hi={std::max(hi.x,x),std::max(hi.y,y),std::max(hi.z,z)};
    }
    auto& socket=piece.sockets.front();
    auto [x,y,z]=RigPivot(socket.parent_bone_id,kHeroHeight);
    auto offset=socket.local_voxel_offset;
    // Upright weapons grip near the base. Paired guards span X=0.
    int grip=(hi.y-lo.y+1)/(slot==Slot::MainHand ? 8 : 2);
    Vec3i center{x+offset.x,y+offset.y,z+offset.z};
    if (slot==Slot::Arms) center.x=0;
    std::map<uint8_t,uint8_t> ids;
    Grid sculpt;
    for (auto [c,v]:cells) {
        auto pos=rotate(c);
        pos={center.x+pos.x-lo.x-(hi.x-lo.x+1)/2,
             center.y+pos.y-lo.y-grip,
             center.z+pos.z-lo.z-(hi.z-lo.z+1)/2};
        require(PieceVolume(slot).contains(pos),"Native VOX exceeds slot bounds.");
        auto& id=ids[v.material_id];
        if (!id) {
            require(ids.size()<=32,"VOX exceeds 32 piece colors.");
            auto m=palette[v.material_id];
            m.id=id=uint8_t(ids.size());
            if (id<=4) piece.material_lut[id-1]=m;
            else piece.material_lut.push_back(m);
        }
        sculpt[pos]={id,detail::jitterAt(pos),binding(slot,pos)};
    }
    auto stem=detail::path(file).stem().u8string();
    piece.asset_name.assign(stem.begin(),stem.end());
    if (piece.asset_name.empty() || piece.asset_name.size()>64) piece.asset_name="Imported equipment";
    piece.layers.front()=packed(sculpt,slot);
    piece.integrity.total_shell_voxels=uint32_t(sculpt.size());
    auto remaining=hero;
    if (Equipped(hero,slot)==1 && !Equip(remaining,slot,0)) throw std::runtime_error(LastError());
    require(remaining.equipmentStorage()+sculpt.size()<=kEquipmentBudget,"Outfit exceeds 300,000 equipment cells.");
    require(AvailableMaterials(remaining)>=int(piece.material_lut.size()),"Not enough free Hero materials.");
    return piece;
}

StudioProject StudioCore::ExtractSelection(const StudioProject& hero,Slot slot) {
    require(!hero.selection.empty(),"Select cells before extracting.");
    auto piece=pieceTemplate(hero,slot,2,0);
    auto body=bodyOnly(hero);
    auto paint=std::ranges::find(body.layers,VoxelLayerKind::VoxelPaint,&VoxelLayer::kind);
    Grid overrides;
    if (paint!=body.layers.end() && paint->visible) {
        for (auto& b:paint->bricks) for (int i=0;i<512;++i) if (b.voxels[i].material_id) {
            auto [x,y,z]=b.brick_coord;
            overrides[{8*x+i%8,8*y+i/8%8,8*z+i/64}]=b.voxels[i];
        }
        paint->visible=false;
    }
    auto cells=BuildLodPreview(body,LodTier::Lod0_2_5cm).cells;
    Grid sculpt,finish;
    std::map<uint8_t,uint8_t> ids;
    auto local=[&](PackedVoxel v,Vec3i c) {
        auto& id=ids[v.material_id];
        if (!id) {
            require(ids.size()<=32,"Selection exceeds 32 piece materials.");
            auto it=std::ranges::find(hero.material_lut,v.material_id,&VoxelMaterialDef::id);
            require(it!=hero.material_lut.end(),"Missing source material.");
            auto m=*it;
            m.id=id=uint8_t(ids.size());
            m.key="extracted_"+std::to_string(id);
            if (id<=4) piece.material_lut[id-1]=m;
            else piece.material_lut.push_back(m);
        }
        v.material_id=id;
        v.bone_id=binding(slot,c);
        return v;
    };
    for (auto c:hero.selection) {
        require(PieceVolume(slot).contains(c),"Selection outside slot bounds. Choose a different socket.");
        auto it=cells.find(c);
        if (it==cells.end()) throw std::runtime_error("No visible body or sculpt at "+std::to_string(c.x)+", "+
                                                     std::to_string(c.y)+", "+std::to_string(c.z));
        sculpt[c]=local(it->second,c);
        if (overrides.contains(c)) finish[c]=local(overrides.at(c),c);
    }
    piece.layers.front()=packed(sculpt,slot);
    piece.layers.back().bricks=packed(finish,slot).bricks;
    piece.integrity.total_shell_voxels=uint32_t(sculpt.size());
    piece.asset_name=std::string("Extracted ")+kSlots.at(size_t(slot)).label;
    return piece;
}

StudioProject StudioCore::EditEquipped(const StudioProject& hero,Slot slot) {
    auto def=kSlots.at(size_t(slot));
    auto it=std::ranges::find(hero.layers,std::string("Studio ")+def.label,&VoxelLayer::name);
    require(Equipped(hero,slot)==1 && it!=hero.layers.end() && it->kind==VoxelLayerKind::ModularOutfit &&
            !it->locked,"Missing or locked equipment.");
    if (it->source) {
        auto p=*it->source;
        require(PieceSlot(p)==slot && p.material_lut.size()==it->palette.size(),"Invalid layered equipment.");
        std::ranges::sort(p.material_lut,{},&VoxelMaterialDef::id);
        for (size_t i=0;i<it->palette.size();++i) {
            auto m=std::ranges::find(hero.material_lut,it->palette[i],&VoxelMaterialDef::id);
            require(m!=hero.material_lut.end(),"Missing source material.");
            auto id=p.material_lut[i].id;
            p.material_lut[i]=*m;
            p.material_lut[i].id=id;
            p.material_lut[i].key="piece_"+std::to_string(id);
        }
        return p;
    }
    auto p=pieceTemplate(hero,slot,it->fit[0],it->fit[1]);
    p.offsets=it->offsets;
    auto ids=it->palette;
    // Legacy pieces and Meridian layers have no local palette index.
    for (auto& b:it->bricks) for (auto v:b.voxels)
        if (v.material_id && std::ranges::find(ids,v.material_id)==ids.end()) ids.push_back(v.material_id);
    require(ids.size()<=32,"Too many piece materials.");
    std::array<uint8_t,256> local{};
    for (size_t i=0;i<ids.size();++i) {
        auto m=std::ranges::find(hero.material_lut,ids[i],&VoxelMaterialDef::id);
        require(m!=hero.material_lut.end(),"Missing equipment material.");
        auto copy=*m;
        copy.id=local[ids[i]]=uint8_t(i+1);
        copy.key="piece_"+std::to_string(i+1);
        if (i<p.material_lut.size()) p.material_lut[i]=copy;
        else p.material_lut.push_back(copy);
    }
    p.layers.front().bricks=it->bricks;
    Grid paint;
    for (auto& b:p.layers.front().bricks) for (int i=0;i<512;++i) {
        auto& v=b.voxels[i];
        if (!v.material_id) continue;
        auto [x,y,z]=b.brick_coord;
        Vec3i pos{8*x+i%8,8*y+i/8%8,8*z+i/64};
        if (auto found=it->piecePaint.find(pos);found!=it->piecePaint.end()) {
            auto source=found->second;
            paint[pos]={local[v.material_id],source.jitter,source.bone,source.flags};
            v.material_id=source.baseMaterial;
        }
        require(local[v.material_id],"Missing sculpt material.");
        v.material_id=local[v.material_id];
    }
    p.layers.back().bricks=packed(paint,slot).bricks;
    p.integrity.total_shell_voxels=0;
    for (auto& b:it->bricks) p.integrity.total_shell_voxels+=b.occupied_count;
    return p;
}

StudioProject StudioCore::CreateChest(const StudioProject& hero,int clearance,int width,bool blank) {
    return CreatePiece(hero,Slot::Chest,clearance,width,blank);
}

StudioProject StudioCore::CreatePiece(const StudioProject& hero,Slot slot,int clearance,int width,bool blank) {
    auto p=pieceTemplate(hero,slot,clearance,width);
    if (slot!=Slot::Chest) {
        auto cells=fitted(hero,slot,clearance,width,blank);
        require(!cells.empty() && cells.size()<=kEquipmentBudget,"No usable equipment surface.");
        p.layers={packed(cells,slot),{"Piece paint",VoxelLayerKind::VoxelPaint}};
        p.integrity.total_shell_voxels=uint32_t(cells.size());
        return p;
    }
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
    p.layers={packed(cells,slot),{"Chest paint",VoxelLayerKind::VoxelPaint}};
    p.integrity.total_shell_voxels=uint32_t(cells.size());
    return p;
}

bool StudioCore::MoveChest(StudioProject& piece,int delta,const StudioProject* alignTo) {
    return MovePiece(piece,{0,0,delta},0,false,alignTo);
}

bool StudioCore::MovePiece(StudioProject& piece,Vec3i delta,int side,bool reset,const StudioProject* alignTo) {
    try {
        auto slot=PieceSlot(piece);
        bool paired=slot==Slot::Arms || slot==Slot::Legs;
        require(side==0 || (paired && (side==-1 || side==1)),"Invalid equipment side.");
        auto bounded=[](int v){return v>=-20 && v<=20;};
        auto valid=[&](Vec3i v){return bounded(v.x) && bounded(v.y) && bounded(v.z);};
        require(valid(delta),"Move up to 20 cells per axis.");
        auto next=piece;
        SocketOffsets shifts{};
        for (int i=0;i<2;++i) {
            auto& offset=next.offsets[i];
            require(valid(offset),"Invalid socket offset.");
            if (side && side!=(i ? -1 : 1)) continue;
            shifts[i]=reset ? Vec3i{-offset.x,-offset.y,-offset.z} : delta;
            offset=reset ? Vec3i{} : Vec3i{offset.x+delta.x,offset.y+delta.y,offset.z+delta.z};
            require(valid(offset),"Socket offsets are limited to 20 cells per axis.");
        }
        if (alignTo) {
            next.sockets={anchor(*alignTo,slot)};
            if (slot==Slot::Arms) next.sockets.push_back(anchor(*alignTo,slot,true));
        }
        auto destination=[&](Vec3i c,uint8_t bone,bool mask=false) {
            auto d=shifts[paired && c.x<0];
            auto dst=translate({c.x+d.x,c.y+d.y,c.z+d.z},bone,slot,piece,next);
            if (paired) require((c.x<0)==(dst.x<0),"Move crosses the center.");
            require(PieceCell(slot,dst,mask ? binding(slot,dst) : bone),"Move crosses the center or slot boundary.");
            return dst;
        };
        auto moveMask=[&](std::set<Vec3i>& mask) {
            std::set<Vec3i> moved;
            for (auto c:mask) {
                require(moved.insert(destination(c,binding(slot,c),true)).second,"Mask collision.");
            }
            mask.swap(moved);
        };
        moveMask(next.selection);
        for (auto& layer:next.layers) {
            moveMask(layer.cuts);
            Grid moved;
            for (auto& b:layer.bricks) for (int i=0;i<512;++i) {
                auto v=b.voxels[i];
                if (!v.material_id) continue;
                auto [x,y,z]=b.brick_coord;
                auto pos=destination({8*x+i%8,8*y+i/8%8,8*z+i/64},v.bone_id);
                require(moved.emplace(pos,v).second,"Move would merge cells.");
            }
            layer.bricks=packed(moved,slot).bricks;
        }
        piece=std::move(next);
        return true;
    } catch (const std::exception& e) { last_error=e.what(); return false; }
}

bool StudioCore::FitChest(const StudioProject& hero,const StudioProject& piece,StudioProject& result,
                          bool ghost,int& clips,EquipmentFit* report,bool conflictsOnly) {
    try {
        auto cells=aligned(hero,piece);
        if (!fitCache || !fitCache->matches(hero)) fitCache=std::make_shared<FitCache>(hero);
        const auto& body=fitCache->body;
        const auto target=PieceSlot(piece);
        EquipmentFit fit;
        std::set<Vec3i> masked;
        // Walk back through the stack so a sculpt cut hides only lower gear.
        // Count every participating slot even when several occupy one cell.
        for (auto it=hero.layers.rbegin();it!=hero.layers.rend();++it) {
            if (!it->visible) continue;
            masked.insert(it->cuts.begin(),it->cuts.end());
            if (it->kind!=VoxelLayerKind::ModularOutfit) continue;
            auto slot=std::ranges::find_if(kSlots,[&](auto& def){return it->name==std::string("Studio ")+def.label;});
            if (slot==kSlots.end() || slot==kSlots.begin()+size_t(target)) continue;
            for (auto& brick:it->bricks) for (int i=0;i<512;++i) {
                if (!brick.voxels[i].material_id) continue;
                auto [x,y,z]=brick.brick_coord;
                Vec3i pos{8*x+i%8,8*y+i/8%8,8*z+i/64};
                auto found=cells.find(pos);
                if (found==cells.end() || masked.contains(pos)) continue;
                ++fit.bySlot[slot-kSlots.begin()];
                if (found->second.material_id!=EquipmentFit::overlap) ++fit.shared;
                found->second.material_id=EquipmentFit::overlap;
            }
        }
        clips=0;
        for (auto& [pos,v]:cells) if (body.blocks(pos)) {
            v.material_id=EquipmentFit::penetration;
            ++clips;
        }
        conflictsOnly=conflictsOnly && (fit.shared || clips);
        if (conflictsOnly) std::erase_if(cells,[](const auto& cell){
            return cell.second.material_id!=EquipmentFit::overlap && cell.second.material_id!=EquipmentFit::penetration;
        });
        auto layer=packed(cells,PieceSlot(piece));
        auto preview=piece;
        preview.layers.clear();
        preview.material_lut.push_back({EquipmentFit::bodyGuide,"ghost","Fit guide","mineral",{.32f,.48f,.65f},.8f,0,0,.68f});
        preview.material_lut.push_back({EquipmentFit::penetration,"clip","Penetration","emissive",{1,.015f,.03f},.5f,0,.8f});
        preview.material_lut.push_back({EquipmentFit::gearGuide,"gear","Worn gear","metal",{.15f,.66f,.59f},.65f,0,0,.32f});
        preview.material_lut.push_back({EquipmentFit::overlap,"shared","Shared cell","emissive",{1,.025f,.68f},.4f,0,.8f});
        if (!conflictsOnly && ghost) for (auto& source:hero.layers) {
            if (!source.visible || source.kind==VoxelLayerKind::VoxelPaint) continue;
            bool worn=source.kind==VoxelLayerKind::ModularOutfit;
            if (worn && source.name==std::string("Studio ")+kSlots[size_t(target)].label) continue;
            auto& guide=preview.layers.emplace_back(source);
            for (auto& b:guide.bricks) for (auto& v:b.voxels)
                if (v.material_id) v.material_id=worn ? EquipmentFit::gearGuide : EquipmentFit::bodyGuide;
        }
        if (report) *report=fit;
        preview.layers.push_back(std::move(layer));
        result=std::move(preview);
        return true;
    } catch (const std::exception& e) { last_error=e.what(); return false; }
}

bool StudioCore::AttachChest(StudioProject& hero,const StudioProject& piece) {
    try {
        auto next=hero;
        std::map<Vec3i,PiecePaint> source;
        auto cells=aligned(hero,piece,&source);
        require(!cells.empty(),"Sculpt a piece first.");
        BodyFit body(hero);
        for (auto& [pos,v]:cells)
            require(!body.blocks(pos),"Resolve the red clipping cells before equipping.");
        auto slot=PieceSlot(piece);
        auto def=kSlots.at(size_t(slot));
        // Preserve overlap priority even in outfits saved in a custom layer order.
        auto name=std::string("Studio ")+def.label;
        auto index=std::ranges::find(next.layers,name,&VoxelLayer::name)-next.layers.begin();
        if (!Equip(next,slot,0)) return false;
        require(next.equipmentStorage()+piece.bodyCells()<=kEquipmentBudget,"Equipment exceeds 300,000 cells.");
        require(std::ranges::find(next.layers,std::string("Studio ")+def.label,&VoxelLayer::name)==next.layers.end(),"Equipment layer conflict.");
        std::array<uint8_t,256> ids{};
        auto layer=packed(cells,slot,true);
        layer.piecePaint=std::move(source);
        if (piece.asset_name!=std::string("Forged ")+def.label || piece.layers.size()>2 || !piece.selection.empty() || piece.schema_version=="0.8.7" ||
            std::ranges::any_of(piece.layers,[](auto& l){return l.locked || !l.visible || !l.cuts.empty();}))
            layer.source=std::make_shared<StudioProject>(piece);
        layer.offsets=piece.offsets;
        layer.fit={piece.clearance,piece.widthAdjustment,piece.offsets[0].z};
        auto palette=piece.material_lut;
        // Reopening assigns local IDs in palette order. Keep the four fit roles first.
        std::ranges::sort(palette,{},&VoxelMaterialDef::id);
        require(AvailableMaterials(next)>=int(palette.size()),"Project full (255). Clean unused swatches or reduce the piece palette.");
        for (auto m:palette) {
            int n=255;
            while (n && std::ranges::find(next.material_lut,n,&VoxelMaterialDef::id)!=next.material_lut.end()) --n;
            require(n>3,"No free Hero material IDs.");
            ids[m.id]=uint8_t(n);
            m.id=uint8_t(n);
            m.key=detail::voxelKey(next,n);
            next.material_lut.push_back(m);
            layer.palette.push_back(m.id);
        }
        for (auto& b:layer.bricks) for (auto& v:b.voxels) if (v.material_id) {
            require(ids[v.material_id],"Unknown piece material.");
            v.material_id=ids[v.material_id];
        }
        for (auto& [pos,paint]:layer.piecePaint) {
            require(ids[paint.baseMaterial],"Unknown underlying sculpt material.");
            paint.baseMaterial=ids[paint.baseMaterial];
        }
        next.layers.insert(next.layers.begin()+index,std::move(layer));
        if (slot==Slot::Hair && std::ranges::find(next.sockets,def.socket,&NamedSocket::socket_id)==next.sockets.end())
            next.sockets.push_back(anchor(hero,slot));
        next.attached_modular_parts[def.socket]=CraftedId(slot);
        if (slot==Slot::Arms) next.attached_modular_parts["socket_shoulder_r"]=next.attached_modular_parts.at(def.socket);
        next.integrity.total_shell_voxels+=uint32_t(cells.size());
        hero=std::move(next);
        return true;
    } catch (const std::exception& e) { last_error=e.what(); return false; }
}
} // namespace wol::studio
