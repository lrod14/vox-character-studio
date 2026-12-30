#pragma once
#include "viewport.hpp"
#include <RmlUi/Core.h>
#include <functional>

namespace wol::studio {
struct ViewControls {
    bool ruler = true, edges = false, spin = false;
    int focus = 0;
    int slot = 0, selection = 1;
    bool details = false;
};

class StudioUI {
public:
    void Initialize(Rml::Context& context, const std::string& file,
                    std::function<void(std::string)> dispatch);
    void Project(const StudioProject& project, std::string status);
    void Status(std::string message);
    void Controls(const ViewControls& controls);
    void PositionRuler(Ruler r, float dp, int height);
    void Fps(int value);

private:
    Rml::DataModelHandle model;
    Rml::ElementDocument* doc{};
    ViewControls controls;
    std::string name, source, count, meters, units, percent = "0%", status;
    int sockets{}, materials{}, fps{}, equipped{};
    std::vector<std::string> swatches, worn;
    std::array<int,kSlots.size()> variants{};
    std::string first, second, anchor;
};
} // namespace wol::studio
