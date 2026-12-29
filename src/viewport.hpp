#pragma once
#include "studio_viewport_interface.hpp"
#include <filesystem>

namespace wol::studio {

struct Ruler {
    float x, top, bottom; // framebuffer pixels
};

class WorkstationViewport : public IStudioViewport {
public:
    virtual Ruler Measure() const = 0;
    virtual float FramingHeight() const = 0;
};

std::unique_ptr<WorkstationViewport> makeViewport(std::filesystem::path shaderDirectory);
} // namespace wol::studio
