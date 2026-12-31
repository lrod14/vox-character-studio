#pragma once
#include "studio_viewport_interface.hpp"
#include <filesystem>

namespace wol::studio {

struct Ruler {
    float x, top, bottom; // framebuffer pixels
};

class WorkstationViewport : public IStudioViewport {
public:
    virtual void Pan(CameraOrbitState&,float dx,float dy,int windowHeight) const = 0;
    virtual void UpdateMaterial(const VoxelMaterialDef&) = 0;
    virtual std::optional<CellHit> PickCell(float u, float v,bool reference=false) const = 0;
    virtual std::span<const Vec3i> PickableCells() const = 0;
    virtual bool Visible(CellHit face) const = 0;
    virtual float SampleStep() const = 0;
    virtual Ruler Measure() const = 0;
    virtual float FramingHeight() const = 0;
};

std::unique_ptr<WorkstationViewport> makeViewport(std::filesystem::path shaderDirectory);
} // namespace wol::studio
