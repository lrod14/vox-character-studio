#pragma once

#include "voxel_character_studio.hpp"
#include <filesystem>
#include <map>
#include <stdexcept>

namespace wol::studio::detail {

using Grid = std::map<Vec3i, PackedVoxel>;

inline std::filesystem::path path(const std::string& utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

inline void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

Grid readVox(const std::string&,bool zUp,std::array<VoxelMaterialDef,256>&);
LodPreview buildLod(const StudioProject&, LodTier, bool legacyDirect, std::set<Vec3i>* equipment=nullptr,
                    bool bodyOnly=false);
void validateSwatchName(const VoxelMaterialDef&);
void validatePieceSource(const StudioProject&,const VoxelLayer&);
void validateMaterial(const VoxelMaterialDef&);
StudioProject baseProject(uint16_t height);
std::array<bool,256> referencedMaterials(const StudioProject&);
std::string voxelKey(const StudioProject&,int id);
void removePartLayer(StudioProject& project, std::vector<VoxelLayer>::iterator layer);
void packShell(StudioProject& project, const Grid& solid, bool jointCaps);
uint8_t nearestBone(Vec3i point, int height);
uint8_t jitterAt(Vec3i point);

} // namespace wol::studio::detail
