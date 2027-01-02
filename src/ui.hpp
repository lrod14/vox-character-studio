#pragma once
#include "viewport.hpp"
#include "library.hpp"
#include <RmlUi/Core.h>
#include <functional>

namespace wol::studio {
struct ViewControls {
    bool ghost=true, conflicts=false;
    int shared=0;
    std::string fitSlots;
    int equipmentSide=0, projected=0;
    bool replacing=false, targetLocked=false, pairedMirror=true;
    int clips=0, bodyCount=0;
    bool previewOpen=false, bones=true, pivots=true, mounts=true, bounds=false;
    bool layersOpen = false, rigOpen = false;
    int layer = 0, socket = 0;
    int tool = 0, strokeMode = 0;
    bool ruler = true, edges = false, spin = false, bloom = true;
    int brushSize = 1, shape = 0;
    bool mirror = false;
    int lod = 0, pose=0;
    int focus = 0;
    int slot = 0, selection = 1;
    int panel = 0, environment = 5;
};

class StudioUI {
public:
    void Initialize(Rml::Context& context, const std::string& file,
                    std::function<void(std::string)> dispatch);
    void Project(const StudioProject& project, std::string status);
    struct Recent { std::string file,folder,path; };
    std::vector<Recent> recent;
    std::string parkedTitle, exportMessage;
    bool home=false, exporting=false, exported=false;
    bool Dialog() const { return home || exporting || settings; }
    void RefreshDialog() { model.DirtyAllVariables(); }
    EquipmentLibrary library;
    void KitReady() { kitReady=true; model.DirtyVariable("kitready"); }
    bool creating=false, settings=false, hints=true, telemetry=false;
    std::string preferenceNotice;
    HeroBase base, proportions;
    int baseView=0, heroChoice=-1, direction=-1;
    std::vector<LibraryCard> heroes;
    bool viewing=false,statsOpen=false,moreLights=false;
    std::vector<int> featured;
    bool colorOpen=true,stackOpen=true, cameraOpen=true;
    int baseCells=0;
    std::string baseNotice;
    void RefreshBase() { proportions=base; model.DirtyAllVariables(); }
    std::string assetText;
    void RefreshLibrary() { model.DirtyAllVariables(); }
    std::string layerText;
    int maskCount{};
    std::string renameText, presetName, presetColor="#000000";
    bool BeginPicker(Rml::Element* target,float x,float y);
    bool DragPicker(float x,float y);
    void EndPicker() { picker=nullptr; }
    bool ApplyHex();
    void CancelHex();
    std::string hexText;
    void ShowPreset(const VoxelMaterialDef&);
    void SelectMaterial(const StudioProject&, int index);
    bool ApplySliders(VoxelMaterialDef&);
    void Workspace(bool ortho,bool volume,const std::string& hint);
    void Status(std::string message);
    void Controls(const ViewControls& controls);
    void PositionRuler(Ruler r, float dp, int height);
    void Rig(const RigIntegrityReport*);
    void ShowFit(std::string text) { poseFit=std::move(text); model.DirtyVariable("posefit"); }
    void History(const CommandHistory&, bool parked, bool parent);
    void FrameStats(double fps, bool hidden);

private:
    Rml::DataModelHandle model;
    Rml::ElementDocument* doc{};
    struct LayerRow {
        std::string label;
        int index, kind;
        bool active;
        bool visible, locked;
    };
    std::vector<LayerRow> layers;
    std::vector<std::string> layerStats, socketNames;
    std::string layerStat, socketName, layerType;
    bool selectedSculpt=false;
    int page{}, pages{};
    ViewControls controls;
    bool dirty=false, parkedDirty=false, parentDirty=false, readOnly=false;
    bool hero=false,craft=false,runtime=false;
    int gearCount=0,clearance=0,fitWidth=0;
    std::string moveX,moveY,moveZ;
    std::string spacing, brushWidth, baseSpacing, budget;
    std::string name, source, count, meters, units, percent = "0%", status;
    int joints{}, bridges{}, orphans{}, visibleCells{};
    bool rigBusy=true, rigWarning=false, floating=false, exportReady=false, budgetOk=false;
    int requiredJoints{};
    std::string bridgeZone, rigStatus="Checking rig";
    std::string poseFit;
    int undoCount{}, redoCount{};
    int sockets{}, materials{}, equipped{};
    bool ortho=false,volume=false;
    std::string hint,frameStats;
    bool kitReady=false, slotLocked=false, emptySlots=false, meridian=false;
    std::vector<std::string> swatches, worn, slotNames, kitNames, kitImages, classicImages;
    std::array<bool,kSlots.size()> locks{};
    std::string slotName, kitName, classicFirst, classicSecond;
    std::array<int,kSlots.size()> variants{};
    std::array<int,8> sliders{}, previous{};
    int materialIndex{}, freeCount{}, pageStart{};
    std::vector<std::string> paletteNames, paletteColors;
    std::string materialName, sample, hexError, hueColor, huePos, satPos, valuePos, hsvLabel;
    float hue=0, saturation=0, brightness=1;
    Rml::Element* picker{};
    std::optional<std::array<float,3>> pickedColor;
    void SyncColor(const VoxelMaterialDef&,bool fromPicker=false);
    std::vector<std::string> finishColors;
    std::string gearPercent="0%",paintTarget,sculptTarget;
    std::array<bool,6> finishSelected{};
    std::string first, second, anchor;
};
} // namespace wol::studio
