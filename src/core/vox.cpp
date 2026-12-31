#include "model.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <set>
#include <span>
#include <sstream>

namespace wol::studio {
namespace {
using detail::require;
using Bytes = std::span<const uint8_t>;
using Dict = std::map<std::string, std::string>;

struct Reader {
    Bytes bytes;
    Bytes take(size_t n) {
        require(n <= bytes.size(), "Truncated VOX chunk.");
        auto s = bytes.first(n);
        bytes = bytes.subspan(n);
        return s;
    }
    uint32_t u32() {
        auto b = take(4);
        return b[0] | (b[1] << 8) | (b[2] << 16) | (uint32_t(b[3]) << 24);
    }
    std::string text(size_t n) {
        auto b = take(n);
        return {b.begin(), b.end()};
    }
    Dict dict() {
        Dict d;
        auto count = u32();
        require(count <= 4096, "Oversized VOX dictionary.");
        while (count--) {
            auto key = text(u32());
            d[key] = text(u32());
        }
        return d;
    }
};

struct Model { Vec3i size; Bytes cells; };
struct Node {
    std::vector<uint32_t> children;
    int model = -1, layer = -1, rotation = 4;
    Vec3i offset;
    bool hidden = false;

    Vec3i apply(Vec3i p) const {
        int axis[] = {rotation & 3, (rotation >> 2) & 3, 0};
        require(axis[0] < 3 && axis[1] < 3 && axis[0] != axis[1], "Invalid VOX rotation.");
        axis[2] = 3 - axis[0] - axis[1];
        int v[] = {p.x, p.y, p.z};
        auto component = [&](int i) {
            int a = v[axis[i]];
            return (rotation & (16 << i)) ? -a - 1 : a;
        };
        return {component(0)+offset.x, component(1)+offset.y, component(2)+offset.z};
    }
};

float property(const Dict& attrs, const char* key, float fallback = 0) {
    auto it = attrs.find(key);
    if (it == attrs.end()) return fallback;
    const auto& s = it->second;
    float result;
    auto [end, ec] = std::from_chars(s.data(), s.data()+s.size(), result);
    require(ec == std::errc() && end == s.data()+s.size() && std::isfinite(result),
            "Invalid VOX material setting.");
    return std::clamp(result, 0.f, 1.f);
}

struct Scene {
    std::vector<Model> models;
    std::map<uint32_t, Node> nodes;
    std::set<int> hiddenLayers;
    std::array<VoxelMaterialDef, 256> palette{};
    Vec3i size;
    size_t work = 0;

    Scene() {
        // MagicaVoxel's built-in 6x6x6 color cube and four ten-step ramps.
        constexpr int ramp[] = {238,221,187,170,136,119,85,68,34,17};
        for (int i = 0; i < 255; ++i) {
            auto& m = palette[i+1];
            m.id = uint8_t(i+1);
            m.key = "vox_" + std::to_string(i+1);
            m.display_name = "Color " + std::to_string(i+1);
            m.category = "imported";
            m.color_jitter = 0;
            if (i < 215) m.albedo_rgb = {1-(i/36)*.2f, 1-(i/6%6)*.2f, 1-(i%6)*.2f};
            else {
                int group = (i-215)/10;
                float value = ramp[(i-215)%10] / 255.f;
                for (int c = 0; c < 3; ++c)
                    m.albedo_rgb[c] = group == c || group == 3 ? value : 0;
            }
        }
    }

    void readChunk(const std::string& id, Reader r) {
        if (id == "SIZE") {
            size = {int(r.u32()), int(r.u32()), int(r.u32())};
            for (int i : {size.x, size.y, size.z}) require(i > 0 && i <= 256, "Invalid VOX size.");
        } else if (id == "XYZI") {
            auto count = r.u32();
            require(size.x && count <= uint32_t(size.x*size.y*size.z), "Invalid VOX model.");
            models.push_back({size, r.take(size_t(count)*4)});
            size = {};
        } else if (id == "RGBA") {
            for (int i = 1; i <= 255; ++i) {
                auto rgba = r.take(4);
                palette[i].albedo_rgb = {rgba[0]/255.f, rgba[1]/255.f, rgba[2]/255.f};
            }
            r.take(4);
        } else if (id == "MATL") {
            auto index = r.u32();
            auto d = r.dict();
            if (index == 0 || index >= palette.size()) return;
            auto& m = palette[index];
            m.roughness = property(d, "_rough", m.roughness);
            m.metallic = property(d, "_metal", d["_type"] == "_metal" ? 1.f : 0.f);
            m.emissive = property(d, "_emit", d["_type"] == "_emit" ? 1.f : 0.f);
            m.translucency = property(d, "_trans", d["_type"] == "_glass" ? .5f : 0.f);
        } else if (id == "LAYR") {
            int layer = int(r.u32());
            if (r.dict()["_hidden"] == "1") hiddenLayers.insert(layer);
        } else if (id == "nTRN" || id == "nGRP" || id == "nSHP") {
            auto [it, fresh] = nodes.try_emplace(r.u32());
            require(fresh && nodes.size() <= 65536, "Invalid VOX scene graph.");
            auto& n = it->second;
            n.hidden = r.dict()["_hidden"] == "1";
            if (id == "nGRP") {
                auto count = r.u32();
                require(count <= 65536, "Too many scene children.");
                while (count--) n.children.push_back(r.u32());
            } else if (id == "nSHP") {
                require(r.u32() > 0, "Missing VOX shape.");
                n.model = int(r.u32()); // First animation frame is the rest pose.
                r.dict();
            } else {
                n.children.push_back(r.u32());
                r.u32();
                n.layer = int(r.u32());
                require(r.u32() > 0, "Missing VOX transform.");
                auto d = r.dict();
                if (d.contains("_r")) {
                    const auto& value=d.at("_r");
                    auto end=value.data()+value.size();
                    auto [ptr,ec]=std::from_chars(value.data(),end,n.rotation);
                    require(ec==std::errc{} && ptr==end && n.rotation>=0 && n.rotation<128,
                            "Invalid VOX rotation.");
                }
                if (d.contains("_t")) {
                    std::istringstream stream(d["_t"]);
                    auto& t = n.offset;
                    require(bool(stream >> t.x >> t.y >> t.z), "Invalid VOX translation.");
                    for (int v : {t.x,t.y,t.z})
                        require(v >= -100000 && v <= 100000, "VOX translation too large.");
                }
            }
        }
    }

    void read(Reader file) {
        require(file.text(4) == "VOX " && file.u32() >= 150 && file.text(4) == "MAIN",
                "Expected a MagicaVoxel .vox file (version 150 or newer).");
        auto header = file.u32(), length = file.u32();
        file.take(header);
        Reader chunks{file.take(length)};
        while (!chunks.bytes.empty()) {
            auto id = chunks.text(4);
            auto bytes = chunks.u32(), children = chunks.u32();
            readChunk(id, {chunks.take(bytes)});
            chunks.take(children);
        }
        require(!models.empty(), "No VOX models were found.");
    }

    uint32_t root() const {
        if (nodes.empty()) return 0; // Legacy single-model file.
        std::set<uint32_t> roots;
        for (auto& [id,node]:nodes) roots.insert(id);
        for (auto& [id,node]:nodes) for (auto child:node.children) {
            require(nodes.contains(child),"Missing VOX scene node.");
            roots.erase(child);
        }
        require(roots.size()==1,"Expected a single VOX scene root.");
        std::set<uint32_t> visited;
        std::vector<uint32_t> pending{*roots.begin()};
        while (!pending.empty()) {
            auto id=pending.back();
            pending.pop_back();
            if (!visited.insert(id).second) continue;
            auto& children=nodes.at(id).children;
            pending.insert(pending.end(),children.begin(),children.end());
        }
        require(visited.size()==nodes.size(),"Disconnected VOX scene.");
        return *roots.begin();
    }

    void flatten(uint32_t id, std::vector<const Node*>& stack, detail::Grid& grid, bool zUp) {
        require(++work <= 2000000 && stack.size() < 64, "VOX scene too complex or cyclic.");
        int modelId = 0;
        if (!nodes.empty()) {
            require(nodes.contains(id), "Missing VOX scene node.");
            auto& n = nodes.at(id);
            if (n.hidden || hiddenLayers.contains(n.layer)) return;
            stack.push_back(&n);
            for (auto child : n.children) flatten(child, stack, grid, zUp);
            modelId = n.model;
        }
        if (modelId >= 0) {
            require(size_t(modelId) < models.size(), "Invalid VOX shape index.");
            auto [s, cells] = models[modelId];
            work += cells.size()/4;
            require(work <= 2000000, "VOX scene exceeds the import size limit.");
            for (size_t i = 0; i < cells.size(); i += 4) {
                int x = cells[i], y = cells[i+1], z = cells[i+2];
                auto mat = cells[i+3];
                require(x < s.x && y < s.y && z < s.z && mat, "Invalid VOX coordinate or palette index.");
                Vec3i p{x,y,z};
                if (!stack.empty()) p = {x-s.x/2, y-s.y/2, z-s.z/2};
                for (auto it = stack.rbegin(); it != stack.rend(); ++it) p = (*it)->apply(p);
                if (zUp) p = {p.x,p.z,-p.y};
                grid[p] = {mat};
            }
        }
        if (!nodes.empty()) stack.pop_back();
    }
};

} // namespace

detail::Grid detail::readVox(const std::string& name,bool zUp,std::array<VoxelMaterialDef,256>& palette) {
    auto file=path(name);
    auto length=std::filesystem::file_size(file);
    require(length<=64*1024*1024,"VOX files must be 64 MiB or smaller.");
    std::vector<uint8_t> data(length);
    std::ifstream input(file,std::ios::binary);
    require(bool(input.read(reinterpret_cast<char*>(data.data()),length)),"Could not read VOX file.");
    Scene scene;
    scene.read({data});
    Grid grid;
    std::vector<const Node*> stack;
    scene.flatten(scene.root(),stack,grid,zUp);
    require(!grid.empty(),"No visible voxels in scene.");
    palette=std::move(scene.palette);
    return grid;
}

bool StudioCore::ImportVoxIntoProject(const std::string& name, const VoxImportOptions& options,
                                     StudioProject& out) {
    last_error.clear();
    try {
        auto path = detail::path(name);
        std::array<VoxelMaterialDef,256> palette;
        auto grid=detail::readVox(name,options.convert_z_up_to_opengl_y_up,palette);
        detail::Grid result;
        auto lo = grid.begin()->first, hi = lo;
        for (auto& [p,v] : grid) {
            lo = {std::min(lo.x,p.x), std::min(lo.y,p.y), std::min(lo.z,p.z)};
            hi = {std::max(hi.x,p.x), std::max(hi.y,p.y), std::max(hi.z,p.z)};
        }
        int original = hi.y - lo.y + 1;
        int height = options.normalize_height_to_default ? options.target_height_voxels : original;
        require(height > 0 && height <= 65535, "Invalid target height.");
        auto scale = [=](int d) { return int(std::llround(double(d) * height / original)); };
        int width = scale(hi.x-lo.x+1), depth = scale(hi.z-lo.z+1);
        require(width < 65536 && depth < 65536, "VOX scene is too wide.");
        Vec3i start{options.center_xz ? -width/2 : scale(lo.x),
                    options.ground_to_y_zero ? 0 : scale(lo.y),
                    options.center_xz ? -depth/2 : scale(lo.z)};
        // Rasterize the entire cell footprint when enlarging. Keep a sample
        // for thin surfaces that contract to less than a voxel when shrinking.
        auto edge = [&](int i, int max) { return std::min(scale(i), std::max(0, max-1)); };
        std::set<uint8_t> used;
        size_t samples = 0;
        for (auto& [p,v] : grid) {
            int dx = p.x-lo.x, dy = p.y-lo.y, dz = p.z-lo.z;
            int x0 = edge(dx,width), y0 = edge(dy,height), z0 = edge(dz,depth);
            for (int z = z0; z < std::max(z0+1,scale(dz+1)); ++z)
                for (int y = y0; y < std::max(y0+1,scale(dy+1)); ++y)
                    for (int x = x0; x < std::max(x0+1,scale(dx+1)); ++x) {
                        require(++samples <= 2000000, "Scaled model exceeds the import size limit.");
                        Vec3i q{x+start.x,y+start.y,z+start.z};
                        result[q] = {v.material_id, detail::jitterAt(q), detail::nearestBone(q,height)};
                    }
            used.insert(v.material_id);
        }
        auto project = detail::baseProject(uint16_t(height));
        auto filename = path.stem().u8string();
        project.asset_name.assign(filename.begin(), filename.end());
        if (project.asset_name.size() > 64) project.asset_name = "Imported model";
        project.imported_source_path = name;
        project.base_source = BaseAssetSource::ImportedVox;
        for (auto index : used) project.material_lut.push_back(palette[index]);
        detail::packShell(project, result, false);
        out = std::move(project);
        return true;
    } catch (const std::exception& e) {
        last_error = e.what();
        return false;
    }
}

} // namespace wol::studio
