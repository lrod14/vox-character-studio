#include "model.hpp"

#include <algorithm>
#include <cmath>
#include <ranges>

namespace wol::studio {
namespace detail {

StudioProject baseProject(uint16_t height) {
    StudioProject project;
    project.height_voxels = height;
    project.layers = {{"Base Body", VoxelLayerKind::BaseBody},
                      {"Head & Face", VoxelLayerKind::HeadAndFace},
                      {"Hair & Appendages", VoxelLayerKind::HairAndAppendages},
                      {"Modular Outfits & Armor", VoxelLayerKind::ModularOutfit},
                      {"Custom Sculpt", VoxelLayerKind::CustomSculpt},
                      {"Voxel Paint", VoxelLayerKind::VoxelPaint}};
    project.sockets = {{"socket_head", 6, {0, 10, 0}}, {"socket_face", 6, {0, 4, 5}},
                       {"socket_chest", 4, {0, -2, 5}}, {"socket_shoulder_l", 8, {0, 2, 0}},
                       {"socket_shoulder_r", 12, {0, 2, 0}}, {"socket_back", 23, {0, 0, -5}},
                       {"socket_waist", 1, {0, 3, 0}}, {"socket_legs", 1},
                       {"socket_hand_main", 14, {0, -3, 1}}, {"socket_hand_off", 10, {0, -3, 1}}};
    for (auto& socket : project.sockets) {
        auto scale = [height](int v) { return int(std::round(v * height / 70.f)); };
        auto& p = socket.local_voxel_offset;
        p = {scale(p.x), scale(p.y), scale(p.z)};
    }
    return project;
}

std::array<bool,256> referencedMaterials(const StudioProject& p) {
    std::array<bool,256> used{};
    for (auto& layer:p.layers) {
        for (auto id:layer.palette) used[id]=true;
        for (auto& [pos,source]:layer.piecePaint) used[source.baseMaterial]=true;
        for (auto& b:layer.bricks) for (auto v:b.voxels) used[v.material_id]=true;
    }
    return used;
}

std::string voxelKey(const StudioProject& p,int id) {
    auto key="voxel_"+std::to_string(id);
    while (std::ranges::find(p.material_lut,key,&VoxelMaterialDef::key)!=p.material_lut.end()) key+="_";
    return key;
}

bool isVoxelMaterial(const VoxelMaterialDef& m) {
    auto key="voxel_"+std::to_string(m.id);
    return m.key.starts_with(key) && m.key.find_first_not_of('_',key.size())==std::string::npos;
}

void removePartLayer(StudioProject& p, std::vector<VoxelLayer>::iterator layer) {
    std::array<bool,256> orphan{};
    for (auto id:layer->palette) orphan[id]=true;
    for (auto& b:layer->bricks) {
        p.integrity.total_shell_voxels-=b.occupied_count;
        for (auto v:b.voxels) orphan[v.material_id]=true;
    }
    p.layers.erase(layer);
    auto used=referencedMaterials(p);
    std::erase_if(p.material_lut,[&](const auto& m) {
        return orphan[m.id] && !used[m.id] && isVoxelMaterial(m);
    });
}

uint8_t jitterAt(Vec3i p) {
    uint32_t h = p.x * 73856093u ^ p.y * 19349663u ^ p.z * 83492791u;
    return uint8_t((h ^ (h >> 16)) * 0x45d9f3bu >> 24);
}

uint8_t nearestBone(Vec3i p, int height) {
    float y = (p.y + .5f) * 70 / height;
    float x = std::abs(p.x + .5f) * 70 / height;
    int side = p.x < 0 ? 4 : 0;
    if (y >= 59) return 6;
    if (y > 55 && x < 5) return 5;
    if (x > 9 && y > 25) return uint8_t(side + (y > 43 ? 8 : y > 34 ? 9 : 10));
    if (y >= 52 && x > 4) return uint8_t(7 + side);
    if (y >= 32) return y >= 49 ? 4 : y >= 43 ? 3 : y >= 38 ? 2 : 1;
    return uint8_t(side + (y >= 18 ? 15 : y >= 4 ? 16 : p.z > 1 ? 18 : 17));
}

void packShell(StudioProject& project, const Grid& solid, bool jointCaps) {
    std::map<std::pair<uint8_t, Vec3i>, SparseBrick8x8x8> bricks;
    std::array<bool, 256> keep{};
    for (auto& m : project.material_lut)
        keep[m.id] = m.translucency > 0 || m.emissive > 0;

    for (auto& [p, v] : solid) {
        bool exposed = keep[v.material_id] || (v.flags & 1);
        // Keep the backing cell at diagonal stairs. Testing just the six
        // outward faces leaves corners connected only by an edge or point.
        for (int z = -1; z <= 1 && !exposed; ++z)
            for (int y = -1; y <= 1 && !exposed; ++y)
                for (int x = -1; x <= 1 && !exposed; ++x) {
                    auto it = solid.find({p.x+x,p.y+y,p.z+z});
                    exposed = it == solid.end() || (jointCaps && it->second.bone_id != v.bone_id);
                }
        if (!exposed) continue;
        require(++project.integrity.total_shell_voxels <= project.shellBudget(),
                project.isPiece() ? "Equipment exceeds its 300,000-cell limit." :
                project.grid==GridProfile::Hero ? "Hero shell exceeds 125,000 voxels." :
                "This model exceeds the 20,000 shell voxel limit.");
        // Signed right shift in C++20 rounds toward minus infinity.
        Vec3i coord{p.x >> 3, p.y >> 3, p.z >> 3};
        auto& b = bricks[{v.bone_id, coord}];
        b.brick_coord = coord;
        b.voxels[(p.x & 7) + 8 * (p.y & 7) + 64 * (p.z & 7)] = v;
        ++b.occupied_count;
    }
    require(!bricks.empty(), "The model has no visible voxels.");
    for (auto& [key, brick] : bricks)
        project.layers.front().bricks.push_back(std::move(brick));
}

} // namespace detail
namespace {

// Symmetric cross sections measured in the 70-cell rest pose. Each section
// interpolates center, width and depth independently to retain stepped joints.
struct Section { float y, x, z, rx, rz; };
struct Surface { uint8_t bone, material = 1; };

Surface mannequin(float x, float y, float z, float girth=1.f) {
    int side = x < 0 ? 4 : 0;
    x = std::abs(x);
    auto volume = [=](std::initializer_list<Section> profile,float radius=1.f) {
        auto a = profile.begin();
        if (y < a->y) return false;
        for (auto b = a + 1; b != profile.end(); a = b++) {
            if (y >= b->y) continue;
            float t = (y - a->y) / (b->y - a->y);
            float dx = (x - std::lerp(a->x, b->x, t)) / std::lerp(a->rx, b->rx, t);
            float dz = (z - std::lerp(a->z, b->z, t)) / std::lerp(a->rz, b->rz, t);
            return dx * dx + dz * dz <= radius*radius;
        }
        return false;
    };
    // Cranial vault, jaw, ears and a shallow sculpted face.
    if (volume({{59,0,2,1.7f,2}, {61,0,1,3.4f,4}, {64,0,0,4.1f,4.8f},
                {67,0,-.3f,4.25f,4.7f}, {69,0,-.5f,3.4f,3.8f}, {70,0,-.4f,1.8f,2.2f}}) ||
        (x < 1 && z > 3 && z < 5.8f && y >= 62 && y < 64) ||
        (x < 5 && x > 3 && std::abs(z) < 1 && y >= 62 && y < 65)) {
        if (y >= 64 && y < 65 && x > 1 && x < 3 && z >= 3) return {6, 3};
        if (y >= 61 && y < 62 && z >= 4 && x <= 1.5f) return {6, 2};
        return {6};
    }
    if (volume({{54,0,0,4,3.5f}, {57,0,0,2.6f,2.6f}, {61,0,0,3,3}}))
        return {5, uint8_t(y < 56 || y > 59 ? 2 : 1)};

    if (volume({{31,0,-.5f,4,3}, {34,0,-.6f,7.2f,4.9f}, {37,0,0,7,4.5f},
                {41,0,0,5.9f,4}, {45,0,0,6.7f,4.3f}, {49,0,0,8.5f,5.2f},
                {53,0,0,9,4.7f}, {55,0,0,7.9f,3.5f}, {57,0,0,3,2.6f}},girth)) {
        if (y >= 52 && x >= 5) return {uint8_t(7 + side)};
        uint8_t bone = y < 38 ? 1 : y < 43 ? 2 : y < 48 ? 3 : 4;
        // Recessed flexible seams edge the rigid chest and pelvis shells.
        if ((y >= 37 && y < 38) || (y >= 46 && y < 47)) return {bone, 2};
        if (x < 1 && y >= 49 && y < 53 && z > 4) return {bone, 2};
        return {bone};
    }

    auto arm = [side](int id, int material = 1) { return Surface{uint8_t(id + side), uint8_t(material)}; };
    if (volume({{42,12.6f,-.4f,2.2f,2.2f}, {46,11.6f,0,2.7f,3.1f},
                {49,10.5f,0,2.6f,3.1f}, {52,9.8f,0,3.3f,3.7f},
                {54,9,0,2.8f,3}, {55.6f,8,0,1.6f,1.7f}}))
        return arm(8, y < 44 ? 2 : 1);
    if (volume({{33,15,1,1.6f,1.9f}, {36,14.5f,.5f,1.9f,2.1f},
                {40,13.4f,0,2.6f,2.8f}, {43,12.5f,-.4f,2,2}}))
        return arm(9, y < 34 || y >= 42 ? 2 : 1);
    if (volume({{27,15.8f,2,1,1.5f}, {29,15.8f,1.5f,1.6f,2.3f},
                {32,15.6f,1.5f,1.8f,2.6f}, {34,15,1,1.5f,1.9f}}) ||
        (y > 29 && y < 32 && x >= 13 && x < 15 && z > 2 && z < 4)) return arm(10);

    if (volume({{17,5,0,2.6f,2.9f}, {20,4.9f,0,2.8f,3.1f}, {25,4.6f,0,3.5f,3.8f},
                {31,4.1f,-.4f,4.1f,4.6f}, {35,3.4f,-.4f,3.5f,4}}))
        return arm(15, y < 19 && z < 2 ? 2 : 1);
    if (volume({{3,6,0,2,2.2f}, {6,5.9f,-.4f,2,2.25f}, {12,5.4f,-.9f,2.85f,3.3f},
                {15,5.2f,-.6f,2.8f,3.1f}, {18,5,0,2.5f,2.9f}}))
        return arm(16, (y >= 17 && z < 2) || y < 4 ? 2 : 1);
    if (volume({{0,6.4f,2,2.9f,5.2f}, {2,6.3f,2,2.9f,5.1f},
                {3,6.2f,.8f,2.5f,3.5f}, {5,6,0,2,2.4f}}))
        return arm(z > 2 ? 18 : 17, y < 1 ? 2 : 1);
    return {0, 0};
}

} // namespace

int StudioCore::MaterialAt(StudioProject& p, Vec3i pos, bool unique) {
    last_error.clear();
    if (unique && !p.selected(pos)) { last_error="Outside selection."; return -1; }
    Vec3i coord{pos.x>>3,pos.y>>3,pos.z>>3};
    int cell=(pos.x&7)+8*(pos.y&7)+64*(pos.z&7);
    PackedVoxel* paint=nullptr;
    bool paintLocked=false;
    for (auto& layer : p.layers | std::views::reverse) if (layer.visible) {
        for (auto& b : layer.bricks) if (b.brick_coord==coord) {
            auto& base=b.voxels[cell];
            if (!base.material_id) continue;
            if (layer.kind==VoxelLayerKind::VoxelPaint) {
                if (!paint) {
                    paint=&base;
                    paintLocked=layer.locked;
                }
                continue;
            }
            auto& v=paint ? *paint : base;
            auto it=std::ranges::find(p.material_lut,v.material_id,&VoxelMaterialDef::id);
            if (it==p.material_lut.end()) break;
            if (!unique) return int(it-p.material_lut.begin());
            if (layer.source && !paint) {
                last_error="Edit the layered piece in Craft.";
                return -1;
            }
            if (layer.locked || paintLocked || ((v.flags|base.flags)&2)) {
                last_error="This voxel is locked.";
                return -1;
            }
            if (detail::isVoxelMaterial(*it)) {
                int references=0;
                for (auto& l:p.layers) for (auto& brick:l.bricks)
                    for (auto cellValue:brick.voxels) references+=cellValue.material_id==it->id;
                for (auto& l:p.layers) for (auto& [pos,source]:l.piecePaint)
                    references+=source.baseMaterial==it->id;
                if (references==1) return int(it-p.material_lut.begin());
            }
            std::array<bool,256> used{};
            for (auto& m:p.material_lut) used[m.id]=true;
            int id=p.isPiece() ? 32 : 255;
            int reserved=p.isPiece() ? 4 : p.grid==GridProfile::Hero ? 3 : 11;
            while (id>reserved && used[id]) --id;
            if (id<=reserved) {
                last_error="No free material IDs outside the built-in palette.";
                return -1;
            }
            if (!paint && p.grid==GridProfile::Hero && layer.kind==VoxelLayerKind::ModularOutfit &&
                layer.palette.empty()) {
                // Legacy gear has no explicit palette. Count the resulting distinct IDs.
                std::array<bool,256> colors{};
                for (auto& brick:layer.bricks) for (auto& cell:brick.voxels)
                    if (&cell!=&v && cell.material_id) colors[cell.material_id]=true;
                if (std::ranges::count(colors,true)>=32) {
                    last_error="This equipment piece already has 32 materials.";
                    return -1;
                }
            }
            if (!paint && !layer.palette.empty()) {
                if (layer.palette.size()>=32) {
                    last_error="This equipment piece already has 32 materials.";
                    return -1;
                }
                layer.palette.push_back(uint8_t(id));
            }
            auto copy=*it;
            copy.id=uint8_t(id);
            copy.key=detail::voxelKey(p,id);
            copy.display_name="Voxel "+std::to_string(id);
            p.material_lut.push_back(copy);
            v.material_id=copy.id;
            return int(p.material_lut.size()-1);
        }
        if (layer.cuts.contains(pos)) break;
    }
    last_error="No material here.";
    return -1;
}

HeadItem StudioCore::GetHeadItem(const StudioProject& p) {
    auto socket = std::ranges::find(p.sockets, "socket_head", &NamedSocket::socket_id);
    if (p.base_source != BaseAssetSource::ProceduralPlaceholder || p.height_voxels != 70 ||
        socket == p.sockets.end() || socket->parent_bone_id != 6)
        return HeadItem::Unsupported;
    auto r = socket->local_euler_deg;
    auto t = socket->local_voxel_offset;
    if (r.x || r.y || r.z || t.x < -32 || t.x > 32 || t.z < -32 || t.z > 32 || t.y < -32 || t.y > 32)
        return HeadItem::Unsupported;
    auto part = p.attached_modular_parts.find("socket_head");
    if (part == p.attached_modular_parts.end()) return HeadItem::None;
    if (part->second == "solar_crown") return HeadItem::Crown;
    if (part->second == "tide_circlet") return HeadItem::Circlet;
    return HeadItem::Unsupported;
}

bool StudioCore::SetHeadItem(StudioProject& project, HeadItem item) {
    last_error.clear();
    try {
        auto current = GetHeadItem(project);
        detail::require(current != HeadItem::Unsupported && item != HeadItem::Unsupported,
                        "Headwear requires the 70-voxel mannequin and an aligned head socket.");
        if (current == item) return true;
        // Edit a copy so a failed swap never strips the previous item.
        auto p = project;
        const std::array<VoxelMaterialDef,2> defaults{{
            {4,"headwear_gold","Sun gold","metal",{1.f,.62f,.16f},.32f,.65f},
            {5,"headwear_lagoon","Lagoon","mineral",{.04f,.76f,.92f},.24f,.15f,.18f}
        }};
        constexpr auto layerName = "Studio Headwear";
        auto layer = std::ranges::find(p.layers, layerName, &VoxelLayer::name);
        if (current != HeadItem::None) {
            detail::require(layer != p.layers.end() && layer->kind == VoxelLayerKind::ModularOutfit &&
                            !layer->locked, "Headwear layer missing or locked.");
            detail::removePartLayer(p,layer);
            std::array<bool,256> used{};
            for (auto& l : p.layers) for (auto& b : l.bricks)
                for (auto v : b.voxels) used[v.material_id] = true;
            std::erase_if(p.material_lut, [&](auto& m) {
                return !used[m.id] && (m==defaults[0] || m==defaults[1]);
            });
            p.attached_modular_parts.erase("socket_head");
        }
        if (item != HeadItem::None) {
            detail::require(std::ranges::find(p.layers, layerName, &VoxelLayer::name) == p.layers.end(),
                            "Studio Headwear layer already in use.");
            for (auto& m:defaults) {
                auto it=std::ranges::find(p.material_lut,m.id,&VoxelMaterialDef::id);
                if (it==p.material_lut.end()) p.material_lut.push_back(m);
                else detail::require(it->key==m.key,"Headwear palette already in use.");
            }
            auto& socket = *std::ranges::find(p.sockets, "socket_head", &NamedSocket::socket_id);
            auto offset = socket.local_voxel_offset;
            // Head rest pivot is (0,60,0) in the 70-cell rig. Build the band below the socket.
            detail::Grid solid;
            bool crown = item == HeadItem::Crown;
            for (int z = -6; z < 6; ++z) for (int x = -6; x < 6; ++x) {
                int a = std::abs(2*x+1), b = std::abs(2*z+1);
                int radius = a*a + b*b;
                if (radius < 74 || radius > 106) continue;
                bool tip = a == 1 || b == 1 || (a == 7 && b == 7);
                int top = crown ? (tip ? 3 : (a == 3 || b == 3) ? 1 : 0) : -3;
                for (int y = -4; y <= top; ++y) {
                    Vec3i pos{x+offset.x,60+offset.y+y,z+offset.z};
                    bool jewel = (a == 1 && z > 0 && y >= -3 && y <= -1) || (tip && y == top);
                    uint8_t material = (crown ? jewel || y == -3 : !jewel) ? 5 : 4;
                    solid[pos] = {material, detail::jitterAt(pos), socket.parent_bone_id};
                }
            }
            StudioProject kit;
            kit.material_lut=p.material_lut;
            kit.layers.push_back({layerName,VoxelLayerKind::ModularOutfit});
            kit.integrity.total_shell_voxels = p.integrity.total_shell_voxels;
            detail::packShell(kit,solid,false);
            p.integrity.total_shell_voxels = kit.integrity.total_shell_voxels;
            p.layers.push_back(std::move(kit.layers.front()));
            p.attached_modular_parts["socket_head"] = crown ? "solar_crown" : "tide_circlet";
        }
        project = std::move(p);
        return true;
    } catch (const std::exception& e) {
        last_error = e.what();
        return false;
    }
}

static StudioProject mannequinBase(uint16_t height) {
    auto project = detail::baseProject(height);
    project.asset_name = "Studio Mannequin";
    project.material_lut = {
        {1, "clay", "Porcelain", "clay", {.83f,.85f,.87f}},
        {2, "joint", "Slate", "clay", {.47f,.53f,.60f}},
        {3, "inset", "Graphite", "clay", {.21f,.28f,.35f}}};
    return project;
}

void HeroBase::Validate() const {
    detail::require(name.size()<=64 && name.find_first_not_of(' ')!=std::string::npos &&
                    std::ranges::none_of(name,[](unsigned char c){return c<32 || c==127;}),
                    "Enter a base name of 1 to 64 bytes.");
    detail::require(chest>=85 && chest<=110 && waist>=75 && waist<=120 &&
                    hips>=85 && hips<=115,"Proportions outside Hero range.");
}

StudioProject StudioCore::CreateHeroProject(const HeroBase& base) {
    base.Validate();
    auto project=mannequinBase(kHeroHeight);
    project.grid=GridProfile::Hero;
    project.schema_version="0.7.0";
    project.asset_name=base.name;
    project.integrity.grid=project.grid;
    // Sample the analytic profiles at native resolution with a blank border.
    constexpr float step=70.f/kHeroHeight;
    constexpr int width=2*(int(19/step)+2), depth=2*(int(8/step)+2);
    constexpr int plane=width*depth;
    std::vector<Surface> volume(plane*(kHeroHeight+2),Surface{0,0});
    // Blend torso radii between landmarks without moving joint centerlines.
    for (int y=0;y<kHeroHeight;++y) {
        float h=(y+.5f)*step;
        auto blend=[h](float a,float b,float start,float end) {
            return std::lerp(a,b,std::clamp((h-start)/(end-start),0.f,1.f))/100.f;
        };
        float girth=h<35 ? blend(100,base.hips,31,35) :
                    h<41 ? blend(base.hips,base.waist,35,41) :
                    h<49 ? blend(base.waist,base.chest,41,49) :
                           blend(base.chest,100,52,57);
        for (int z=1;z<depth-1;++z)
            for (int x=1;x<width-1;++x)
                volume[(y+1)*plane+z*width+x]=mannequin(
                    (x-width/2+.5f)*step,h,(z-depth/2+.5f)*step,girth);
    }

    // Keep the six exposed faces of each rigid segment, including both
    // sides of joint caps. Diagonal steps need occasional interior backing.
    constexpr int neighbors[]={1,-1,width,-width,plane,-plane};
    std::vector<int> parent(volume.size());
    auto root=[&](int i) {
        while (parent[i]!=i) {
            parent[i]=parent[parent[i]];
            i=parent[i];
        }
        return i;
    };
    auto retain=[&](int i) {
        if (parent[i]) return;
        parent[i]=i;
        for (int d:neighbors)
            if (parent[i+d] && volume[i+d].bone==volume[i].bone)
                parent[root(i+d)]=root(i);
    };
    for (int i=plane;i<plane*(kHeroHeight+1);++i) {
        auto s=volume[i];
        if (!s.material) continue;
        for (int d:neighbors) if (volume[i+d].bone!=s.bone) {
            retain(i);
            break;
        }
    }
    // Back only stairs that join separate face-connected patches. Work
    // in mirrored pairs so the choice of backing cells stays symmetric.
    for (int i=plane;i<plane*(kHeroHeight+1);++i) {
        if (!volume[i].material || parent[i] || i%width>=width/2) continue;
        int first=0;
        for (int d:neighbors) {
            if (!parent[i+d] || volume[i+d].bone!=volume[i].bone) continue;
            int component=root(i+d);
            if (first && first!=component) {
                retain(i);
                retain(i+width-1-2*(i%width));
                break;
            }
            first=component;
        }
    }
    std::map<std::pair<uint8_t,Vec3i>,SparseBrick8x8x8> bricks;
    for (int i=plane;i<plane*(kHeroHeight+1);++i) {
        if (!parent[i]) continue;
        auto s=volume[i];
        Vec3i p{i%width-width/2,i/plane-1,i%plane/width-depth/2};
        Vec3i c{p.x>>3,p.y>>3,p.z>>3};
        auto& b=bricks[{s.bone,c}];
        b.brick_coord=c;
        b.voxels[(p.x&7)+8*(p.y&7)+64*(p.z&7)]={s.material,detail::jitterAt(p),s.bone};
        ++b.occupied_count;
        detail::require(++project.integrity.total_shell_voxels<=kHeroBudget,"Hero shell exceeds 125,000 voxels.");
    }
    for (auto& [key,b]:bricks) project.layers.front().bricks.push_back(std::move(b));
    return project;
}

StudioProject StudioCore::CreateDefaultPlaceholderProject(uint16_t height) {
    detail::require(height >= 32 && height <= 96, "Height must be between 32 and 96 voxels.");
    auto project=mannequinBase(height);
    detail::Grid solid;
    float step = 70.f / height;
    for (int y = 0; y < height; ++y)
        for (int z = -int(8/step)-1; z <= 8/step; ++z)
            for (int x = -int(19/step)-1; x <= 19/step; ++x) {
                auto s = mannequin((x+.5f)*step, (y+.5f)*step, (z+.5f)*step);
                Vec3i p{x, y, z};
                if (s.material) solid[p] = {s.material, detail::jitterAt(p), s.bone};
            }
    detail::packShell(project, solid, true);
    return project;
}

} // namespace wol::studio
