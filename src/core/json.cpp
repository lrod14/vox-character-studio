#include "model.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <climits>
#include <fstream>
#include <string_view>
#include <set>

namespace wol::studio {
namespace {
using Json = nlohmann::json;
using detail::require;
constexpr std::array sources{"procedural_placeholder", "imported_vox", "loaded_project"};
constexpr std::array kinds{"base_body", "head_and_face", "hair_and_appendages",
                           "modular_outfit", "custom_sculpt", "voxel_paint"};
const Json coordinates = {{"handedness","right_handed"}, {"up_axis","+Y"}, {"front_facing_axis","+Z"}};

int number(const Json& v, int lo, int hi) {
    require(v.is_number_integer() && (!v.is_number_unsigned() || v.get<uint64_t>()<=INT_MAX) && v >= lo && v <= hi, "Invalid project integer.");
    return v.get<int>();
}
int indexOf(const auto& names, const Json& key) {
    auto it = std::find(names.begin(), names.end(), key.get<std::string>());
    require(it != names.end(), "Unrecognized project type.");
    return int(it - names.begin());
}

bool equipmentVersion(const StudioProject& p) {
    return p.schema_version=="0.8.0" || p.schema_version=="0.8.3" || p.schema_version=="0.8.7" || p.schema_version=="0.8.9";
}

void validateMetadata(const StudioProject& p) {
    bool hero=p.grid==GridProfile::Hero;
    require(hero ? (p.schema_version=="0.7.0" || equipmentVersion(p)) : p.schema_version=="0.5.0", "Unsupported studio project version.");
    require(!p.asset_name.empty() && p.asset_name.size() <= 64, "Invalid asset name.");
    require(p.asset_category == "full_character" || p.asset_category == "parent_preset" ||
            p.asset_category == "modular_part", "Invalid asset category.");
    if (hero) require(p.height_voxels==kHeroHeight,"Expected a 317-cell Hero grid.");
    else require(p.height_voxels >= 32 && p.height_voxels <= 96,
            "Studio projects require 32 to 96 voxels in height. Import with Normalize to 70 to save this model.");
}

} // namespace

std::vector<VoxelMaterialDef> LoadMaterialPresets(const std::string& path) {
    std::ifstream file(detail::path(path));
    require(bool(file),"Bundled palette unavailable.");
    auto data=Json::parse(file);
    auto& entries=data.at("materials");
    require(data.at("version")=="0.5.0" && entries.is_array() && !entries.empty() &&
            entries.size()<=255,"Invalid palette format.");
    std::vector<VoxelMaterialDef> result;
    std::set<std::string> keys;
    for (auto& entry:entries) {
        auto hex=entry.at("albedo").get<std::string>();
        require(hex.size()==7 && hex.front()=='#' &&
                hex.find_first_not_of("0123456789abcdefABCDEF",1)==std::string::npos,"Invalid preset color.");
        VoxelMaterialDef m{0,entry.at("id"),entry.at("name"),entry.at("category")};
        require(!m.key.empty() && !m.category.empty() && keys.insert(m.key).second,"Invalid preset ID or category.");
        for (int i=0;i<3;++i) m.albedo_rgb[i]=std::stoi(hex.substr(1+i*2,2),nullptr,16)/255.f;
        auto channel=[&](const char* name) {
            require(entry.at(name).is_number(),"Invalid preset property.");
            return entry.at(name).get<float>();
        };
        m.roughness=channel("roughness");
        m.metallic=channel("metallic");
        m.emissive=channel("emissive");
        m.translucency=channel("translucency");
        detail::validateSwatchName(m);
        detail::validateMaterial(m);
        result.push_back(std::move(m));
    }
    return result;
}

void detail::validateSwatchName(const VoxelMaterialDef& m) {
    require(m.display_name.size()<=128 && m.display_name.find_first_not_of(' ')!=std::string::npos &&
            std::ranges::none_of(m.display_name,[](unsigned char c){ return c<32 || c==127; }),
            "Enter a material name (up to 128 bytes).");
}

void detail::validateMaterial(const VoxelMaterialDef& m) {
    auto unit=[](float v){ return v>=0.f && v<=1.f; };
    require(std::ranges::all_of(m.albedo_rgb,unit) && unit(m.roughness) && unit(m.metallic) &&
            unit(m.translucency) && unit(m.color_jitter) && m.emissive>=0.f && m.emissive<=4.f,
            "Material properties must be between 0 and 1, except emission (0 to 4).");
}

namespace {
using detail::validateMaterial;
// Older files bake the same depth into both halves and have no XY metadata.
bool needsOffsets(const SocketOffsets& offsets) {
    return offsets[0]!=offsets[1] || offsets[0].x || offsets[0].y;
}

void writeOffsets(Json& data,const SocketOffsets& offsets) {
    if (!needsOffsets(offsets)) return;
    for (auto c:offsets) data["socket_offsets"].push_back({c.x,c.y,c.z});
}

SocketOffsets readOffsets(const Json& data,int depth,bool paired) {
    SocketOffsets result{Vec3i{0,0,depth},Vec3i{0,0,depth}};
    if (!data.contains("socket_offsets")) return result;
    auto& values=data.at("socket_offsets");
    require(values.is_array() && values.size()==2,"Expected two socket offsets.");
    for (int i=0;i<2;++i) {
        auto& c=values[i];
        require(c.is_array() && c.size()==3,"Expected XYZ socket offset.");
        result[i]={number(c[0],-20,20),number(c[1],-20,20),number(c[2],-20,20)};
    }
    require(result[0].z==depth && (paired || result[0]==result[1]),"Inconsistent socket offsets.");
    return result;
}

Json encode(const StudioProject& p) {
    validateMetadata(p);
    Json result = {{"schema_version",p.schema_version}, {"asset_name",p.asset_name},
        {"asset_category",p.asset_category}, {"coordinate_system",coordinates},
        {"meters_per_voxel",p.grid==GridProfile::Hero ? .005678 : .025},
        {"voxel_scale_cm",p.grid==GridProfile::Hero ? .5678 : 2.5}, {"voxel_budget_max",p.bodyBudget()},
        {"base_source",sources.at(size_t(p.base_source))}, {"height_voxels",p.height_voxels},
        {"allow_floating_voxels",p.allow_floating_voxels}, {"modular_attachments",p.attached_modular_parts},
        {"layers",Json::array()}, {"materials",Json::array()}, {"sockets",Json::array()}};
    if (p.grid==GridProfile::Hero) result["grid_profile"]="hero";
    if (p.isPiece() || p.equipmentCells() || equipmentVersion(p)) {
        result["schema_version"]=p.isPiece() ? "0.8.0" : "0.8.3";
        result["equipment_budget_max"]=kEquipmentBudget;
    }
    bool placed=(p.isPiece() && needsOffsets(p.offsets)) ||
        std::ranges::any_of(p.layers,[](auto& l){return needsOffsets(l.offsets);});
    if (p.grid==GridProfile::Hero && (placed || p.schema_version=="0.8.7" || !p.selection.empty() ||
        std::ranges::count(p.layers,VoxelLayerKind::CustomSculpt,&VoxelLayer::kind)>1 ||
        std::ranges::any_of(p.layers,[](auto& l){return bool(l.source);}))) {
        result["schema_version"]=placed ? "0.8.9" : "0.8.7";
        result["equipment_budget_max"]=kEquipmentBudget;
        result["active_sculpt"]=p.activeSculpt;
        result["selection"]=Json::array();
        for (auto c:p.selection) result["selection"].push_back({c.x,c.y,c.z});
    }
    if (p.isPiece()) result[!p.sockets.empty() && p.sockets.front().socket_id=="socket_chest" ? "chest_fit" : "piece_fit"]={p.clearance,p.widthAdjustment,p.offsets[0].z};
    if (p.isPiece()) writeOffsets(result,p.offsets);
    if (p.imported_source_path) result["imported_source_path"] = *p.imported_source_path;
    for (auto& m : p.material_lut) {
        validateMaterial(m);
        result["materials"].push_back({{"id",m.id}, {"key",m.key}, {"name",m.display_name},
            {"category",m.category}, {"albedo",m.albedo_rgb}, {"roughness",m.roughness},
            {"metallic",m.metallic}, {"emissive",m.emissive}, {"translucency",m.translucency},
            {"color_jitter",m.color_jitter}});
    }
    for (auto& s : p.sockets) {
        auto t = s.local_voxel_offset;
        auto r = s.local_euler_deg;
        result["sockets"].push_back({{"id",s.socket_id}, {"bone",s.parent_bone_id},
                                      {"offset",{t.x,t.y,t.z}}, {"rotation",{r.x,r.y,r.z}}});
    }
    size_t count = 0, overrides = 0, equipment=0;
    for (auto& l : p.layers) {
        Json layer = {{"name",l.name}, {"kind",kinds.at(size_t(l.kind))}, {"locked",l.locked},
                      {"visible",l.visible}, {"delta_blob_path",nullptr}, {"bricks",Json::array()}};
        if (l.source) {
            require(!p.isPiece() && l.source->isPiece(),"Invalid nested draft.");
            layer["piece_source"]=encode(*l.source);
        }
        if (!l.palette.empty()) {
            layer["piece_palette"]=l.palette;
            layer["piece_fit"]=l.fit;
            writeOffsets(layer,l.offsets);
        }
        size_t painted=0;
        for (auto c : l.cuts) layer["cuts"].push_back({c.x,c.y,c.z});
        for (auto& b : l.bricks) {
            auto c = b.brick_coord;
            auto cells = Json::array();
            for (int i = 0; i < 512; ++i) {
                auto v = b.voxels[i];
                if (!v.material_id) continue;
                bool gear=p.grid==GridProfile::Hero && l.kind==VoxelLayerKind::ModularOutfit;
                auto& budget=l.kind==VoxelLayerKind::VoxelPaint ? overrides : gear ? equipment : count;
                require(++budget <= (gear ? kEquipmentBudget : p.shellBudget()), "Voxel budget exceeded.");
                Json cell={i,v.material_id,v.color_jitter,v.bone_id,v.flags};
                if (!l.piecePaint.empty()) {
                    auto it=l.piecePaint.find({8*c.x+i%8,8*c.y+i/8%8,8*c.z+i/64});
                    if (it!=l.piecePaint.end()) {
                        auto source=it->second;
                        for (auto value:{source.baseMaterial,source.jitter,source.bone,source.flags})
                            cell.push_back(value);
                        ++painted;
                    }
                }
                cells.push_back(std::move(cell));
            }
            layer["bricks"].push_back({{"coord",{c.x,c.y,c.z}}, {"cells",std::move(cells)}});
        }
        require(painted==l.piecePaint.size(),"Equipment paint lacks a supporting cell.");
        result["layers"].push_back(std::move(layer));
    }
    require(count > 0, "Cannot save an empty project.");
    return result;
}

StudioProject decode(const Json& data,bool nested=false) {
    StudioProject p;
    data.at("schema_version").get_to(p.schema_version);
    require(data.at("coordinate_system")==coordinates,"Incompatible coordinates.");
    if (p.schema_version=="0.7.0" || equipmentVersion(p)) {
        if (equipmentVersion(p)) {
            auto& cap=data.at("equipment_budget_max");
            require(cap==125000 || cap==kEquipmentBudget,"Invalid equipment budget.");
        }
        p.integrity.grid=p.grid=GridProfile::Hero;
        require(data.at("grid_profile")=="hero" && data.at("meters_per_voxel")==.005678 &&
                data.at("voxel_scale_cm")==.5678 && data.at("voxel_budget_max")==kHeroBudget,
                "Incompatible Hero grid settings.");
    } else {
        require(!data.contains("grid_profile") && data.at("voxel_scale_cm")==2.5 &&
                (!data.contains("meters_per_voxel") || data.at("meters_per_voxel")==.025) &&
                (!data.contains("voxel_budget_max") || data.at("voxel_budget_max")==kMaxCharacterShellVoxels),
                "Incompatible Classic grid settings.");
    }
    data.at("asset_name").get_to(p.asset_name);
    data.at("asset_category").get_to(p.asset_category);
    p.height_voxels = uint16_t(number(data.at("height_voxels"), 32, kHeroHeight));
    validateMetadata(p);
    if (p.isPiece() && (data.contains("piece_fit") || data.contains("chest_fit"))) {
        auto& fit=data.at(data.contains("piece_fit") ? "piece_fit" : "chest_fit");
        require(fit.is_array() && fit.size()==3,"Invalid piece fit.");
        p.clearance=number(fit.at(0),0,8);
        p.widthAdjustment=number(fit.at(1),-8,8);
        p.offsets.fill({0,0,number(fit.at(2),-20,20)});
    }
    p.base_source = BaseAssetSource(indexOf(sources, data.at("base_source")));
    if (data.contains("imported_source_path") && !data.at("imported_source_path").is_null())
        p.imported_source_path = data.at("imported_source_path").get<std::string>();
    p.allow_floating_voxels = data.value("allow_floating_voxels", false);
    p.integrity.allow_floating_voxels = p.allow_floating_voxels;
    if (data.contains("modular_attachments")) data.at("modular_attachments").get_to(p.attached_modular_parts);

    require(data.at("materials").is_array() && data.at("sockets").is_array() &&
            data.at("layers").is_array(),"Expected inline project arrays.");
    // Early 0.8 files declared 125k for equipment. Honor their declared limit on read.
    const auto gearLimit=equipmentVersion(p) ? data.at("equipment_budget_max").get<uint32_t>() : 0u;
    const auto projectLimit=p.isPiece() && gearLimit ? gearLimit : p.bodyBudget()+gearLimit;
    if (data.contains("rig_integrity")) {
        const auto& rig=data.at("rig_integrity");
        require(rig.is_object(),"Invalid optional rig summary.");
        for (auto field:{"total_shell_voxels","joint_bridge_count","orphan_voxel_count","valid_joints"})
            if (rig.contains(field)) number(rig.at(field),0,std::string_view(field)=="valid_joints" ? 24 : projectLimit);
    }
    std::set<int> ids;
    for (auto& m : data.at("materials")) {
        int id = number(m.at("id"),1,p.isPiece() ? 32 : 255);
        require(ids.insert(id).second, "Duplicate material.");
        require(m.at("albedo").is_array() && m.at("albedo").size()==3,"Invalid RGB triple.");
        p.material_lut.push_back({uint8_t(id), m.at("key"), m.at("name"), m.at("category"),
            m.at("albedo").get<std::array<float,3>>(), m.at("roughness"), m.at("metallic"),
            m.at("emissive"), m.at("translucency"), m.at("color_jitter")});
        validateMaterial(p.material_lut.back());
    }
    require(!ids.empty(),"Empty material table.");
    if (p.isPiece()) for (int id=1;id<=4;++id) require(ids.contains(id),"Missing fit material.");
    std::set<std::string> socketIds;
    for (auto& s : data.at("sockets")) {
        auto& t = s.at("offset");
        auto& r = s.at("rotation");
        auto id=s.at("id").get<std::string>();
        require(!id.empty() && socketIds.insert(id).second && t.is_array() && t.size()==3 &&
                r.is_array() && r.size()==3,"Invalid socket ID or transform.");
        auto offset=[](const Json& v){return number(v,-8000000,8000007);};
        Vec3f rotation{r.at(0),r.at(1),r.at(2)};
        require(std::isfinite(rotation.x) && std::isfinite(rotation.y) && std::isfinite(rotation.z),
                "Invalid socket rotation.");
        p.sockets.push_back({id, uint8_t(number(s.at("bone"),0,23)),
            {offset(t.at(0)),offset(t.at(1)),offset(t.at(2))},rotation});
    }
    if (data.contains("socket_offsets")) {
        require(p.schema_version=="0.8.9" && p.isPiece() && (data.contains("piece_fit") != data.contains("chest_fit")),"Missing or ambiguous socket fit.");
        auto slot=StudioCore::PieceSlot(p);
        p.offsets=readOffsets(data,p.offsets[0].z,slot==Slot::Arms || slot==Slot::Legs);
    }
    bool layered=p.schema_version=="0.8.7" || p.schema_version=="0.8.9";
    if (layered) {
        p.activeSculpt=number(data.at("active_sculpt"),0,63);
        auto& selection=data.at("selection");
        require(selection.is_array() && selection.size()<=p.shellBudget(),"Invalid selection size.");
        for (auto& c:selection) {
            auto coord=[](auto& v){return number(v,-8000000,8000007);};
            require(c.is_array() && c.size()==3 &&
                    p.selection.insert({coord(c[0]),coord(c[1]),coord(c[2])}).second,"Invalid selection cell.");
        }
    }
    uint32_t overrides=0, body=0, equipment=0;
    for (auto& l : data.at("layers")) {
        VoxelLayer layer{l.at("name"), VoxelLayerKind(indexOf(kinds, l.at("kind"))),
                         l.at("visible"), l.at("locked")};
        require(!l.contains("delta_blob_path") || l.at("delta_blob_path").is_null(),
                "External layer blobs are not supported in this build.");
        require(l.contains("piece_palette")==l.contains("piece_fit"),"Equipment needs both palette and fit metadata.");
        require(!l.contains("socket_offsets") || (p.schema_version=="0.8.9" && !p.isPiece() && l.contains("piece_fit")),"Missing worn socket fit.");
        if (l.contains("piece_palette")) {
            auto& palette=l.at("piece_palette");
            auto& fit=l.at("piece_fit");
            require(gearLimit && layer.kind==VoxelLayerKind::ModularOutfit && palette.is_array() &&
                    palette.size()>=4 && palette.size()<=32 && fit.is_array() && fit.size()==3,"Invalid equipment metadata.");
            layer.fit={number(fit[0],0,8),number(fit[1],-8,8),number(fit[2],-20,20)};
            layer.offsets=readOffsets(l,layer.fit[2],layer.name=="Studio Arms" || layer.name=="Studio Legs");
            for (auto& entry:palette) {
                auto id=uint8_t(number(entry,1,255));
                require(std::ranges::find(p.material_lut,id,&VoxelMaterialDef::id)!=p.material_lut.end() &&
                        std::ranges::find(layer.palette,id)==layer.palette.end(),"Invalid equipment palette.");
                layer.palette.push_back(id);
            }
        }
        if (l.contains("piece_source")) {
            require(layered && !nested && !p.isPiece() && !layer.palette.empty(),"Invalid nested piece.");
            auto draft=decode(l.at("piece_source"),true);
            auto slot=StudioCore::PieceSlot(draft);
            require(layer.name==std::string("Studio ")+kSlots.at(size_t(slot)).label &&
                    layer.palette.size()==draft.material_lut.size(),"Mismatched piece source.");
            layer.source=std::make_shared<StudioProject>(std::move(draft));
        }
        std::set<Vec3i> seen;
        if (l.contains("cuts")) {
            auto& cuts = l.at("cuts");
            require(layer.kind == VoxelLayerKind::CustomSculpt && cuts.is_array() &&
                    cuts.size() <= p.shellBudget(), "Invalid sculpt mask.");
            for (auto& c : cuts) {
                auto coord = [](auto& v) { return number(v,-8000000,8000007); };
                require(c.is_array() && c.size()==3 &&
                        layer.cuts.insert({coord(c.at(0)),coord(c.at(1)),coord(c.at(2))}).second,
                        "Invalid sculpt cut.");
            }
        }
        require(l.at("bricks").is_array(),"Expected layer bricks.");
        for (auto& b : l.at("bricks")) {
            auto& c = b.at("coord");
            require(c.is_array() && c.size()==3 && b.at("cells").is_array() &&
                    b.at("cells").size()<=512,"Invalid brick.");
            SparseBrick8x8x8 brick;
            auto coord = [](auto& v) { return number(v, -1000000, 1000000); };
            brick.brick_coord = {coord(c.at(0)), coord(c.at(1)), coord(c.at(2))};
            for (auto& entry : b.at("cells")) {
                require(entry.is_array() && (entry.size()==5 ||
                        (entry.size()==9 && (layered || p.schema_version=="0.8.3") && !p.isPiece() && !layer.palette.empty())),
                        "Invalid packed cell.");
                int i = number(entry.at(0),0,511);
                int material = number(entry.at(1),1,255);
                require(ids.contains(material), "Unknown voxel material.");
                require(layer.palette.empty() || std::ranges::find(layer.palette,material)!=layer.palette.end(),
                        "Voxel outside equipment palette.");
                auto a = brick.brick_coord;
                require(seen.insert({8*a.x+i%8,8*a.y+i/8%8,8*a.z+i/64}).second, "Duplicate voxel in layer.");
                bool gear=equipmentVersion(p) && layer.kind==VoxelLayerKind::ModularOutfit;
                auto& count=layer.kind==VoxelLayerKind::VoxelPaint ? overrides : gear ? equipment : body;
                require(++count <= (gear || (p.isPiece() && gearLimit) ? gearLimit : p.bodyBudget()), "Voxel budget exceeded.");
                brick.voxels[i] = {uint8_t(material), uint8_t(number(entry.at(2),0,255)),
                    uint8_t(number(entry.at(3),0,23)), uint8_t(number(entry.at(4),0,255))};
                if (entry.size()==9) {
                    auto base=uint8_t(number(entry[5],1,255));
                    auto bone=uint8_t(number(entry[7],0,23));
                    require(std::ranges::find(layer.palette,base)!=layer.palette.end() &&
                            bone==brick.voxels[i].bone_id,"Invalid equipment paint source.");
                    layer.piecePaint.emplace(Vec3i{8*a.x+i%8,8*a.y+i/8%8,8*a.z+i/64},
                        PiecePaint{base,uint8_t(number(entry[6],0,255)),bone,uint8_t(number(entry[8],0,255))});
                }
                ++brick.occupied_count;
            }
            require(brick.occupied_count != 0, "Empty voxel brick.");
            layer.bricks.push_back(std::move(brick));
        }
        if (layer.source) detail::validatePieceSource(p,layer);
        p.layers.push_back(std::move(layer));
    }
    if (layered) {
        auto n=std::ranges::count(p.layers,VoxelLayerKind::CustomSculpt,&VoxelLayer::kind);
        require(n<=64 && p.sculptIndex()<p.layers.size(),"Invalid active sculpt layer.");
        if (p.isPiece()) require(p.layers.size()==n+1 && p.layers.back().kind==VoxelLayerKind::VoxelPaint,
                                 "Expected sculpt layers and a paint overlay.");
    }
    p.integrity.total_shell_voxels=body+equipment;
    require(!gearLimit || p.equipmentStorage()<=gearLimit,"Equipment source budget exceeded.");
    require(body > 0, "This project has no embedded voxel data.");
    return p;
}
void writeJson(const Json& json,const std::string& name,bool hero) {
    auto dest = detail::path(name);
    // Claim a private sibling directory atomically. A previous interrupted
    // save (including the original .tmp file) remains available for recovery.
    std::filesystem::path stage;
    for (unsigned i=0;;++i) {
        stage=dest;
        stage+=".save-"+std::to_string(i)+".tmp";
        std::error_code ec;
        if (std::filesystem::create_directory(stage,ec)) break;
        if (ec && ec!=std::errc::file_exists) throw std::filesystem::filesystem_error("Cannot stage save",stage,ec);
    }
    auto temp=stage/"project.json";
    std::error_code cleanup;
    try {
        std::ofstream stream(temp, std::ios::binary);
        stream.exceptions(std::ios::badbit | std::ios::failbit);
        // Keep large projects readable, falling back to compact JSON near the reload limit.
        auto text=json.dump(hero ? 1 : 2);
        if (text.size()>=32*1024*1024 && hero) text=json.dump();
        stream << text << '\n';
        stream.close();
        require(std::filesystem::file_size(temp)<=64*1024*1024,"Project exceeds the 64 MiB reload limit.");
        std::filesystem::rename(temp, dest);
    } catch (...) {
        std::filesystem::remove(temp,cleanup);
        std::filesystem::remove(stage,cleanup);
        throw;
    }
    std::filesystem::remove(stage,cleanup);
}

void validateBase(const HeroBase& base) {
    require(base.name.size()<=64 && base.name.find_first_not_of(' ')!=std::string::npos &&
            std::ranges::none_of(base.name,[](unsigned char c){return c<32 || c==127;}),
            "Enter a base name of 1 to 64 bytes.");
    StudioCore{}.CreateHeroProject(base); // Also enforce the generated shell budget.
}
} // namespace

bool StudioCore::SaveHeroBase(const HeroBase& base,const std::string& path) const {
    last_error.clear();
    try {
        validateBase(base);
        writeJson({{"hero_base",1},{"name",base.name},{"chest",base.chest},
                   {"waist",base.waist},{"hips",base.hips}},path,false);
        return true;
    } catch (const std::exception& e) { last_error=e.what(); return false; }
}

bool StudioCore::LoadHeroBase(const std::string& path,HeroBase& out) const {
    last_error.clear();
    try {
        auto file=detail::path(path);
        require(std::filesystem::file_size(file)<=4096,"Choose a small Hero base JSON.");
        auto j=Json::parse(std::ifstream(file,std::ios::binary));
        require(j.is_object() && j.size()==5 && j.contains("hero_base") &&
                number(j.at("hero_base"),1,1)==1,"Expected a version 1 Hero base.");
        HeroBase base{j.at("name").get<std::string>(),number(j.at("chest"),85,110),
                      number(j.at("waist"),75,120),number(j.at("hips"),85,115)};
        validateBase(base);
        out=std::move(base);
        return true;
    } catch (const std::exception& e) { last_error=e.what(); return false; }
}

bool StudioCore::SaveProjectJson(const StudioProject& p, const std::string& name) const {
    last_error.clear();
    try {
        auto json = encode(p);
        decode(json); // Reject invalid inline references before replacing a good save.
        writeJson(json,name,p.grid==GridProfile::Hero);
        return true;
    } catch (const std::exception& e) {
        last_error = e.what();
        return false;
    }
}

bool StudioCore::LoadProjectJson(const std::string& name, StudioProject& out) const {
    last_error.clear();
    try {
        auto path = detail::path(name);
        require(std::filesystem::file_size(path) <= 64*1024*1024, "Project exceeds 64 MiB.");
        std::ifstream file(path, std::ios::binary);
        out = decode(Json::parse(file));
        return true;
    } catch (const std::exception& e) {
        last_error = e.what();
        return false;
    }
}

} // namespace wol::studio
