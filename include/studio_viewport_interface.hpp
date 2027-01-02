#pragma once

#include "voxel_character_studio.hpp"
#include <cstdint>

namespace wol::studio {

enum class StudioBackdrop { Environment, Matte, Soft };

struct StudioViewportState {
    ViewportEnvironment environment = ViewportEnvironment::StarrySpace;
    float lightYawDegrees = 0;
    float lightLift = 0; // -1 near the horizon, 0 preset, +1 nearly overhead
    ViewportPose pose = ViewportPose::TPose;
    LodTier preview_lod = LodTier::Lod0_2_5cm;
    bool animation_playing = false;
    bool show_voxel_edges = false;
    bool bloom = true;
    StudioBackdrop backdrop = StudioBackdrop::Environment;
    bool show_scale_ruler = true;
    bool show_rig_joints = false;
    bool show_bones=false, show_bounds=false;
    bool show_sockets = false;
    std::optional<CellVolume> volume;
    std::string zoom_preset = "Full Body"; // Full Body, Face, Torso
};

struct CameraOrbitState {
    float yaw_deg = 0.0f;      // 0 deg looks from +Z toward origin (character front)
    float pitch_deg = 8.0f;
    float distance_m = 2.8f;
    Vec3f target_m{0.0f, 0.90f, 0.0f};
    bool orthographic=false;
};

// Abstract renderer interface:
// - Implemented with OpenGL 4.6 Core (DSA + Compute) in StandaloneHost
// - Replaced by world-of-legend's native renderer when embedded in-engine
class IStudioViewport {
public:
    virtual ~IStudioViewport() = default;

    virtual bool Initialize(uint32_t width, uint32_t height) = 0;
    virtual void Resize(uint32_t width, uint32_t height) = 0;
    virtual void UploadProjectVoxels(const StudioProject& project, LodTier active_lod, ViewportPose pose=ViewportPose::TPose) = 0;
    virtual void SetViewportState(const StudioViewportState& state) = 0;
    virtual void SetCamera(const CameraOrbitState& camera) = 0;
    virtual void SetBrushPreview(const SculptBrushState& brush, const std::vector<Vec3i>& cells,
                                 const std::set<Vec3i>& rejected={}) = 0;
    virtual void RenderFrame(float delta_seconds) = 0;
    virtual void Shutdown() = 0;
};

} // namespace wol::studio
