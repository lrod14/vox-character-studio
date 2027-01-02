#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <map>
#include <functional>
#include <span>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace wol::studio {

// Canonical Scale & Limits (OpenGL Default: Right-Handed, +Y Up, +X Right, -Z Forward; character faces +Z)
constexpr float kBaseVoxelSizeCm = 2.5f;
constexpr float kBaseVoxelSizeMeters = 0.025f;
constexpr uint16_t kDefaultHumanHeightVoxels = 70; // 70 * 2.5 cm = 1.75 m
constexpr uint32_t kMaxCharacterShellVoxels = 20000;
constexpr uint16_t kHeroHeight = 317;
constexpr float kHeroVoxelMeters = .005678f;
constexpr uint32_t kHeroBudget = 125000;
constexpr uint32_t kEquipmentBudget = 300000;
enum class GridProfile { Classic, Hero };
constexpr uint32_t kStandardRigJointCount = 24;
constexpr uint8_t kBrickDimension = 8; // 8x8x8 sparse brickmap

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Vec3i {
    int32_t x = 0;
    int32_t y = 0;
    int32_t z = 0;
    auto operator<=>(const Vec3i&) const = default;
};

enum class LodTier : uint8_t {
    Lod0_2_5cm = 0, // ~15k-20k shell voxels (Studio / Hero)
    Lod1_5_0cm = 1, // ~3.5k-5k voxels (Standard gameplay)
    Lod2_10_0cm = 2,// ~800-1,200 voxels (Mid-distance NPCs)
    Lod3_20_0cm = 3,// ~150-250 voxels (Far silhouettes)
    Count = 4
};

enum class BaseAssetSource : uint8_t {
    ProceduralPlaceholder = 0, // Built-in 70-voxel neutral mannequin
    ImportedVox = 1,           // MagicaVoxel .vox (auto Z-up -> OpenGL Y-up)
    LoadedProject = 2          // Existing .json / .wolchar preset
};

enum class WorkspaceMode : uint8_t {
    ModularAssembly = 0,
    DirectSculpt = 1,
    MaterialStudio = 2,
    SocketAndRig = 3,
    LodAndExport = 4
};

enum class ViewportEnvironment : uint8_t {
    StarrySpace = 0,
    Daylight = 1,
    Dungeon = 2,
    Underwater = 3,
    Biolume = 4
};

enum class ViewportPose : uint8_t {
    TPose = 0,
    IdleBreathing = 1,
    Walk = 2,
    Run = 3,
    Combat = 4,
    Emote = 5
};

enum class SculptTool : uint8_t {
    AddBrush = 0,
    SubtractChisel = 1,
    PaintColor = 2,
    SmoothErode = 3,
    Extrude = 4,
    Eyedropper = 5,
    Erase = 6
};

enum class BrushShape : uint8_t {
    Cube = 0,
    Sphere = 1,
    Cylinder = 2
};

enum class VoxelLayerKind : uint8_t {
    BaseBody = 0,
    HeadAndFace = 1,
    HairAndAppendages = 2,
    ModularOutfit = 3,
    CustomSculpt = 4,
    VoxelPaint = 5
};

struct VoxelMaterialDef {
    uint8_t id = 0;
    std::string key;
    std::string display_name;
    std::string category; // organic, cloth, metal, mineral, emissive
    std::array<float, 3> albedo_rgb{0.8f, 0.8f, 0.8f};
    float roughness = 0.7f;
    float metallic = 0.0f;
    float emissive = 0.0f;
    float translucency = 0.0f;
    float color_jitter = 0.03f;
    bool operator==(const VoxelMaterialDef&) const = default;
};

struct PackedVoxel {
    uint8_t material_id = 0; // 0 = empty
    uint8_t color_jitter = 128;
    uint8_t bone_id = 0;
    uint8_t flags = 0; // bit0: emissive override, bit1: locked, bit2: floating allowed
    bool operator==(const PackedVoxel&) const = default;
};
static_assert(sizeof(PackedVoxel) == 4);

struct SparseBrick8x8x8 {
    Vec3i brick_coord{};
    std::array<PackedVoxel, 512> voxels{};
    uint16_t occupied_count = 0;
    bool operator==(const SparseBrick8x8x8&) const = default;
};

struct NamedSocket {
    std::string socket_id; // e.g. "socket_head", "socket_chest", "socket_back_wings"
    uint8_t parent_bone_id = 0;
    Vec3i local_voxel_offset{};
    Vec3f local_euler_deg{};
};

// Worn bricks hold the visible material and the sculpt's other attributes.
struct PiecePaint {
    uint8_t baseMaterial;
    uint8_t jitter, bone, flags;
    bool operator==(const PiecePaint&) const = default;
};

struct StudioProject;
// XYZ in native cells, already baked into geometry. Left then right for
// paired gear. Single mounts keep identical entries.
using SocketOffsets=std::array<Vec3i,2>;

struct VoxelLayer {
    std::string name;
    VoxelLayerKind kind = VoxelLayerKind::CustomSculpt;
    bool visible = true;
    bool locked = false;
    std::vector<SparseBrick8x8x8> bricks;
    std::array<int,3> fit{2,0,0};
    SocketOffsets offsets{};
    std::vector<uint8_t> palette; // Local piece order in the assembled material table.
    std::map<Vec3i,PiecePaint> piecePaint;
    std::shared_ptr<const StudioProject> source; // Editable layered draft behind a worn surface.
    std::set<Vec3i> cuts; // Hide lower layers while retaining their source cells.
};

struct SculptBrushState {
    SculptTool active_tool = SculptTool::AddBrush;
    uint8_t brush_size_voxels = 2; // 1 to 7 native cells
    BrushShape shape = BrushShape::Cube;
    bool symmetry_x = true;
    bool grid_snap = true;
    bool show_wireframe = true;
    uint8_t active_material_id = 1;
    int equipmentSide=0; // +X left, -X right, zero allows both.
    std::string active_layer_name = "Custom Sculpt";
};

Vec3i RigPivot(uint8_t bone,int height);

struct RigIntegrityReport {
    uint32_t total_shell_voxels = 0;
    uint32_t equipment_voxels = 0;
    uint32_t valid_joints = kStandardRigJointCount;
    uint32_t required_joints = kStandardRigJointCount;
    uint32_t joint_bridge_count = 0;
    uint32_t orphan_voxel_count = 0;
    bool allow_floating_voxels = false;

    bool has_joint_bridge_warning = false;
    std::optional<Vec3i> first_bridge, first_orphan;
    std::string bridge_zone;
    uint32_t visible_voxels = 0;

    GridProfile grid = GridProfile::Classic;

    bool IsValidForExport() const { return IsRigValid(); }
    bool IsRigValid() const {
        return total_shell_voxels > 0 &&
               equipment_voxels <= kEquipmentBudget &&
               total_shell_voxels - equipment_voxels <= (grid==GridProfile::Hero ? kHeroBudget : kMaxCharacterShellVoxels) &&
               valid_joints == required_joints &&
               joint_bridge_count == 0 &&
               (allow_floating_voxels || orphan_voxel_count == 0);
    }
};

struct VoxImportOptions {
    bool convert_z_up_to_opengl_y_up = true;
    bool ground_to_y_zero = true;
    bool center_xz = true;
    bool normalize_height_to_default = false; // If true, scales height to 70 voxels
    uint16_t target_height_voxels = kDefaultHumanHeightVoxels;
};

struct StudioProject {
    bool runtimePreview=false;
    std::string schema_version = "0.5.0";
    std::string asset_name = "Untitled_Character";
    std::string asset_category = "full_character"; // full_character, parent_preset, modular_part
    BaseAssetSource base_source = BaseAssetSource::ProceduralPlaceholder;
    std::optional<std::string> imported_source_path;
    uint16_t height_voxels = kDefaultHumanHeightVoxels;
    bool allow_floating_voxels = false;
    std::vector<VoxelMaterialDef> material_lut;
    std::vector<NamedSocket> sockets;
    std::unordered_map<std::string, std::string> attached_modular_parts; // socket_id -> part_id
    std::vector<VoxelLayer> layers;
    size_t activeSculpt=0; // Ordinal among sculpt layers, independent of equipment insertion.
    std::set<Vec3i> selection;
    size_t sculptIndex() const {
        size_t n=0;
        for (size_t i=0;i<layers.size();++i)
            if (layers[i].kind==VoxelLayerKind::CustomSculpt && n++==activeSculpt) return i;
        return layers.size();
    }
    bool selected(Vec3i c) const { return selection.empty() || selection.contains(c); }
    RigIntegrityReport integrity;
    GridProfile grid = GridProfile::Classic;
    int clearance=2, widthAdjustment=0;
    SocketOffsets offsets{};
    bool isPiece() const { return grid==GridProfile::Hero && asset_category=="modular_part"; }
    uint32_t equipmentCells() const {
        uint32_t count=0;
        if (grid==GridProfile::Hero) for (auto& l:layers)
            if (l.kind==VoxelLayerKind::ModularOutfit)
                for (auto& b:l.bricks) count+=b.occupied_count;
        return count;
    }
    size_t equipmentStorage() const {
        size_t count=0;
        if (grid==GridProfile::Hero) for (auto& l:layers) if (l.kind==VoxelLayerKind::ModularOutfit) {
            if (l.source) count+=l.source->bodyCells();
            else for (auto& b:l.bricks) count+=b.occupied_count;
        }
        return count;
    }
    uint32_t bodyCells() const { return integrity.total_shell_voxels-equipmentCells(); }
    float voxelMeters() const { return grid==GridProfile::Hero ? kHeroVoxelMeters : kBaseVoxelSizeMeters; }
    uint32_t shellBudget() const { return isPiece() ? kEquipmentBudget : bodyBudget(); }
    uint32_t bodyBudget() const { return grid==GridProfile::Hero ? kHeroBudget : kMaxCharacterShellVoxels; }
};

struct LodPreview {
    float meters_per_voxel;
    float framing_height_m;
    std::map<Vec3i,PackedVoxel> cells;
};

LodPreview BuildLodPreview(const StudioProject&, LodTier);

// A posed mesh has a second rigid layer. Its plugs can share a bind-space
// coordinate with the opposite segment. Transform both layers with the same
// rig, deriving ground contact from the authored shell only.
struct ArticulatedLod {
    LodPreview shell;
    std::map<Vec3i,PackedVoxel> joints;
};
ArticulatedLod BuildArticulatedLod(const StudioProject&,LodTier);

// Sagittal rigid transforms in native Hero cell units. No authored data changes.
struct PoseTransform {
    float cosine=1, sine=0;
    Vec3f translation{};
    Vec3f Apply(Vec3f p) const {
        return {p.x+translation.x,cosine*p.y-sine*p.z+translation.y,
                sine*p.y+cosine*p.z+translation.z};
    }
};
using HeroPose=std::array<PoseTransform,kStandardRigJointCount>;
HeroPose InspectHeroPose(const LodPreview&,ViewportPose);
struct PoseFit {
    size_t gear{}, restBlocked{}, newClips{};
    bool complete=true;
};
PoseFit InspectHeroFit(const StudioProject&,ViewportPose);
void AddInspectionCaps(LodPreview&);
void AddInspectionCaps(LodPreview&,const StudioProject&,LodTier);

// Command Pattern Interface for uniform Undo/Redo across all studio tools
class IStudioCommand {
public:
    virtual ~IStudioCommand() = default;
    virtual const char* GetLabel() const = 0;
    virtual void Execute(StudioProject& project) = 0;
    virtual void Undo(StudioProject& project) = 0;
};

struct CellVolume {
    Vec3i low, high; // Half-open cell coordinates
    bool contains(Vec3i p) const {
        return p.x>=low.x && p.x<high.x && p.y>=low.y && p.y<high.y && p.z>=low.z && p.z<high.z;
    }
};
struct StrokeFeedback {
    std::set<Vec3i> rejected;
    std::string reason;
};

struct CellHit {
    Vec3i position, adjacent;
    bool operator==(const CellHit&) const = default;
};

using VisibilityTest = std::function<bool(CellHit)>;
constexpr size_t kFillLimit=4096;
enum class StackAction { Create, Activate, Rename, Duplicate, Raise, Lower, Delete };
enum class LayerAction { Visibility, Lock, Clear };

class StudioCore;
enum class Slot;

enum class HeroFinish { Gold, Coral, Teal, Violet, Ice, Ember };
struct HeroFinishDef { const char* key; std::array<float,3> rgb; };
inline constexpr std::array<HeroFinishDef,6> kHeroFinishes{{
    {"meridian_trim",{1,.63f,.2f}}, {"meridian_trim",{1,.12f,.25f}},
    {"meridian_blue",{.055f,.36f,.46f}}, {"meridian_blue",{.36f,.16f,.62f}},
    {"meridian_light",{.14f,.94f,1}}, {"meridian_light",{1,.33f,.04f}}
}};

class CommandHistory {
    std::vector<std::unique_ptr<IStudioCommand>> done, undone;
    bool dirty=false;
    void Commit(StudioProject&,std::unique_ptr<IStudioCommand>);
public:
    bool Dirty() const { return dirty; }
    void MarkUnsaved() { dirty=true; }
    void MarkSaved() { dirty=false; }
    static std::vector<Vec3i> Preview(const StudioProject&, CellHit, const SculptBrushState&);
    static std::vector<Vec3i> PreviewStroke(const StudioProject&,std::span<const CellHit>,
                                            const SculptBrushState&,const VisibilityTest& visible={},
                                            StrokeFeedback* feedback=nullptr);
    bool ApplyStroke(StudioProject&,std::span<const CellHit>,const SculptBrushState&,
                     const VisibilityTest& visible={});
    static std::vector<Vec3i> PreviewFill(const StudioProject&,CellHit,const SculptBrushState&,
                                           const VisibilityTest&,StrokeFeedback&);
    bool Fill(StudioProject&,CellHit,const SculptBrushState&,const VisibilityTest& visible={});
    bool Apply(StudioProject&, CellHit, const SculptBrushState&);
    bool Apply(StudioProject&, CellHit, SculptTool);
    bool SetHeroFinish(StudioProject&,HeroFinish);
    void ReplaceDraft(StudioProject&,StudioProject);
    bool WearChest(StudioCore&,StudioProject&,const StudioProject&);
    bool AddHeroSample(StudioProject&);
    bool Stack(StudioProject&,size_t,StackAction,std::string name={});
    bool Select(StudioProject&,std::set<Vec3i>);
    bool SelectLayer(StudioProject&,size_t);
    bool EditLayer(StudioProject&, size_t index, LayerAction);
    // Add copies the finish and assigns a fresh local ID. Returns the selected index.
    int AddMaterial(StudioProject&,VoxelMaterialDef);
    size_t CleanMaterials(StudioProject&);
    bool EditMaterial(StudioProject&,const VoxelMaterialDef&);
    bool Equip(StudioCore&,StudioProject&,Slot,int variant,bool wholeSet=false);
    int MakeUnique(StudioCore&,StudioProject&,Vec3i);
    size_t UndoCount() const { return done.size(); }
    size_t RedoCount() const { return undone.size(); }
    const char* NextLabel(bool undo) const {
        auto& commands=undo ? done : undone;
        return commands.empty() ? "" : commands.back()->GetLabel();
    }
    bool Undo(StudioProject&);
    bool Redo(StudioProject&);
};

std::vector<VoxelMaterialDef> LoadMaterialPresets(const std::string& path);
int AvailableMaterials(const StudioProject&);

enum class Slot { Head, Hair, Chest, Arms, Legs, Back, Offhand, MainHand, Count };
struct SlotDef {
    const char *label, *socket, *first, *second;
    uint8_t bone;
    Vec3i restOffset;
};
inline constexpr std::array<SlotDef, size_t(Slot::Count)> kSlots{{
    {"Headwear","socket_head","Solar crown","Tide circlet",6,{0,10,0}},
    {"Hair","socket_hair","Copper bob","Ink braid",6,{0,10,0}},
    {"Chest","socket_chest","Sun plate","Dusk vest",4,{0,-2,5}},
    {"Arms","socket_shoulder_l","Sun guards","Dusk cuffs",8,{0,2,0}},
    {"Legs","socket_legs","Sun greaves","Dusk boots",1,{}},
    {"Back","socket_back","Dawn wings","Dusk cape",23,{0,0,-5}},
    {"Offhand","socket_hand_off","Kite shield","Moon disc",10,{0,-3,1}},
    {"Main hand","socket_hand_main","Sun blade","Star staff",14,{0,-3,1}}
}};

inline std::string CraftedId(Slot slot) {
    return "crafted_"+std::string(kSlots.at(size_t(slot)).socket).substr(sizeof("socket_")-1);
}

enum class HeadItem { None, Crown, Circlet, Unsupported };

struct EquipmentFit {
    // Reserved only in a transient piece preview. Piece palettes end at 32.
    static constexpr uint8_t bodyGuide=33, penetration=34, gearGuide=35, overlap=36;
    int shared{};
    std::array<int,kSlots.size()> bySlot{};
    static bool pickable(const StudioProject& project,uint8_t material) {
        return !project.isPiece() || (material!=bodyGuide && material!=gearGuide);
    }
};

// Pure C++20 Core API (zero OpenGL / GLFW / RmlUi headers)
struct HeroBase {
    std::string name="Hero Mannequin";
    int chest=100, waist=100, hips=100;
    void Validate() const;
    bool operator==(const HeroBase&) const = default;
};

class StudioCore {
public:
    // 0 is empty, 1 and 2 select the catalog variants, 3 indicates unavailable.
    static Slot PieceSlot(const StudioProject&);
    static CellVolume PieceVolume(Slot,int side=0);
    static bool PieceCell(Slot,Vec3i,uint8_t bone);
    StudioProject CreatePiece(const StudioProject&,Slot,int clearance=2,int width=0,bool blank=false);
    StudioProject EditEquipped(const StudioProject&,Slot);
    StudioProject CreateChest(const StudioProject&,int clearance,int width,bool blank=false);
    bool MovePiece(StudioProject&,Vec3i delta,int side=0,bool reset=false,const StudioProject* alignTo=nullptr);
    bool MoveChest(StudioProject&,int delta,const StudioProject* alignTo=nullptr);
    static StudioProject ExtractSelection(const StudioProject&,Slot);
    bool FitChest(const StudioProject& hero,const StudioProject& piece,StudioProject& result,bool ghost,int& clips,
                  EquipmentFit* report=nullptr,bool conflictsOnly=false);
    bool AttachChest(StudioProject&,const StudioProject&);
    static RigIntegrityReport ValidateRig(const StudioProject&);
    static int Equipped(const StudioProject&, Slot);
    bool Equip(StudioProject&, Slot, int variant);
    // Resolve the top visible layer. A unique edit duplicates the shared LUT entry.
    int MaterialAt(StudioProject&, Vec3i position, bool unique);
    static HeadItem GetHeadItem(const StudioProject& project);
    bool SetHeadItem(StudioProject& project, HeadItem item);
    StudioProject CreateHeroProject(const HeroBase& base={});
    bool SaveHeroBase(const HeroBase&,const std::string& path) const;
    bool LoadHeroBase(const std::string& path,HeroBase&) const;
    StudioProject CreateDefaultPlaceholderProject(uint16_t height_voxels = kDefaultHumanHeightVoxels);
    StudioProject ImportPieceVox(const StudioProject&,Slot,const std::string&,int yawTurns=0);
    bool ImportVoxIntoProject(const std::string& vox_path, const VoxImportOptions& options, StudioProject& out_project);
    bool ExportLayerJson(const StudioProject&, size_t index, size_t socket, const std::string& path) const;
    bool ExportPair(const StudioProject&, const std::string& wolchar_path) const;
    bool LoadRuntime(const std::string& wolchar_path, StudioProject& out) const;
    bool SaveProjectJson(const StudioProject& project, const std::string& json_path) const;
    bool LoadProjectJson(const std::string& json_path, StudioProject& out_project) const;
    const std::string& LastError() const { return last_error; }

private:
    struct FitCache;
    std::shared_ptr<const FitCache> fitCache;
    mutable std::string last_error;
};

} // namespace wol::studio
