#include "model.hpp"

#include <lz4.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cctype>
#include <fstream>
#include <sstream>

namespace wol::studio {
namespace {
namespace fs = std::filesystem;
using detail::require;
using detail::Grid;
constexpr uint32_t heroBrickLimit=60000, packageLimit=32*1024*1024;
constexpr uint32_t floatingFlag=1, cascadeFlag=2;
static_assert(std::endian::native==std::endian::little && sizeof(float)==4);

// WOLC writes individual scalars, never compiler-dependent struct layouts.
struct Writer {
    std::ostream& stream;
    template<class T> void scalar(T value) {
        stream.write(reinterpret_cast<const char*>(&value),sizeof(value));
    }
    void text(const std::string& s) {
        require(s.size()<=65535,"Runtime string too long.");
        scalar(uint16_t(s.size()));
        stream.write(s.data(),s.size());
    }
    void point(Vec3i v) { scalar(v.x); scalar(v.y); scalar(v.z); }
    void rotation(Vec3f v) { scalar(v.x); scalar(v.y); scalar(v.z); }
};

struct Reader {
    std::istream& stream;
    explicit Reader(std::istream& input):stream(input) {
        stream.exceptions(std::ios::badbit|std::ios::failbit);
    }
    template<class T> T scalar() {
        T value;
        stream.read(reinterpret_cast<char*>(&value),sizeof(value));
        return value;
    }
    std::string bytes(size_t size) {
        std::string result(size,'\0');
        stream.read(result.data(),size);
        return result;
    }
    bool strictText=false;
    std::string text() {
        auto value=bytes(scalar<uint16_t>());
        if (strictText) {
            require(std::ranges::none_of(value,[](unsigned char c){ return c<32 || c==127; }),
                    "Control character in runtime text.");
            (void)nlohmann::json(value).dump(); // strict UTF-8
        }
        return value;
    }
    Vec3i point() { return {scalar<int32_t>(),scalar<int32_t>(),scalar<int32_t>()}; }
    Vec3f rotation() {
        Vec3f r{scalar<float>(),scalar<float>(),scalar<float>()};
        require(std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.z),"Invalid socket rotation.");
        return r;
    }
    void end() { require(stream.peek()==EOF,"Unexpected data after runtime block."); }
};

std::pair<Vec3i,Vec3i> bounds(const Grid& cells) {
    auto lo=cells.begin()->first, hi=lo;
    for (auto& [p,v]:cells) {
        lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
        hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
    }
    return {lo,hi};
}

// Joint order, parent and height follow data/sockets_and_rig.json.
// Lateral and depth pivots follow the v0.5 mannequin in project.cpp.
std::string restPose(uint16_t height,bool hero) {
    struct Joint { int parent,x,y,z; };
    constexpr Joint joints[]={
        {-1,0,0,0},{0,0,34,0},{1,0,39,0},{2,0,46,0},{3,0,52,0},{4,0,57,0},{5,0,60,0},
        {4,5,54,0},{7,10,53,0},{8,13,43,0},{9,15,34,1},
        {4,-5,54,0},{11,-10,53,0},{12,-13,43,0},{13,-15,34,1},
        {1,4,33,0},{15,5,18,0},{16,6,4,0},{17,6,1,3},
        {1,-4,33,0},{19,-5,18,0},{20,-6,4,0},{21,-6,1,3},{4,0,51,0}};
    static_assert(std::size(joints)==kStandardRigJointCount);
    std::ostringstream stream;
    Writer w{stream};
    w.scalar(kStandardRigJointCount);
    uint8_t bone=0;
    for (auto j:joints) {
        w.scalar(int32_t(j.parent));
        if (hero) {
            auto pivot=RigPivot(bone++,height);
            w.rotation({float(pivot.x),float(pivot.y),float(pivot.z)});
        } else for (int axis:{j.x,j.y,j.z}) w.scalar(axis*height/70.f);
        w.rotation({});
    }
    return stream.str();
}

std::string pack(const Grid& cells,const std::set<Vec3i>& equipment,bool heroBase) {
    using Key=std::pair<uint8_t,Vec3i>;
    std::map<Key,std::vector<std::pair<uint16_t,PackedVoxel>>> bricks;
    for (auto [p,v]:cells) {
        auto& brick=bricks[{v.bone_id,{p.x>>3,p.y>>3,p.z>>3}}];
        if (heroBase) require(bricks.size()<=heroBrickLimit,"Too many sparse Hero bricks.");
        brick.emplace_back((p.x&7)+8*(p.y&7)+64*(p.z&7)+(equipment.contains(p) ? 512 : 0),v);
    }
    std::ostringstream stream;
    Writer w{stream};
    w.scalar(uint32_t(bricks.size()));
    for (auto& [key,entries]:bricks) {
        w.scalar(key.first);
        w.point(key.second);
        w.scalar(uint16_t(entries.size()));
        for (auto [index,v]:entries) {
            w.scalar(index);
            w.scalar(v.material_id);
            w.scalar(v.color_jitter);
            w.scalar(v.flags);
        }
    }
    return stream.str();
}

void unpackBase(StudioProject& p,const std::string& raw,uint32_t count) {
    std::istringstream stream(raw);
    Reader r(stream);
    std::set<Vec3i> seen;
    std::set<std::pair<uint8_t,Vec3i>> keys;
    std::array<bool,256> materials{};
    for (auto& m:p.material_lut) materials[m.id]=true;
    auto n=r.scalar<uint32_t>();
    require(n<=count,"Too many runtime bricks.");
    uint32_t bodyCount=0,gearCount=0;
    auto& bricks=p.layers.front().bricks;
    require(!p.runtimePreview || n<=heroBrickLimit,"Too many sparse Hero bricks.");
    for (uint32_t i=0;i<n;++i) {
        auto bone=r.scalar<uint8_t>();
        auto c=r.point();
        for (auto v:{c.x,c.y,c.z}) require(v>=-1000000 && v<=1000000,"Invalid brick coordinate.");
        require(bone<kStandardRigJointCount && keys.emplace(bone,c).second,"Invalid rigid brick.");
        SparseBrick8x8x8 body{},gear{};
        body.brick_coord=gear.brick_coord=c;
        auto occupied=r.scalar<uint16_t>();
        require(occupied && occupied<=512,"Invalid brick count.");
        for (int j=0;j<occupied;++j) {
            auto k=r.scalar<uint16_t>();
            bool worn=p.runtimePreview && (k&512);
            if (worn) {
                require(++gearCount<=kEquipmentBudget,"Runtime equipment exceeds 300,000 cells.");
                k-=512;
            } else if (p.runtimePreview) require(++bodyCount<=kHeroBudget,"Runtime body exceeds 125,000 cells.");
            auto& b=worn ? gear : body;
            ++b.occupied_count;
            auto id=r.scalar<uint8_t>();
            require(k<512 && materials[id] && seen.insert({8*c.x+k%8,8*c.y+k/8%8,8*c.z+k/64}).second,
                    "Invalid or overlapping runtime voxel.");
            b.voxels[k]={id,r.scalar<uint8_t>(),bone,r.scalar<uint8_t>()};
        }
        if (body.occupied_count) bricks.push_back(body);
        if (gear.occupied_count) p.layers[3].bricks.push_back(gear);
    }
    r.end();
    require(seen.size()==count,"Runtime count mismatch.");
}

void compile(const StudioProject& p,const fs::path& path) {
    bool hero=p.grid==GridProfile::Hero;
    std::set<Vec3i> equipment;
    auto base=detail::buildLod(p,LodTier::Lod0_2_5cm,false,hero ? &equipment : nullptr);
    require(!base.cells.empty(),"No visible geometry.");
    auto [lo,hi]=bounds(base.cells);
    std::ofstream file(path,std::ios::binary);
    file.exceptions(std::ios::failbit|std::ios::badbit);
    Writer w{file};
    file.write("WOLC",4);
    w.scalar(uint32_t(hero ? 2 : 1));
    w.scalar(cascadeFlag | (p.allow_floating_voxels ? floatingFlag : 0u));
    w.scalar(uint32_t(LodTier::Count));
    w.scalar(hero ? .5678f : kBaseVoxelSizeCm);
    w.scalar(p.voxelMeters());
    w.point(lo);
    w.point(hi);
    w.scalar(p.height_voxels);
    w.text(p.asset_name);
    require(p.material_lut.size()<=255 && p.sockets.size()<=255,"Too many materials or sockets.");
    w.scalar(uint8_t(p.material_lut.size()));
    for (auto& m:p.material_lut) {
        w.scalar(m.id);
        for (float v:m.albedo_rgb) w.scalar(v);
        for (float v:{m.roughness,m.metallic,m.emissive,m.translucency,m.color_jitter}) w.scalar(v);
        w.text(m.key);
        w.text(m.display_name);
        w.text(m.category);
    }
    file<<restPose(p.height_voxels,hero);
    w.scalar(uint8_t(p.sockets.size()));
    for (auto& s:p.sockets) {
        w.text(s.socket_id);
        w.scalar(s.parent_bone_id);
        w.point(s.local_voxel_offset);
        w.rotation(s.local_euler_deg);
    }
    for (int i=0;i<int(LodTier::Count);++i) {
        auto lod=i ? BuildLodPreview(p,LodTier(i)) : std::move(base);
        if (i) equipment.clear();
        auto raw=pack(lod.cells,equipment,hero && !i);
        std::string block(LZ4_compressBound(int(raw.size())),'\0');
        int size=LZ4_compress_default(raw.data(),block.data(),int(raw.size()),int(block.size()));
        require(size>0,"Could not compress runtime bricks.");
        w.scalar(lod.meters_per_voxel);
        w.scalar(uint32_t(lod.cells.size()));
        w.scalar(uint32_t(raw.size()));
        w.scalar(uint32_t(size));
        require(std::streamoff(file.tellp())+size<=packageLimit,"Runtime package exceeds 32 MiB.");
        file.write(block.data(),size);
    }
    file.close();
}

StudioProject readPackage(const fs::path& path) {
    require(fs::file_size(path)<=packageLimit,"Runtime package exceeds 32 MiB.");
    std::ifstream file(path,std::ios::binary);
    Reader r(file);
    require(r.bytes(4)=="WOLC","Invalid runtime signature.");
    auto version=r.scalar<uint32_t>();
    require(version==1 || version==2,"Unsupported WOLC package.");
    bool hero=version==2;
    r.strictText=hero;
    auto flags=r.scalar<uint32_t>();
    require((flags & ~(floatingFlag|cascadeFlag))==0 && r.scalar<uint32_t>()==4 && (!hero || (flags&cascadeFlag)) &&
            r.scalar<float>()==(hero ? .5678f : kBaseVoxelSizeCm) &&
            r.scalar<float>()==(hero ? kHeroVoxelMeters : kBaseVoxelSizeMeters),"Incompatible runtime grid.");
    auto lo=r.point(),hi=r.point();
    auto height=r.scalar<uint16_t>();
    require(hero ? height==kHeroHeight : height>=32 && height<=96,"Invalid runtime height.");
    auto p=detail::baseProject(height);
    if (hero) {
        p.grid=GridProfile::Hero;
        p.runtimePreview=true;
        p.schema_version="0.8.9";
    }
    p.base_source=BaseAssetSource::LoadedProject;
    p.asset_name=r.text();
    require(!p.asset_name.empty() && p.asset_name.size()<=64,"Invalid runtime name.");
    p.allow_floating_voxels=(flags&floatingFlag)!=0;
    std::set<uint8_t> ids;
    for (int n=r.scalar<uint8_t>();n>0;--n) {
        auto& m=p.material_lut.emplace_back();
        m.id=r.scalar<uint8_t>();
        require(m.id && ids.insert(m.id).second,"Invalid material ID.");
        for (auto& v:m.albedo_rgb) v=r.scalar<float>();
        for (auto v:{&m.roughness,&m.metallic,&m.emissive,&m.translucency,&m.color_jitter}) *v=r.scalar<float>();
        detail::validateMaterial(m);
        m.key=r.text();
        m.display_name=r.text();
        m.category=r.text();
    }
    auto rig=restPose(height,hero);
    require(r.bytes(rig.size())==rig,"Incompatible runtime rig.");
    auto standard=p.sockets;
    p.sockets.clear();
    std::set<std::string> names;
    for (int n=r.scalar<uint8_t>();n>0;--n) {
        auto& s=p.sockets.emplace_back();
        s.socket_id=r.text();
        s.parent_bone_id=r.scalar<uint8_t>();
        require(!s.socket_id.empty() && names.insert(s.socket_id).second &&
                s.parent_bone_id<kStandardRigJointCount,"Invalid runtime socket.");
        s.local_voxel_offset=r.point();
        s.local_euler_deg=r.rotation();
        auto [x,y,z]=s.local_voxel_offset;
        for (int v:{x,y,z}) require(v>=-8000000 && v<=8000007,"Invalid socket offset.");
    }
    if (hero) for (auto& expected:standard) {
        auto it=std::ranges::find(p.sockets,expected.socket_id,&NamedSocket::socket_id);
        require(it!=p.sockets.end() && it->parent_bone_id==expected.parent_bone_id,
                "Missing or misbound Hero socket.");
    }
    for (int i=0;i<4;++i) {
        auto scale=r.scalar<float>();
        auto count=r.scalar<uint32_t>(),length=r.scalar<uint32_t>(),size=r.scalar<uint32_t>();
        require(count && count<=(hero ? kHeroBudget+kEquipmentBudget : kMaxCharacterShellVoxels) && length>=4+5*count && length<=4+20*count &&
                size && size<=uint32_t(LZ4_compressBound(int(length))),"Invalid runtime block size.");
        auto block=r.bytes(size);
        std::string raw(length,'\0');
        require(LZ4_decompress_safe(block.data(),raw.data(),int(size),int(length))==int(length),
                "Corrupt runtime brick block.");
        if (!i) unpackBase(p,raw,count);
        std::set<Vec3i> equipment;
        auto lod=detail::buildLod(p,LodTier(i),(flags&cascadeFlag)==0,hero && !i ? &equipment : nullptr);
        require(lod.meters_per_voxel==scale && lod.cells.size()==count && pack(lod.cells,equipment,hero && !i)==raw,
                "Stored LOD does not match the visible character.");
        if (!i) require(bounds(lod.cells)==std::pair{lo,hi},"Invalid runtime bounds.");
    }
    r.end();
    p.integrity=StudioCore::ValidateRig(p);
    require(p.integrity.IsValidForExport(),"Invalid runtime rig coverage or connectivity.");
    return p;
}
} // namespace

bool StudioCore::LoadRuntime(const std::string& name,StudioProject& out) const {
    last_error.clear();
    try {
        out=readPackage(detail::path(name));
        return true;
    } catch (const std::exception& e) {
        last_error=e.what();
        return false;
    }
}

bool StudioCore::ExportPair(const StudioProject& p,const std::string& name) const {
    last_error.clear();
    try {
        require(!p.isPiece() && !p.runtimePreview,"Export from an editable character project.");
        auto package=detail::path(name);
        auto json=package;
        json.replace_extension(".json");
        auto extension=package.extension().generic_u8string();
        for (auto& c:extension) c=char8_t(std::tolower(static_cast<unsigned char>(c)));
        require(extension==u8".wolchar" && !package.stem().empty(),"Choose a .wolchar filename.");
        require(!fs::exists(package) && !fs::exists(json),"Choose a new name. A paired file already exists.");
        auto stage=package;
        stage+=".staging";
        require(fs::create_directory(stage),"Export staging directory already exists.");
        auto editable=stage/"project.json", runtime=stage/"character.wolchar";
        bool published=false;
        try {
            auto text=editable.u8string();
            std::string path(text.begin(),text.end());
            if (!SaveProjectJson(p,path)) throw std::runtime_error(last_error);
            StudioProject checked;
            if (!LoadProjectJson(path,checked)) throw std::runtime_error(last_error);
            require(ValidateRig(checked).IsValidForExport(),"Resolve rig warnings before exporting.");
            compile(checked,runtime);
            auto loaded=readPackage(runtime);
            require(BuildLodPreview(loaded,LodTier::Lod0_2_5cm).cells==
                    BuildLodPreview(p,LodTier::Lod0_2_5cm).cells,"Runtime verification failed.");
            // Publish only complete files. Hard links fail if another writer won the name.
            fs::create_hard_link(editable,json);
            published=true;
            fs::create_hard_link(runtime,package);
        } catch (...) {
            std::error_code ec;
            if (published && fs::equivalent(json,editable,ec)) fs::remove(json,ec);
            fs::remove(editable,ec);
            fs::remove(runtime,ec);
            fs::remove(stage,ec);
            throw;
        }
        std::error_code ec;
        fs::remove(editable,ec);
        fs::remove(runtime,ec);
        fs::remove(stage,ec);
        return true;
    } catch (const std::exception& e) {
        last_error=e.what();
        return false;
    }
}
} // namespace wol::studio
