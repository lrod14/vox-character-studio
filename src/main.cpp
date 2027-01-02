#include "ui.hpp"
#include "library_loader.hpp"
#include "capture_weapon.hpp"
#include "stroke_path.hpp"
#include "windows.hpp"
#include <windows.h>
#include <objbase.h>
#include <glad/glad.h>
#include <RmlUi_Platform_GLFW.h>
#include <RmlUi_Renderer_GL3.h>
#include <shellapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <future>
#include <stdexcept>
#include <utility>

namespace {
using namespace wol::studio;
namespace fs = std::filesystem;
std::ofstream logFile;

struct Platform : SystemInterface_GLFW {
    using SystemInterface_GLFW::SystemInterface_GLFW;
    bool LogMessage(Rml::Log::Type, const Rml::String& text) override {
        logFile << text << std::endl;
        return true;
    }
};

// Stock thumbnails show the available kit, independent of custom gear on the model.
using KitImages=std::array<std::vector<uint8_t>,kSlots.size()*3>;
KitImages renderKit() {
    StudioCore core;
    KitImages images;
    for (bool hero:{true,false}) {
        auto base=hero ? core.CreateHeroProject() : core.CreateDefaultPlaceholderProject();
        for (size_t i=0;i<kSlots.size();++i) for (int variant=1;variant<=(hero ? 1 : 2);++variant) {
            auto dressed=base;
            if (!core.Equip(dressed,Slot(i),variant)) throw std::runtime_error(core.LastError());
            auto layer=std::ranges::find(dressed.layers,std::string("Studio ")+kSlots[i].label,&VoxelLayer::name);
            if (layer==dressed.layers.end()) throw std::runtime_error("Missing kit layer");
            StudioProject isolated;
            isolated.grid=dressed.grid;
            isolated.material_lut=std::move(dressed.material_lut);
            isolated.layers.push_back(std::move(*layer));
            EquipmentLibrary::render(isolated,&images[hero ? i : kSlots.size()+2*i+variant-1],i==size_t(Slot::Arms));
        }
    }
    return images;
}

struct StudioRenderer : RenderInterface_GL3 {
    std::vector<std::vector<uint8_t>> portraits;
    KitImages kit;
    std::future<KitImages> kitJob;
    bool kitRequested=false;
    void pollKit(StudioUI& ui,bool needed) {
        if (needed && !kitRequested) {
            kitRequested=true;
            kitJob=std::async(std::launch::async,renderKit);
        }
        if (kitJob.valid() && kitJob.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {
                kit=kitJob.get();
                ui.KitReady();
            } catch (const std::exception& e) {
                logFile<<"Kit previews: "<<e.what()<<std::endl;
                ui.Status("Kit thumbnails unavailable");
            }
        }
    }
    EquipmentLibrary* library{};
    std::array<std::string,4> sources;
    Rml::TextureHandle LoadTexture(Rml::Vector2i& dims,const Rml::String& source) override {
        for (size_t i=0;i<portraits.size();++i) if (source.ends_with("hero-preview-"+std::to_string(i))) {
            dims={LibraryPage::size,LibraryPage::size};
            return GenerateTexture({portraits[i].data(),portraits[i].size()},dims);
        }
        for (size_t i=0;i<kit.size();++i) if (source.ends_with("kit-preview-"+std::to_string(i))) {
            dims={LibraryPage::size,LibraryPage::size};
            return kit[i].empty() ? 0 : GenerateTexture({kit[i].data(),kit[i].size()},dims);
        }
        if (library) for (int i=0;i<4;++i) if (source.ends_with("studio-thumb-"+std::to_string(i))) {
            sources[i]=source;
            dims={EquipmentLibrary::size,EquipmentLibrary::size};
            auto& data=library->pixels[i];
            return data.empty() ? 0 : GenerateTexture({data.data(),data.size()},dims);
        }
        return RenderInterface_GL3::LoadTexture(dims,source);
    }
    void invalidate() {
        for (auto& source:sources) if (!source.empty()) Rml::ReleaseTexture(source,this);
    }
};

class Workstation {
    StudioCore core;
    std::future<RigIntegrityReport> validation;
    std::future<PoseFit> poseCheck;
    bool fitRequested=false;
    void requestFit() {
        fitRequested=controls.rigOpen && !author && project.grid==GridProfile::Hero;
        if (fitRequested) ui.ShowFit("Checking gear...");
    }
    void pollFit() {
        if (poseCheck.valid()) {
            if (poseCheck.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
            PoseFit fit;
            try { fit=poseCheck.get(); }
            catch (const std::exception&) { fit.complete=false; }
            if (!fitRequested && controls.rigOpen && !author && project.grid==GridProfile::Hero) {
                std::string message=!fit.complete ? "Check incomplete" : !fit.gear ? "No visible gear" :
                    std::to_string(fit.newClips)+" new shell clips / "+std::to_string(fit.restBlocked)+" blocked at rest";
                ui.ShowFit(message);
                if (captureMode) logFile<<"Pose fit "<<controls.pose<<" / "<<message<<std::endl;
            }
        }
        if (fitRequested) {
            fitRequested=false;
            poseCheck=std::async(std::launch::async,InspectHeroFit,project,ViewportPose(controls.pose));
        }
    }
    bool rigDirty=false;
    std::optional<RigIntegrityReport> report;
    std::optional<Vec3i> marker;

    std::optional<CellHit> hover;
    void upload(bool validate=true) {
        hover.reset();
        if (author) {
            StudioProject preview;
            EquipmentFit fit;
            if (!core.FitChest(author->project,project,preview,controls.ghost,controls.clips,
                               &fit,controls.conflicts))
                throw std::runtime_error(core.LastError());
            controls.shared=fit.shared;
            controls.fitSlots.clear();
            for (size_t i=0;i<kSlots.size();++i) if (fit.bySlot[i]) {
                if (!controls.fitSlots.empty()) controls.fitSlots+=", ";
                controls.fitSlots+=std::string(kSlots[i].label)+" ("+std::to_string(fit.bySlot[i])+")";
            }
            if (!controls.shared && !controls.clips) controls.conflicts=false;
            auto& hero=author->project;
            auto slot=core.PieceSlot(project);
            controls.replacing=core.Equipped(hero,slot)==1;
            controls.targetLocked=false;
            controls.projected=int(hero.equipmentStorage()+project.bodyCells());
            if (controls.replacing) for (auto& layer:hero.layers)
                if (layer.kind==VoxelLayerKind::ModularOutfit && layer.name==std::string("Studio ")+kSlots[size_t(slot)].label) {
                    controls.targetLocked=layer.locked;
                    if (layer.source) controls.projected-=layer.source->bodyCells();
                    else for (auto& b:layer.bricks) controls.projected-=b.occupied_count;
                }
            viewport->UploadProjectVoxels(preview,LodTier(controls.lod));
            ui.Controls(controls);
        } else viewport->UploadProjectVoxels(project,LodTier(controls.lod),ViewportPose(controls.pose));
        if (!validate) return;
        requestFit();
        rigDirty=true;
        report.reset();
        marker.reset();
        ui.Rig(nullptr);
    }

    void pollRig() {
        if (validation.valid()) {
            if (validation.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
            auto result=validation.get();
            if (!rigDirty) {
                report=std::move(result);
                ui.Rig(&*report);
            }
        }
        // At most one worker. Coalesce rapid edits and discard stale results.
        if (rigDirty) {
            rigDirty=false;
            validation=std::async(std::launch::async,StudioCore::ValidateRig,project);
        }
    }
    CommandHistory history;
    SculptBrushState brush{SculptTool::AddBrush,1,BrushShape::Cube,false};
    StudioProject project;
    struct Session {
        StudioProject project;
        CommandHistory history;
        SculptBrushState brush;
        ViewControls controls;
        CameraOrbitState camera;
        int material;
        VoxelMaterialDef original;
    };
    std::optional<Session> parked,author;
    StudioUI ui;
    std::unique_ptr<WorkstationViewport> viewport;
    StudioViewportState state;
    CameraOrbitState camera;
    ViewControls controls;
    GLFWwindow* window;
    Rml::Context* context;
    bool dragging{}, panning{}, movingLight{}, captureMode{};
    bool screenshot{};
    std::vector<VoxelMaterialDef> presets;
    int presetIndex=0;
    int materialIndex=0;
    VoxelMaterialDef original;
    std::optional<VoxelMaterialDef> previewMaterial;

    fs::path preferences, recentFile, captureExport;
    std::vector<fs::path> recent;
    void refreshRecent() {
        ui.recent.clear();
        for (auto& file:recent) {
            auto folder=desktop::utf8(file.parent_path());
            // Trim at UTF-8 boundaries, preserving the most specific part.
            size_t start=folder.size();
            for (int n=0;start && n<24;++n) {
                --start;
                while (start && (folder[start]&0xc0)==0x80) --start;
            }
            if (start) folder="..."+folder.substr(start);
            ui.recent.push_back({desktop::utf8(file.filename()),folder,desktop::utf8(file)});
        }
        ui.RefreshDialog();
    }
    void readRecent() {
        recent.clear();
        std::ifstream input(recentFile);
        std::string line;
        while (recent.size()<4 && std::getline(input,line)) {
            try {
                auto file=fs::u8path(line);
                auto ext=file.extension();
                if (file.is_absolute() && (!_wcsicmp(ext.c_str(),L".json") || !_wcsicmp(ext.c_str(),L".wolchar")))
                    recent.push_back(std::move(file));
            } catch (const std::exception&) { /* Ignore a damaged local entry. */ }
        }
        refreshRecent();
    }
    void remember(fs::path file) {
        if (recentFile.empty()) return;
        std::error_code ec;
        file=fs::absolute(file,ec);
        if (ec) return;
        std::erase_if(recent,[&](auto& other){return !_wcsicmp(file.c_str(),other.c_str());});
        recent.insert(recent.begin(),std::move(file));
        if (recent.size()>4) recent.pop_back();
        refreshRecent();
        fs::create_directories(recentFile.parent_path(),ec);
        if (ec) return;
        auto temp=recentFile;
        temp+=L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
        std::ofstream stream(temp);
        for (auto& path:recent) stream<<desktop::utf8(path)<<'\n';
        stream.close();
        if (!stream || !MoveFileExW(temp.c_str(),recentFile.c_str(),MOVEFILE_REPLACE_EXISTING))
            fs::remove(temp,ec);
    }

    void leaveFocus() {
        dragging=panning=movingLight=false;
        path.reset();
        hover.reset();
        ui.EndPicker();
        if (auto* focused=context->GetFocusElement()) focused->Blur();
    }

    void projectScreen(bool home,bool exporting) {
        leaveFocus();
        ui.home=home;
        ui.exporting=exporting;
        ui.parkedTitle=parked ? parked->project.asset_name : "";
        ui.exported=false;
        ui.exportMessage.clear();
        ui.RefreshDialog();
    }

    void publishPair(const fs::path& file) {
        if (file.empty()) return;
        if (bundled(file)) {
            ui.exportMessage="Choose a folder outside the bundled presets";
            return ui.RefreshDialog();
        }
        ui.exported=core.ExportPair(project,desktop::utf8(file));
        if (ui.exported) {
            auto json=file;
            json.replace_extension(".json");
            remember(json);
            ui.exportMessage="Verified four LODs. Saved "+desktop::utf8(json.filename())+" and "+desktop::utf8(file.filename());
            ui.Status("Exported JSON and WOLC");
        } else ui.exportMessage=core.LastError();
        ui.RefreshDialog();
    }
    bool preference(const wchar_t* key, bool fallback) const {
        return preferences.empty() ? fallback :
            GetPrivateProfileIntW(L"Studio",key,fallback,preferences.c_str())!=0;
    }
    void displayDefaults() {
        controls.bloom=preference(L"Bloom",true);
        controls.edges=preference(L"Edges",false);
        controls.ruler=preference(L"Ruler",true);
    }
    void changePreference(const std::string& action) {
        auto toggle=[&](const wchar_t* key,bool& value) {
            value=!value;
            std::error_code ec;
            if (!preferences.empty()) fs::create_directories(preferences.parent_path(),ec);
            bool saved=!preferences.empty() && !ec &&
                WritePrivateProfileStringW(L"Studio",key,value ? L"1" : L"0",preferences.c_str());
            ui.preferenceNotice=saved ? "Saved on this PC" : "Session only / could not save preferences";
        };
        if (action=="prefbloom") toggle(L"Bloom",controls.bloom);
        if (action=="prefedges") toggle(L"Edges",controls.edges);
        if (action=="prefruler") toggle(L"Ruler",controls.ruler);
        if (action=="prefhints") toggle(L"Hints",ui.hints);
        if (action=="prefstats") toggle(L"Telemetry",ui.telemetry);
        ui.Controls(controls);
    }

    bool inspecting() const { return project.runtimePreview || controls.lod || controls.rigOpen || controls.previewOpen; }

    void updateSliders(bool finish) {
        if (inspecting()) {
            auto ignored=project.material_lut.at(materialIndex);
            if (ui.ApplySliders(ignored)) ui.SelectMaterial(project,materialIndex);
            return;
        }
        auto value=previewMaterial ? *previewMaterial : project.material_lut.at(materialIndex);
        if (ui.ApplySliders(value)) {
            previewMaterial=value;
            viewport->UpdateMaterial(value);
            ui.Status("Updated "+value.display_name);
        }
        if (finish && previewMaterial) {
            history.EditMaterial(project,*previewMaterial);
            previewMaterial.reset();
        }
    }
    void selectMaterial(int i) {
        materialIndex=i;
        original=project.material_lut.at(i);
        brush.active_material_id=original.id;
        ui.SelectMaterial(project,i);
    }
    double lastX{}, lastY{};
    std::optional<BrushPath> path;
    VisibilityTest visible=[this](CellHit face){return viewport->Visible(face);};
    bool previewDirty=false, showVolume=true;
    std::string brushHint;

    void previewStroke(std::span<const CellHit> hits) {
        StrokeFeedback feedback;
        auto cells=controls.strokeMode==2 && !hits.empty() ?
            history.PreviewFill(project,hits.front(),brush,visible,feedback) :
            history.PreviewStroke(project,hits,brush,visible,&feedback);
        viewport->SetBrushPreview(brush,cells,feedback.rejected);
        brushHint=feedback.rejected.empty() ? "" :
            std::to_string(feedback.rejected.size())+" rejected / "+feedback.reason;
    }
    void frameCell(Vec3i c) {
        auto s=project.voxelMeters();
        camera.target_m={(c.x+.5f)*s,(c.y+.5f)*s,(c.z+.5f)*s};
        camera.distance_m=std::min(camera.distance_m,64*s);
        controls.focus=-1;
        controls.spin=false;
        ui.Controls(controls);
    }
    void frameVolume() {
        auto [a,b]=core.PieceVolume(Slot(controls.slot),controls.equipmentSide);
        float s=project.voxelMeters();
        camera.target_m={(a.x+b.x)*s/2,(a.y+b.y)*s/2,(a.z+b.z)*s/2};
        camera.distance_m=3.3f*s*std::max({b.x-a.x,b.y-a.y,b.z-a.z});
        camera.orthographic=true;
        camera.yaw_deg=-24;
        camera.pitch_deg=14;
        showVolume=true;
        controls.spin=false;
        ui.Controls(controls);
    }

    void extendStroke(double x,double y) {
        int w,h;
        glfwGetWindowSize(window,&w,&h);
        if (!w || !h || x<0 || y<0 || x>=w || y>=h || context->IsMouseInteracting()) {
            path->stopped=true;
            return;
        }
        auto previous=path->hits.size();
        path->extend(x,y,viewport->SampleStep(),controls.strokeMode==1,
                     [&](double px,double py){return viewport->PickCell(float(px/w),float(py/h));});
        previewDirty|=controls.strokeMode==1 || previous!=path->hits.size();
    }

    void finishStroke() {
        auto stroke=std::exchange(path,std::nullopt);
        if (!stroke) return;
        if (history.ApplyStroke(project,stroke->hits,brush,visible))
            refreshSculpt(stroke->stopped ? "Stroke stopped at edge" : "Stroke applied / Ctrl + Z to undo");
        else ui.Status("No change. Check surface, symmetry, material, locks and cell budget.");
    }
    std::string pending;
    fs::path dropped;

    static Workstation& app(GLFWwindow* w) {
        return *static_cast<Workstation*>(glfwGetWindowUserPointer(w));
    }

    void focus(int index) {
        controls.focus = index;
        marker.reset();
        camera.target_m.x=camera.target_m.z=0;
        auto height = project.height_voxels*project.voxelMeters();
        // Leave room for swapping headwear without moving the camera on equip.
        bool headwear = core.GetHeadItem(project) != HeadItem::Unsupported;
        camera.target_m.y = height * (index == 0 ? .485f : index == 1 ? .665f : headwear ? .918f : .91f);
        camera.distance_m = index == 0 ? viewport->FramingHeight()*3.14f :
                            height * (index == 1 ? 1.33f : headwear ? .81f : .71f);
        ui.Controls(controls);
    }

    void reset() {
        camera = {};
        camera.yaw_deg = -18;
        camera.pitch_deg = 5;
        controls.spin = false;
        focus(0);
    }

    void replace(StudioProject next, const std::string& status) {
        history={};
        int environment=controls.environment;
        controls={};
        controls.environment=environment;
        displayDefaults();
        brush={SculptTool::AddBrush,1,BrushShape::Cube,false};
        previewMaterial.reset();
        project = std::move(next);
        controls.slot = 0;
        selectLayer(int(project.sculptIndex()));
        controls.socket=0;
        controls.panel = project.isPiece() ? 3 : 1;
        selectMaterial(0);
        controls.selection = core.GetHeadItem(project)==HeadItem::Circlet ? 2 : 1;
        upload();
        ui.Project(project,status);
        reset();
    }

    void load(const fs::path& path, bool import, bool prompt) {
        StudioProject next;
        bool ok;
        bool runtime=!_wcsicmp(path.extension().c_str(),L".wolchar");
        if (import) {
            VoxImportOptions options;
            if (prompt) {
                auto normalized = desktop::chooseScale(window);
                if (!normalized) return;
                options.normalize_height_to_default = *normalized;
            }
            ok = core.ImportVoxIntoProject(desktop::utf8(path),options,next);
        } else {
            ok = runtime ? core.LoadRuntime(desktop::utf8(path),next) : core.LoadProjectJson(desktop::utf8(path),next);
        }
        if (!ok) {
            if (captureMode) throw std::runtime_error(core.LastError());
            desktop::error(window, core.LastError());
            return;
        }
        if (next.isPiece()) {
            if (ui.home && (project.runtimePreview || project.grid!=GridProfile::Hero)) projectScreen(false,false);
            if (project.runtimePreview) return ui.Status("Open editable Hero JSON before loading a piece");
            if (project.grid!=GridProfile::Hero) return ui.Status("Switch to Hero before opening an equipment piece");
            if (ui.home) projectScreen(false,false);
            return beginCraft(std::move(next));
        }
        if (author) return ui.Status("Return to Hero before opening another character");
        if (!prepareReplacement(next.grid)) return;
        if (ui.home) projectScreen(false,false);
        if (!import) remember(path);
        replace(std::move(next),import ? "Model imported" : runtime ? "Runtime base loaded - open JSON for editable layers" : "Project opened");
    }

    std::optional<CellHit> pick() const {
        int w,h;
        glfwGetWindowSize(window,&w,&h);
        if (!w || !h || lastX<0 || lastY<0 || lastX>=w || lastY>=h) return {};
        return viewport->PickCell(float(lastX/w),float(lastY/h));
    }

    void selectLayer(int index) {
        controls.layer=std::clamp(index,0,int(project.layers.size())-1);
        auto& l=project.layers[controls.layer];
        ui.layerText=l.name;
        for (auto& slot:kSlots) if (l.name==std::string("Studio ")+slot.label) {
            auto it=std::ranges::find(project.sockets,slot.socket,&NamedSocket::socket_id);
            if (it!=project.sockets.end()) controls.socket=int(it-project.sockets.begin());
        }
    }

    void refreshSculpt(const std::string& message) {
        if (controls.layer>=int(project.layers.size())) selectLayer(int(project.layers.size())-1);
        upload();
        ui.Project(project,message);
    }

    void toggleGrid() {
        auto next=std::move(parked);
        bool hero=project.grid==GridProfile::Classic;
        parked.emplace(Session{std::move(project),std::move(history),brush,controls,camera,materialIndex,original});
        if (!next) {
            replace(hero ? core.CreateHeroProject() : core.CreateDefaultPlaceholderProject(),
                    hero ? "New Hero" : "New Classic");
            return;
        }
        project=std::move(next->project);
        history=std::move(next->history);
        brush=next->brush;
        controls=next->controls;
        displayDefaults();
        camera=next->camera;
        original=next->original;
        materialIndex=next->material;
        ui.SelectMaterial(project,materialIndex);
        upload();
        ui.Project(project,hero ? "Hero restored" : "Classic restored");
        ui.Controls(controls);
    }

    bool prepareReplacement(GridProfile target) {
        bool switching=target!=project.grid;
        bool dirty=switching ? parked && parked->history.Dirty() : history.Dirty();
        if (dirty && captureMode) return false; // Hidden checks model declining replacement.
        if (dirty && !desktop::confirmDiscard(window,target==GridProfile::Hero ?
            L"Discard unsaved Hero edits and replace that project?" :
            L"Discard unsaved Classic edits and replace that project?")) return false;
        if (switching) toggleGrid();
        return true;
    }

    void pieceView(float angle) {
        if (!author) { focus(0); camera.yaw_deg=angle; return; }
        Vec3i lo{400,400,400},hi{-400,-400,-400};
        for (auto p:viewport->PickableCells()) {
            if (controls.equipmentSide && controls.equipmentSide!=(p.x<0 ? -1 : 1)) continue;
            lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
            hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
        }
        if (hi.y<lo.y) return;
        float scale=kHeroVoxelMeters;
        camera.target_m={(lo.x+hi.x+1)*scale/2,(lo.y+hi.y+1)*scale/2,(lo.z+hi.z+1)*scale/2};
        camera.distance_m=std::max(.55f,scale*std::max({hi.x-lo.x,hi.y-lo.y,hi.z-lo.z})*3.7f);
        camera.pitch_deg=camera.orthographic ? 0.f : 4.f;
        camera.yaw_deg=angle;
        controls.spin=false;
        controls.focus=-1;
        controls.ruler=false;
        ui.Controls(controls);
    }

    void beginCraft(StudioProject piece) {
        auto& hero=author ? author->project : project;
        StudioProject preview;
        int clips=0;
        if (!core.FitChest(hero,piece,preview,false,clips) || !core.MoveChest(piece,0,&hero))
            return ui.Status(core.LastError());
        if (author && history.Dirty() && !desktop::confirmDiscard(window,L"Discard edits to this equipment piece?")) return;
        if (!author) author.emplace(Session{std::move(project),std::move(history),brush,controls,camera,materialIndex,original});
        replace(std::move(piece),"Save piece keeps it independent");
        controls.panel=4;
        controls.bodyCount=int(author->project.bodyCells());
        auto slot=core.PieceSlot(project);
        controls.slot=int(slot);
        controls.mirror=brush.symmetry_x=slot!=Slot::Offhand && slot!=Slot::MainHand;
        selectMaterial(project.material_lut.size()>1 ? 1 : 0);
        pieceView(slot==Slot::Back || slot==Slot::Hair ? 165.f : -18.f);
    }

    void endCraft(bool equip) {
        if (equip && history.Dirty() && !desktop::confirmDiscard(window,
            L"Equip these edits without saving a separate piece file?")) return;
        if (equip && !author->history.WearChest(core,author->project,project))
            return ui.Status(core.LastError());
        if (!equip && history.Dirty() && !desktop::confirmDiscard(window,L"Discard unsaved piece edits and return to Hero?")) return;
        int slot=controls.slot;
        project=std::move(author->project);
        history=std::move(author->history);
        controls=author->controls;
        displayDefaults();
        camera=author->camera;
        brush=author->brush;
        original=author->original;
        materialIndex=author->material;
        author.reset();
        if (equip) {
            controls.panel=0;
            controls.slot=slot;
            controls.lod=0;
            controls.layersOpen=controls.rigOpen=false;
            selectMaterial(0);
            reset();
        } else ui.SelectMaterial(project,materialIndex);
        ui.Controls(controls);
        refreshSculpt(equip ? "Piece equipped / Undo restores previous outfit" : "Hero restored");
    }

    void paletteAction(const std::string& action) {
        auto& lut=project.material_lut;
        int index=materialIndex;
        std::string message;
        try {
            if (action=="clean") {
                auto id=lut.at(index).id;
                auto count=history.CleanMaterials(project);
                if (!count) return ui.Status("No unused custom swatches");
                auto it=std::ranges::find(lut,id,&VoxelMaterialDef::id);
                index=it==lut.end() ? 0 : int(it-lut.begin());
                message="Removed "+std::to_string(count)+" unused swatches";
            } else if (action=="rename") {
                auto value=lut.at(index);
                value.display_name=ui.renameText;
                if (!history.EditMaterial(project,value)) return ui.Status("Name unchanged");
                message="Swatch renamed";
            } else {
                VoxelMaterialDef value{0,"","New swatch","mineral"};
                if (action=="duplicate") {
                    value=lut.at(index);
                    if (value.display_name.size()<=123) value.display_name+=" copy";
                } else if (action=="addpreset") {
                    if (presets.empty()) return ui.Status("Bundled material palette unavailable");
                    value=presets.at(presetIndex);
                }
                index=history.AddMaterial(project,value);
                message="Added "+value.display_name+" / Use Sculpt > Paint";
            }
        } catch (const std::exception& e) { return ui.Status(e.what()); }
        selectMaterial(index);
        ui.Project(project,message);
        if (action!="clean") viewport->UpdateMaterial(lut.at(index));
    }

    std::optional<StudioProject> candidate;
    CameraOrbitState previewCamera;
    fs::path voxFile;
    StudioRenderer* thumbnails{};

    void clearCandidate() {
        auto& lib=ui.library;
        if (candidate) upload(false);
        candidate.reset();
        lib.selected=lib.importing=false;
        lib.highlight=-1;
        lib.title="Select equipment";
        lib.mount=kSlots.at(controls.slot).label;
    }

    void previewPiece(StudioProject next,bool imported,int turns=0) {
        StudioProject preview;
        int clips=0;
        EquipmentFit fit;
        if (!core.MoveChest(next,0,&project) || !core.FitChest(project,next,preview,true,clips,&fit))
            throw std::runtime_error(core.LastError());
        auto dimensions=EquipmentLibrary::render(next);
        auto& lib=ui.library;
        lib.dimensions=dimensions;
        lib.title=next.asset_name;
        lib.mount=next.sockets.size()>1 ? "Both shoulders" : kSlots.at(size_t(core.PieceSlot(next))).label;
        lib.turns=turns;
        lib.depthLabel=std::format("Z {} cells",next.offsets[0].z);
        lib.orientation=imported ? std::format("Z up to Y up / yaw {} deg",90*turns) : "Saved XYZ placement";
        if (imported && controls.slot==int(Slot::MainHand)) lib.orientation+=" / grip at 1/8 height";
        lib.fit=std::format("{} cells / {} clips / {} shared",groupedCount(next.bodyCells()),groupedCount(clips),groupedCount(fit.shared));
        lib.importing=imported;
        lib.selected=true;
        candidate=std::move(next);
        viewport->UploadProjectVoxels(preview,LodTier{});
        previewCamera={};
        auto cells=viewport->PickableCells();
        Vec3i lo{400,400,400},hi{-400,-400,-400};
        for (auto p:cells) {
            lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
            hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
        }
        previewCamera.target_m={(lo.x+hi.x+1)*kHeroVoxelMeters/2,(lo.y+hi.y+1)*kHeroVoxelMeters/2,(lo.z+hi.z+1)*kHeroVoxelMeters/2};
        previewCamera.distance_m=std::max(.45f,kHeroVoxelMeters*std::max({hi.x-lo.x,hi.y-lo.y,hi.z-lo.z})*4.2f);
        lib.angle=-1;
        previewCamera.yaw_deg=-20;
        previewCamera.pitch_deg=6;
    }

    LibraryLoader libraryLoader;
    bool& loadingPage=ui.library.loadingPage;
    bool& loadingPick=ui.library.loadingPick;

    void pollLibrary() {
        auto& lib=ui.library;
        auto result=libraryLoader.poll();
        if (!result) return;
        if (result->picking) {
            loadingPick=false;
            lib.notice=std::move(result->notice);
            try {
                if (result->piece) previewPiece(std::move(*result->piece),false);
                else clearCandidate();
            } catch (const std::exception& e) {
                clearCandidate();
                lib.notice=e.what();
            }
        } else {
            loadingPage=false;
            static_cast<LibraryPage&>(lib)=std::move(result->page);
            if (lib.notice.empty()) lib.notice=std::move(result->notice);
            thumbnails->invalidate();
        }
        ui.RefreshLibrary();
    }

    void libraryAction(const std::string& action,const fs::path& fixture={}) {
        auto& lib=ui.library;
        if (loadingPick) {
            if (action=="libaccept") return; // Never accept the previous card while switching.
            libraryLoader.cancelRequest();
            loadingPick=false;
            clearCandidate();
        }
        lib.notice.clear();
        try {
            if (action=="libclose" || action=="libcancel") {
                leaveFocus();
                clearCandidate();
                lib.open=action!="libclose";
                if (!lib.open) {
                    libraryLoader.cancel();
                    loadingPage=false;
                }
            } else if (action=="libaccept" && candidate) {
                leaveFocus();
                bool imported=lib.importing;
                auto next=std::move(*candidate);
                clearCandidate();
                lib.open=false;
                libraryLoader.cancel();
                loadingPage=false;
                beginCraft(std::move(next));
                if (author && imported) history.MarkUnsaved();
            } else if (action.starts_with("libpick")) {
                if (loadingPage) return;
                clearCandidate();
                lib.highlight=std::stoi(action.substr(7));
                libraryLoader.pick(lib.paths.at(lib.highlight));
                loadingPick=true;
                lib.notice="Loading piece...";
            } else if (action=="libfile") {
                auto file=captureMode ? fixture : desktop::chooseFile(window,false,false,false,true);
                if (!file.empty()) {
                    clearCandidate();
                    if (loadingPage) {
                        loadingPage=false;
                        lib.summary="Refresh to list pieces";
                    }
                    libraryLoader.pick(file);
                    loadingPick=true;
                    lib.notice="Loading piece...";
                }
            } else if ((action=="libin" || action=="libout") && lib.importing && candidate) {
                auto next=*candidate;
                if (!core.MoveChest(next,action=="libin" ? -5 : 5)) {
                    lib.notice=core.LastError();
                    return ui.RefreshLibrary();
                }
                previewPiece(std::move(next),true,lib.turns);
            } else if (action=="libvox" || (action=="libturn" && lib.importing)) {
                int turns=action=="libturn" ? (lib.turns+1)%4 : 0;
                auto file=action=="libturn" ? voxFile : captureMode ? fixture : desktop::chooseFile(window,false,true);
                if (!file.empty()) {
                    auto next=core.ImportPieceVox(project,Slot(controls.slot),desktop::utf8(file),turns);
                    if (action=="libturn" && candidate && !core.MoveChest(next,candidate->offsets[0].z))
                        throw std::runtime_error(core.LastError());
                    lib.highlight=-1;
                    previewPiece(std::move(next),true,turns);
                    voxFile=file;
                }
            } else if (action=="libfront" || action=="libside" || action=="librear") {
                previewCamera.yaw_deg=action=="libside" ? 90.f : action=="librear" ? 180.f : 0.f;
                previewCamera.pitch_deg=0;
                lib.angle=int(previewCamera.yaw_deg);
            } else if (action=="library" || action.starts_with("lib")) {
                clearCandidate();
                if (action=="library") {
                    leaveFocus();
                    lib.open=true;
                    lib.filter=-1;
                    lib.query.clear();
                }
                if (action=="library" || action=="librefresh")
                    libraryLoader.refresh(fixture);
                if (action=="libclear") { lib.query.clear(); lib.filter=-1; }
                if (action.ends_with("slot")) lib.filter=(lib.filter+1+(action=="libprevslot" ? 8 : 1))%9-1;
                lib.page=action=="libprev" ? std::max(0,lib.page-1) : action=="libnext" ? lib.page+1 : 0;
                lib.filterLabel=lib.filter<0 ? "All slots" : kSlots[lib.filter].label;
                lib.summary="Loading equipment...";
                lib.cards.clear();
                lib.paths.clear();
                libraryLoader.browse(lib);
                loadingPage=true;
            }
        } catch (const std::exception& e) {
            if (action!="libturn" && action!="libin" && action!="libout") clearCandidate();
            lib.notice=e.what();
        }
        ui.RefreshLibrary();
    }

    fs::path heroFolder;
    std::vector<StudioProject> heroTemplates;
    std::optional<StudioProject> bodyPreview;

    bool bundled(const fs::path& file) const {
        std::error_code ec;
        return fs::equivalent(file.parent_path(),heroFolder,ec);
    }

    void discoverHeroes() {
        if (!heroTemplates.empty()) return;
        for (std::string name:{"Alden","Rowan","Alden-Casual"}) {
            auto file=heroFolder/(std::string(name)+".json");
            std::error_code ec;
            if (!fs::is_regular_file(file,ec)) continue;
            StudioProject hero;
            if (!core.LoadProjectJson(desktop::utf8(file),hero) || hero.grid!=GridProfile::Hero ||
                hero.isPiece() || hero.runtimePreview) continue;
            std::vector<uint8_t> pixels;
            const bool casual=name=="Alden-Casual";
            try { EquipmentLibrary::render(hero,&pixels,false,casual ? 148 : 78); }
            catch (const std::exception& e) { logFile<<name<<" preview: "<<e.what()<<std::endl; continue; }
            ui.heroes.push_back({casual ? "Alden · Casual" : hero.asset_name,name,{},
                                 casual ? "White tee · Gray cargos" : std::format("{} layers",hero.layers.size()),
                                 "hero-preview-"+std::to_string(heroTemplates.size())});
            thumbnails->portraits.push_back(std::move(pixels));
            heroTemplates.push_back(std::move(hero));
        }
    }

    void bodyAction(const std::string& action,const fs::path& fixture={}) {
        auto next=ui.base;
        ui.baseNotice.clear();
        try {
            if (action=="basecancel") {
                leaveFocus();
                upload(false);
                bodyPreview.reset();
                ui.creating=false;
            } else if (action=="basecreate") {
                next.Validate();
                if (!prepareReplacement(GridProfile::Hero)) return;
                bodyPreview->asset_name=next.name;
                ui.creating=false;
                projectScreen(false,false);
                replace(std::move(*bodyPreview),"New Hero / Save project to keep this body");
                bodyPreview.reset();
                history.MarkUnsaved();
            } else if (action=="basefront" || action=="baseside" || action=="baseback" || action=="baseleft" || action=="baseturn") {
                previewCamera.yaw_deg=action=="basefront" ? 0.f :
                    action=="baseback" ? 180.f : action=="baseleft" ? 270.f :
                    action=="baseside" ? 90.f : previewCamera.yaw_deg+30;
                ui.baseView=int(previewCamera.yaw_deg)%360;
            } else {
                if (action=="new") discoverHeroes();
                int choice=-1;
                if (action.starts_with("herochoice") || (action=="new" && !heroTemplates.empty())) {
                    choice=action=="new" ? 0 : std::stoi(action.substr(10));
                    next={heroTemplates.at(choice).asset_name};
                } else if (action=="basesave" || action=="baseload") {
                    bool save=action=="basesave";
                    auto file=captureMode ? fixture : desktop::chooseFile(window,save,false,false,false,true);
                    if (file.empty()) return;
                    if (_wcsicmp(file.extension().c_str(),L".json")) throw std::runtime_error("Choose a .json file.");
                    if (save) {
                        if (bundled(file)) throw std::runtime_error("Choose another folder");
                        ui.baseNotice=core.SaveHeroBase(next,desktop::utf8(file)) ? "Base saved" : core.LastError();
                        return ui.RefreshBase();
                    }
                    if (!core.LoadHeroBase(desktop::utf8(file),next)) throw std::runtime_error(core.LastError());
                } else if (action=="new" || action=="standard") next={};
                else if (action=="proportions") {
                    next.chest=ui.proportions.chest;
                    next.waist=ui.proportions.waist;
                    next.hips=ui.proportions.hips;
                }
                else if (action=="slender") next={"Slender",85,75,85};
                else if (action=="broad") next={"Broad",110,120,115};
                else {
                    int d=action.ends_with("more") ? 5 : -5;
                    if (action.starts_with("chest")) next.chest=std::clamp(next.chest+d,85,110);
                    else if (action.starts_with("waist")) next.waist=std::clamp(next.waist+d,75,120);
                    else if (action.starts_with("hips")) next.hips=std::clamp(next.hips+d,85,115);
                    else return;
                    if (next==ui.base) throw std::runtime_error("At proportion limit");
                }
                // Text entry can leave the name temporarily blank while adjusting shape.
                auto body=choice>=0 ? heroTemplates.at(choice) :
                    core.CreateHeroProject({"Preview",next.chest,next.waist,next.hips});
                viewport->UploadProjectVoxels(body,LodTier::Lod0_2_5cm);
                if (!ui.creating) {
                    leaveFocus();
                    previewCamera={};
                    ui.baseView=0;
                    previewCamera.orthographic=true;
                    previewCamera.target_m={0,.90f,0};
                    previewCamera.yaw_deg=previewCamera.pitch_deg=0;
                }
                previewCamera.distance_m=viewport->FramingHeight()*2.48f;
                ui.heroChoice=choice;
                ui.creating=true;
                ui.base=std::move(next);
                ui.baseCells=int(body.bodyCells());
                bodyPreview=std::move(body);
            }
        } catch (const std::exception& e) {
            if (!ui.creating) return ui.Status(e.what());
            ui.baseNotice=e.what();
        }
        ui.RefreshBase();
    }

    void dispatch(std::string action,bool captureAcceptRebuild=false) {
        if (action=="viewonly" && !ui.Dialog() && !ui.creating && !ui.library.open) {
            leaveFocus();
            ui.viewing=!ui.viewing;
            return ui.RefreshDialog();
        }
        if (ui.viewing && action!="spin") return;
        if (ui.creating) return bodyAction(action);
        if (action=="stats" || action=="environments") {
            auto& open=action=="stats" ? ui.statsOpen : ui.moreLights;
            open=!open;
            return ui.RefreshDialog();
        }
        if (action=="foldcolor" || action=="foldstack" || action=="foldcamera") {
            bool& open=action=="foldcolor" ? ui.colorOpen : action=="foldstack" ? ui.stackOpen : ui.cameraOpen;
            open=!open;
            return ui.RefreshDialog();
        }
        if (ui.library.open) return libraryAction(action);
        if (action=="back" && (ui.home || ui.exporting)) return projectScreen(false,false);
        if (action=="home" && !ui.settings) return projectScreen(true,false);
        if (ui.exporting) {
            if (action=="publish" && report && report->IsValidForExport() && report->visible_voxels)
                publishPair(captureMode ? captureExport : desktop::chooseFile(window,true,false,true));
            return;
        }
        if (ui.home) {
            if (author || (inspecting() && !project.runtimePreview)) return;
            if (action.starts_with("recent")) {
                auto index=std::stoul(action.substr(6));
                if (index<recent.size()) {
                    auto file=recent[index];
                    load(file,false,false);
                }
                return;
            }
            if (action=="grid") projectScreen(false,false);
            else if (action!="new" && action!="newclassic" && action!="open" && action!="pair") return;
        }
        if (action=="settings") {
            ui.settings=!ui.settings;
            ui.preferenceNotice.clear();
            leaveFocus();
            return ui.Controls(controls);
        }
        if (ui.settings) return changePreference(action);
        if (action=="editview" && !project.runtimePreview) {
            if (controls.lod) dispatch("lod0");
            return dispatch("viewport");
        }
        if (action=="resetlight") {
            state.lightYawDegrees=state.lightLift=0;
            return ui.Status("Preset light restored");
        }
        hover.reset();
        if (action=="preview" && !author) return;
        bool poseAction=action=="pose0" || action=="pose2" || action=="pose4";
        if (inspecting()) {
            static const std::set<std::string> allowed{
                "lod0","lod1","lod2","lod3","light0","light1","light2","light3","light4","light5","light6",
                "viewport","preview","layers","rig","bones","mounts","pivots","bounds",
                "findbridge","findorphan","focuscell","projection","volume","framevolume","axis4","axis5",
                "axis6","axis7","axis8","front","side","rear","reset","body","torso","face","ruler",
                "spin","edges","bloom","guide","conflicts","cancelpiece"};
            bool leaveRuntime=project.runtimePreview && (action=="open" || action=="new" || action=="grid" || action=="newclassic");
            if (project.runtimePreview && (action=="layers" || (!leaveRuntime && !allowed.contains(action) && !poseAction)))
                return ui.Status("Runtime preview / Open the paired JSON to edit");
            if (!leaveRuntime && !allowed.contains(action) && !poseAction) return ui.Status(author ?
                "Read only / choose Fit and LOD 0 to edit" : "Read only / choose Viewport and LOD 0 to edit");
        }
        if (poseAction) {
            if (!controls.rigOpen || author || project.grid!=GridProfile::Hero) return;
            bool wasPosed=controls.pose!=0;
            controls.pose=action.at(4)-'0';
            requestFit();
            marker.reset();
            if (wasPosed!=(controls.pose!=0)) upload(false);
            ui.Controls(controls);
            return ui.Status("Read only / Gear check is advisory");
        }
        if (controls.pose && (action=="focuscell" || action=="bounds" || action.starts_with("find")))
            return ui.Status("Choose Neutral for rest bounds and cell locations");
        if (action.starts_with("stack")) {
            using enum StackAction;
            auto op=action=="stacknew" ? Create : action=="stackcopy" ? Duplicate :
                    action=="stackname" ? Rename : action=="stackup" ? Raise :
                    action=="stackdown" ? Lower : Delete;
            if (op==Delete && author && project.layers.at(controls.layer).kind==VoxelLayerKind::CustomSculpt) {
                uint32_t cells=0;
                for (auto& b:project.layers.at(controls.layer).bricks) cells+=b.occupied_count;
                if (cells>=project.bodyCells()) return ui.Status("Keep at least one sculpt cell in the draft");
            }
            if (op==Delete && !captureMode && !desktop::confirmDiscard(window,L"Delete this sculpt layer? Undo restores it.")) return;
            if (!history.Stack(project,controls.layer,op,op==Rename ? ui.layerText : ""))
                return ui.Status("Check sculpt layer, lock, unique name, order or cell budget");
            selectLayer(int(project.sculptIndex()));
            ui.Controls(controls);
            return refreshSculpt("Active sculpt / "+ui.layerText);
        }
        if (action=="masklayer" || action=="maskclear") {
            if (action=="maskclear" ? history.Select(project,{}) : history.SelectLayer(project,controls.layer))
                return refreshSculpt(project.selection.empty() ? "Mask cleared" : "Cyan cells selected / Shift + click to toggle");
            return ui.Status("Selection unchanged / choose a visible body or sculpt layer");
        }
        if (action=="extract" && !author) {
            try {
                auto piece=core.ExtractSelection(project,Slot(controls.slot));
                auto path=desktop::chooseFile(window,true,false,false,true);
                if (path.empty()) return;
                if (_wcsicmp(path.extension().c_str(),L".json")) return ui.Status("Choose a .json file");
                if (bundled(path)) return ui.Status("Choose a folder outside the bundled presets");
                if (!core.SaveProjectJson(piece,desktop::utf8(path))) return ui.Status(core.LastError());
                return ui.Status("Piece saved / hide source layer before fitting from Library");
            } catch (const std::exception& e) { return ui.Status(e.what()); }
        }
        if (action=="newmat" || action=="duplicate" || action=="addpreset" || action=="rename" || action=="clean")
            return paletteAction(action);
        if (action=="presetprev" || action=="presetnext") {
            if (presets.empty()) return ui.Status("Bundled material palette unavailable");
            int n=int(presets.size());
            presetIndex=(presetIndex+n+(action=="presetprev" ? -1 : 1))%n;
            return ui.ShowPreset(presets[presetIndex]);
        }
        if (action=="applyhex") {
            if (ui.ApplyHex()) updateSliders(true);
            return;
        }
        if (action.starts_with("featured")) {
            auto index=std::stoul(action.substr(8));
            if (index<ui.featured.size()) {
                selectMaterial(ui.featured[index]);
                ui.colorOpen=true;
                dispatch("materials");
            }
            return;
        }
        if (action=="portrait" || action=="paintbody") {
            dispatch("sculpt");
            dispatch(action=="portrait" ? "tool0" : "tool2");
            if (action=="portrait") dispatch("face");
            return;
        }
        if (action.starts_with("choosemat")) {
            selectMaterial(std::stoi(action.substr(9)));
            if (controls.panel==3 && controls.tool!=2) dispatch("tool2");
            return;
        }
        if (action=="pageahead" || action=="pageback") {
            int pages=(int(project.material_lut.size())+5)/6;
            return selectMaterial(6*((materialIndex/6+pages+(action=="pageahead" ? 1 : -1))%pages));
        }
        if (action=="projection") {
            camera.orthographic=!camera.orthographic;
            return ui.Status("4 Front / 5 Side / 6 Top / 7 Back / O Toggle projection");
        }
        if (action=="volume" && author) {
            showVolume=!showVolume;
            return ui.Status(showVolume ? "Blue box / B frames the slot" : "Bounds hidden / B frames the slot");
        }
        if (action=="framevolume" && author) return frameVolume();
        if (action=="focuscell") {
            if (!controls.lod && !context->IsMouseInteracting() && glfwGetWindowAttrib(window,GLFW_HOVERED))
                if (auto h=pick()) return frameCell(h->position);
            return ui.Status("Hover a visible LOD 0 cell and press F");
        }
        if (action.starts_with("axis")) {
            camera.orthographic=true;
            camera.yaw_deg=action=="axis5" ? 90.f : action=="axis7" ? 180.f : action=="axis8" ? -90.f : 0.f;
            camera.pitch_deg=action=="axis6" ? 90.f : 0.f;
            controls.spin=false;
            ui.Controls(controls);
            return ui.Status("Orthographic / O returns to perspective");
        }
        if (action=="reset") camera.orthographic=false;
        if (action=="importgear" && !author && project.grid==GridProfile::Hero) {
            libraryAction("library");
            return libraryAction("libvox");
        }
        if (action=="fit" && author) {
            controls.panel=4;
            return dispatch("viewport");
        }
        if (action=="library" && !author && project.grid==GridProfile::Hero) return libraryAction(action);
        if (action=="assetname" && author) {
            auto& name=ui.assetText;
            if (name.size()>64 || name.find_first_not_of(' ')==std::string::npos ||
                std::ranges::any_of(name,[](unsigned char c){return c<32 || c==127;}))
                return ui.Status("Enter a piece name up to 64 bytes");
            if (name==project.asset_name) return;
            auto next=project;
            next.asset_name=name;
            history.ReplaceDraft(project,std::move(next));
            return ui.Project(project,"Piece renamed");
        }
        if (action=="craft" && !author && project.grid==GridProfile::Hero) {
            controls.panel=0;
            ui.Controls(controls);
            return ui.Status("Select a slot to start a draft or edit equipped gear");
        }
        if ((action=="draft" || action=="editgear") && !author && project.grid==GridProfile::Hero) {
            auto slot=Slot(controls.slot);
            try { beginCraft(action=="draft" ? core.CreatePiece(project,slot) : core.EditEquipped(project,slot)); }
            catch (const std::exception& e) { ui.Status(e.what()); }
            return;
        }
        if (author) {
            if (action=="cancelpiece" || action=="wear") return endCraft(action=="wear");
            if (action=="leftpiece" || action=="rightpiece" || action=="both") {
                if (!controls.equipmentSide) controls.pairedMirror=controls.mirror;
                controls.equipmentSide=brush.equipmentSide=action=="both" ? 0 : action=="leftpiece" ? 1 : -1;
                controls.mirror=brush.symmetry_x=!controls.equipmentSide && controls.pairedMirror;
                return pieceView(0);
            }
            if (action=="guide") {
                controls.ghost=controls.conflicts || !controls.ghost;
                controls.conflicts=false;
                return refreshSculpt(controls.ghost ? "Hero and worn gear" : "Isolated piece");
            }
            if (action=="conflicts") {
                controls.conflicts=!controls.conflicts;
                return refreshSculpt(controls.conflicts ? "Shared gear cells and body clips only" : "Full draft");
            }
            if (action=="front" || action=="side" || action=="rear" || action=="reset" || action=="torso")
                return pieceView(action=="side" ? 90.f : action=="rear" ? 180.f : 0.f);
            if (action=="grid" || action=="new" || action=="newclassic" || action=="import" || action=="assembly") return ui.Status("Return to Hero to change projects");
            if (action=="blank" || action=="refit" || action.starts_with("gap") ||
                action.starts_with("width") || action.starts_with("depth") || action.starts_with("nudge")) {
                try {
                    int d=action.ends_with("up") ? 1 : -1;
                    auto next=project;
                    bool move=action.starts_with("depth") || action.starts_with("nudge");
                    if (move) {
                        Vec3i delta{action.starts_with("nudgeX") ? d : 0,action.starts_with("nudgeY") ? d : 0,
                                    action.starts_with("depth") ? d : 0};
                        if (!core.MovePiece(next,delta,controls.equipmentSide,action=="nudgereset"))
                            return ui.Status(core.LastError());
                        if (next.offsets==project.offsets) return ui.Status(controls.equipmentSide>0 ? "Left already reset" :
                            controls.equipmentSide<0 ? "Right already reset" : "Already at the socket origin");
                    } else {
                        int gap=project.clearance+(action.starts_with("gap") ? d : 0);
                        int width=project.widthAdjustment+(action.starts_with("width") ? d : 0);
                        if (gap<0 || gap>8 || width< -8 || width>8) return ui.Status("Invalid equipment dimensions.");
                        bool paired=Slot(controls.slot)==Slot::Arms || Slot(controls.slot)==Slot::Legs;
                        if (captureMode ? !captureAcceptRebuild : !desktop::confirmDiscard(window,paired ?
                            L"Rebuild BOTH sides? This replaces sculpt and paint on both sides and resets placement, even when editing one side." :
                            L"Rebuild this piece? This replaces sculpt and paint and resets placement.")) return;
                        next=core.CreatePiece(author->project,Slot(controls.slot),gap,width,action=="blank");
                        next.material_lut=project.material_lut;
                        next.asset_name=project.asset_name;
                    }
                    history.ReplaceDraft(project,std::move(next));
                    selectLayer(int(project.sculptIndex()));
                    refreshSculpt(move ? "Socket placement adjusted" : "Shell replaced / Undo restores previous edits");
                    if (!move) pieceView(camera.yaw_deg);
                } catch (const std::exception& e) { ui.Status(e.what()); }
                return;
            }
        }
        if (action=="grid") return toggleGrid();
        if (action=="bloom") {
            controls.bloom=!controls.bloom;
            ui.Controls(controls);
            return;
        }
        if ((author && action=="pair") || (project.grid==GridProfile::Hero && action=="exportpart")) {
            ui.Status("Export pairs from the character. Use Save piece for equipment.");
            return;
        }
        if (action.starts_with("lod")) {
            controls.lod=action.at(3)-'0';
            marker.reset();
            upload(false);
            ui.Status(project.runtimePreview ? "Runtime preview / Open JSON to edit" : controls.lod ? "Read only / F1 for LOD 0" : "Authored detail");
        } else if (action=="new") return bodyAction(action);
        else if (action=="newclassic") {
            if (prepareReplacement(GridProfile::Classic)) {
                projectScreen(false,false);
                replace(core.CreateDefaultPlaceholderProject(),"New Classic");
            }
        }
        else if (action == "open" || action == "import") {
            auto path = desktop::chooseFile(window,false,action == "import");
            if (!path.empty()) load(path,action == "import",true);
        } else if (action == "pair") {
            return projectScreen(false,true);
        } else if (action == "save") {
            auto path = desktop::chooseFile(window,true,false,false,author.has_value());
            if (path.empty()) return;
            if (_wcsicmp(path.extension().c_str(),L".json")) return ui.Status("Choose a .json file for projects");
            if (bundled(path)) return ui.Status("Choose a folder outside the bundled presets");
            if (core.SaveProjectJson(project,desktop::utf8(path))) {
                history.MarkSaved();
                if (!author) remember(path);
                ui.Status(author ? "Piece saved independently" : "Project saved");
            }
            else desktop::error(window,core.LastError());
        } else if (action=="findbridge" || action=="findorphan") {
            if (!report) return;
            if (controls.lod || (author && controls.conflicts)) {
                controls.lod=0;
                controls.conflicts=false;
                upload(false);
            }
            marker=action=="findbridge" ? report->first_bridge : report->first_orphan;
            if (!marker) return;
            controls.spin=false;
            controls.focus=-1;
            camera.target_m={(marker->x+.5f)*project.voxelMeters(),(marker->y+.5f)*project.voxelMeters(),
                             (marker->z+.5f)*project.voxelMeters()};
            camera.distance_m=std::min(.95f,project.voxelMeters()*70);
        } else if (action=="bones") controls.bones=!controls.bones;
        else if (action=="pivots") controls.pivots=!controls.pivots;
        else if (action=="bounds") controls.bounds=!controls.bounds;
        else if (action=="mounts") controls.mounts=!controls.mounts;
        else if (action=="layers" || action=="viewport" || action=="rig" || action=="preview") {
            controls.previewOpen=action=="preview";
            if (author && (action=="viewport" || action=="layers") && controls.lod) dispatch("lod0");
            marker.reset();
            controls.rigOpen=action=="rig";
            requestFit();
            if (!controls.rigOpen && controls.pose) {
                controls.pose=0;
                upload(false);
            }
            controls.layersOpen=action=="layers";
            ui.Status(project.runtimePreview ? "Runtime preview / Open JSON to edit" : inspecting() ? (author ? "Read only / Fit returns to editing" : "Read only / Viewport and F1 to edit") :
                      "LOD 0 / editing enabled");
            if (controls.layersOpen) selectLayer(controls.layer);
        } else if (action=="older" || action=="newer") {
            selectLayer(controls.layer+(action=="older" ? -6 : 6));
        } else if (action=="socketprev" || action=="socketnext") {
            if (project.grid==GridProfile::Hero) {
                controls.slot=(controls.slot+int(Slot::Count)+(action=="socketnext" ? 1 : -1))%int(Slot::Count);
                return ui.Controls(controls);
            }
            int n=int(project.sockets.size());
            if (n) controls.socket=(controls.socket+n+(action=="socketnext" ? 1 : -1))%n;
        } else if (action=="exportpart") {
            auto path=desktop::chooseFile(window,true);
            if (path.empty()) return;
            if (bundled(path)) return ui.Status("Choose a folder outside the bundled presets");
            if (core.ExportLayerJson(project,controls.layer,controls.socket,desktop::utf8(path)))
                ui.Status("Layer exported as a JSON part");
            else ui.Status(core.LastError());
        } else if (action.starts_with("row") || action.starts_with("eye") || action.starts_with("key") || action=="clear") {
            if (action!="clear") selectLayer(std::stoi(action.substr(3)));
            if (action.starts_with("row") && history.Stack(project,controls.layer,StackAction::Activate))
                ui.Project(project,"Active sculpt / "+ui.layerText);
            if (!action.starts_with("row")) {
                auto op=action=="clear" ? LayerAction::Clear :
                        action.starts_with("eye") ? LayerAction::Visibility : LayerAction::Lock;
                if (history.EditLayer(project,controls.layer,op)) {
                    if (op==LayerAction::Clear) selectLayer(controls.layer);
                    refreshSculpt(op==LayerAction::Clear ? "Layer cleared. Ctrl + Z restores it" :
                                  op==LayerAction::Lock ? "Layer lock changed" : "Layer visibility changed");
                } else ui.Status("Cannot clear. Check locks, hidden paint and remaining geometry.");
            }
        } else if (action=="sculpt") {
            controls.panel=3;
            controls.spin=false;
            dispatch("layers");
            ui.Status("Click or drag on the model to sculpt");
        } else if (action.starts_with("stroke")) {
            controls.strokeMode=action.at(6)-'0';
            ui.Status(controls.strokeMode==2 ? "Fill matching visible faces / 4096 seed-side cells maximum" :
                      controls.strokeMode==1 ? "Drag a straight line and release to apply" : "Drag and release to apply");
        } else if (action.starts_with("size")) {
            controls.brushSize=action.at(4)-'0';
            brush.brush_size_voxels=uint8_t(controls.brushSize);
        } else if (action.starts_with("shape")) {
            controls.shape=action.at(5)-'0';
            brush.shape=BrushShape(controls.shape);
        } else if (action=="mirror") {
            controls.equipmentSide=brush.equipmentSide=0;
            controls.mirror=!controls.mirror;
            brush.symmetry_x=controls.mirror;
        } else if (action.starts_with("tool")) {
            controls.tool=action.at(4)-'0';
            brush.active_tool=SculptTool(controls.tool);
            if (controls.strokeMode==2 && controls.tool!=2 && controls.tool!=6) controls.strokeMode=0;
            if (brush.active_tool==SculptTool::Eyedropper) ui.Status("Click a voxel to sample its material");
            else if (brush.active_tool==SculptTool::Extrude) ui.Status("Extend the selected face by one voxel per click");
            else if (brush.active_tool==SculptTool::SmoothErode) ui.Status("Trim raised tips and corners with solid backing");
            else if (brush.active_tool==SculptTool::Erase) ui.Status("Erase paint to reveal the underlying material");
            else ui.Status("Click or drag to apply the brush");
        } else if (action=="undo" || action=="redo") {
            bool undo=action=="undo";
            std::string label=history.NextLabel(undo);
            auto size=project.layers.size();
            if (undo ? history.Undo(project) : history.Redo(project)) {
                if (project.grid==GridProfile::Hero) selectLayer(int(project.sculptIndex()));
                else if (size!=project.layers.size()) selectLayer(controls.layer);
                if (size_t(controls.socket)>=project.sockets.size()) controls.socket=0;
                auto& lut=project.material_lut;
                auto it=std::ranges::find(lut,brush.active_material_id,&VoxelMaterialDef::id);
                if (it==lut.end() || it->key!=original.key) selectMaterial(0);
                else {
                    materialIndex=int(it-lut.begin());
                    ui.SelectMaterial(project,materialIndex);
                }
                refreshSculpt(label+(undo ? " undone" : " redone"));
            } else ui.Status(undo ? "Nothing to undo" : "Nothing to redo");
        } else if (action == "details" || action == "assembly" || action == "materials") {
            if (action!="materials" && !author) dispatch("viewport");
            controls.panel = action=="assembly" ? 0 : action=="details" ? 1 : 2;
            if (action=="assembly") ui.Project(project,"Choose a slot or a kit piece");
        } else if (action.starts_with("light")) {
            controls.environment=action.at(5)-'0';
            state.lightYawDegrees=state.lightLift=0;
        } else if (action=="prev" || action=="next") {
            int size=int(project.material_lut.size());
            selectMaterial((materialIndex+size+(action=="next"?1:-1))%size);
        } else if (action=="revert") {
            original.display_name=project.material_lut.at(materialIndex).display_name;
            history.EditMaterial(project,original);
            if (controls.lod) viewport->UploadProjectVoxels(project,LodTier(controls.lod));
            else viewport->UpdateMaterial(original);
            ui.Project(project,"Material reverted");
            ui.SelectMaterial(project,materialIndex);
        } else if (action.starts_with("finish")) {
            if (history.SetHeroFinish(project,HeroFinish(action.at(6)-'0'))) {
                selectMaterial(materialIndex);
                refreshSculpt("Meridian finish updated");
            } else ui.Status("Finish unchanged");
        } else if (action.starts_with("slot")) {
            controls.slot = action.at(4)-'0';
            controls.selection = core.Equipped(project,Slot(controls.slot))==2 ? 2 : 1;
            ui.Status(std::string(kSlots.at(controls.slot).label)+" selected");
        } else if (action == "first" || action == "second") {
            controls.selection = action == "first" ? 1 : 2;
        } else if (action == "equip" || action == "remove" || action == "set") {
            bool set = action=="set";
            int variant = action=="remove" ? 0 : project.grid==GridProfile::Hero ? 1 : controls.selection;
            if (!history.Equip(core,project,Slot(controls.slot),variant,set)) {
                ui.Status(core.LastError());
                return;
            }
            selectLayer(controls.layer);
            selectMaterial(0);
            upload();
            auto& def=kSlots.at(controls.slot);
            ui.Project(project,project.grid==GridProfile::Hero ?
                       (variant==0 ? "Piece removed" : "Meridian armor equipped") :
                       set ? (variant==1 ? "Solar set equipped" : "Dusk set equipped") :
                       variant==0 ? std::string(def.label)+" removed" :
                       std::string(variant==1 ? def.first : def.second)+" equipped");
        } else if (action == "reset") reset();
        else if (action == "body") focus(0);
        else if (action == "torso") focus(1);
        else if (action == "face") focus(2);
        else if (action == "ruler") controls.ruler = !controls.ruler;
        else if (action == "edges") controls.edges = !controls.edges;
        else if (action == "spin") controls.spin = !controls.spin;
        ui.Controls(controls);
    }

    void checkInspection(const std::wstring& option) {
        pollRig(); // Leave an older Hero result in flight during the switch.
        beginCraft(core.CreatePiece(project,Slot::Arms));
        if (!author) throw std::runtime_error("Missing inspection draft");
        auto cells=BuildLodPreview(project,LodTier::Lod0_2_5cm).cells;
        Vec3i tip{0,400,0};
        for (auto [pos,v]:cells) if (pos.x>0 && pos.y<tip.y) tip=pos;
        SculptBrushState plate{SculptTool::AddBrush,7,BrushShape::Cube,false};
        while (tip.y>=190) {
            if (!history.Apply(project,{tip,{tip.x,tip.y-1,tip.z}},plate))
                throw std::runtime_error("Cannot extend inspection guard");
            tip.y-=7;
        }
        for (int i=0;i<2;++i) {
            if (!history.Apply(project,{tip,{tip.x,tip.y-1,tip.z}},SculptTool::AddBrush))
                throw std::runtime_error("Cannot extend loose tip");
            --tip.y;
        }
        if (!history.Apply(project,{{tip.x,tip.y+1,tip.z},tip},SculptTool::SubtractChisel))
            throw std::runtime_error("Cannot detach loose tip");
        SculptBrushState paint{SculptTool::PaintColor,1,BrushShape::Cube,false};
        paint.active_material_id=3;
        if (!history.Apply(project,{tip,{tip.x,tip.y-1,tip.z}},paint) ||
            !history.Stack(project,project.sculptIndex(),StackAction::Duplicate) ||
            !history.EditLayer(project,project.sculptIndex(),LayerAction::Visibility) ||
            !history.Select(project,{tip})) throw std::runtime_error("Missing painted layer or selection");
        refreshSculpt("Left elbow / loose tip");
        auto original=project;
        auto undo=history.UndoCount();
        dispatch("preview");
        for (auto action:{"lod1","lod3","lod2","light1","edges","bloom","undo","maskclear",
                          "eye0","stacknew","blank","newmat","wear","revert"}) dispatch(action);
        if (!author || history.UndoCount()!=undo || history.RedoCount() ||
            project.material_lut!=original.material_lut || project.selection!=original.selection ||
            project.layers.size()!=original.layers.size()) throw std::runtime_error("Preview edited draft");
        for (size_t i=0;i<project.layers.size();++i) {
            auto& a=original.layers[i]; auto& b=project.layers[i];
            if (a.visible!=b.visible || a.bricks!=b.bricks || a.cuts!=b.cuts)
                throw std::runtime_error("Preview changed geometry or paint");
        }
        if (option==L"--inspect-view") return ui.Status("Read-only / Daylight at LOD 2");
        dispatch("viewport");
        if (option==L"--inspect-worn") {
            history.MarkSaved();
            dispatch("wear");
            if (author) throw std::runtime_error("Could not wear inspection plate");
        }
        dispatch("rig");
        dispatch("lod1");
        while (!report) {
            pollRig();
            if (validation.valid()) validation.wait();
        }
        if (report->first_orphan!=tip || report->orphan_voxel_count!=1 ||
            !report->first_bridge || report->bridge_zone!="Left elbow")
            throw std::runtime_error("Stale or incorrect rig report");
        logFile<<"Left elbow "<<report->joint_bridge_count<<" bridge cells, one loose tip. Preview guards passed.\n";
        if (!author) dispatch("lod0");
        if (author) {
            dispatch("bounds");
            dispatch("findbridge");
            if (marker!=report->first_bridge) throw std::runtime_error("Missing bridge marker");
            dispatch("findorphan");
            if (marker!=tip) throw std::runtime_error("Missing detached marker");
            camera.distance_m=1.12f;
            camera.target_m.y+=.13f;
        }
        ui.Status("Read-only / left elbow and detached tip");
    }

    void showDetail() {
        if (!history.AddHeroSample(project)) throw std::runtime_error("Could not apply Hero sample.");
        selectMaterial(5);
        dispatch("tool2");
        refreshSculpt("Winged crest - Ctrl + Z to compare");
        focus(1);
        camera.target_m.y=230.5f*project.voxelMeters();
        camera.distance_m=1.24f;
        camera.yaw_deg=-12;
    }

    void checkWorkspace() {
        auto grid=BuildLodPreview(project,LodTier::Lod0_2_5cm).cells;
        Vec3i tip=grid.begin()->first;
        for (auto [p,v]:grid)
            if (p.y<tip.y || (p.y==tip.y && p.z>tip.z)) tip=p;
        dispatch("framevolume");
        dispatch("volume");
        if (showVolume || !camera.orthographic) throw std::runtime_error("Volume toggle failed.");
        dispatch("volume");
        dispatch("axis4");
        frameCell(tip);
        auto focused=camera;
        int w,h;
        glfwGetWindowSize(window,&w,&h);
        CellHit front{tip,{tip.x,tip.y,tip.z+1}};
        for (int guides=0;guides<2;++guides) {
            for (bool ortho:{false,true}) for (float zoom:{1.f,.55f}) {
                camera=focused;
                camera.orthographic=ortho;
                camera.distance_m*=zoom;
                viewport->SetCamera(camera);
                if (!viewport->Visible(front)) throw std::runtime_error("Hidden weapon tip.");
                // Probe both sides and the bottom silhouette at the front plane.
                float distance=camera.distance_m/project.voxelMeters()-(ortho ? 0.f : .5f);
                float pixel=h/(2*std::tan(14.f*3.14159265f/180)*distance);
                for (float edge:{.48f,.52f}) {
                    for (int side:{-1,0,1}) {
                        float u=.5f+side*edge*pixel/w, v=.5f+(side ? 0.f : edge*pixel/h);
                        auto hit=viewport->PickCell(u,v);
                        if (hit!=viewport->PickCell(u,v,true) || (edge<.5f ? hit!=front : bool(hit)))
                            throw std::runtime_error("Weapon edge pick mismatch.");
                    }
                }
                viewport->Pan(camera,83,-57,h);
                viewport->SetCamera(camera);
                if (viewport->PickCell(.5f+83.f/w,.5f-57.f/h)!=front)
                    throw std::runtime_error("Pan lost the weapon tip.");
            }
            for (auto action:{"axis5","axis6","axis7"}) {
                camera=focused;
                dispatch(action);
                viewport->Pan(camera,-67,39,h);
                viewport->SetCamera(camera);
                auto face=viewport->PickCell(.5f-67.f/w,.5f+39.f/h);
                if (!face || face!=viewport->PickCell(.5f-67.f/w,.5f+39.f/h,true) || !viewport->Visible(*face))
                    throw std::runtime_error("Axis view pan or face visibility mismatch.");
            }
            dispatch("guide");
        }
        camera=focused;
        viewport->SetCamera(camera);
        logFile<<"Weapon tip "<<tip.x<<","<<tip.y<<","<<tip.z
               <<" / both projections, two zooms, guides on/off, inside/outside and pan passed.\n";
    }

    void checkStrokes() {
        using Clock=std::chrono::steady_clock;
        auto elapsed=[](auto start){return std::chrono::duration<double,std::micro>(Clock::now()-start).count();};
        std::vector<std::optional<CellHit>> reference,indexed;
        auto sample=[&](auto& results,bool linear) {
            results.reserve(41*31);
            auto start=Clock::now();
            for (int j=0;j<31;++j) for (int i=0;i<41;++i)
                results.push_back(viewport->PickCell(i/40.f,j/30.f,linear));
            return elapsed(start)/results.size();
        };
        auto linear=sample(reference,true);
        auto fast=sample(indexed,false);
        auto negative=std::ranges::count_if(indexed,[](auto h){return h && h->position.x<0;});
        if (!negative || reference!=indexed) throw std::runtime_error("Indexed pick parity failed.");
        logFile<<"1271 rays, "<<negative<<" negative X hits, mean us per pick linear "<<linear<<" indexed "<<fast<<"\n";
        auto ray=[&](double x,double y){return viewport->PickCell(float(x/1440),float(y/900));};
        int y=450;
        for (;y<700;y+=5) {
            auto candidate=ray(650,y);
            if (!candidate) continue;
            BrushPath test(650,y,*candidate);
            test.extend(790,y,viewport->SampleStep(),false,ray);
            if (!test.stopped && test.hits.size()>=12 &&
                !history.PreviewStroke(project,test.hits,brush,visible).empty()) break;
        }
        if (y==700) throw std::runtime_error("Missing editable seam.");
        auto seed=ray(650,y);
        logFile<<"y="<<y<<", rendered cells "<<BuildLodPreview(project,LodTier::Lod0_2_5cm).cells.size()<<"\n";
        auto count=history.UndoCount();
        auto before=BuildLodPreview(project,LodTier::Lod0_2_5cm).cells;
        StrokeFeedback feedback;
        auto region=history.PreviewFill(project,*seed,brush,visible,feedback);
        if (region.empty() || !feedback.rejected.empty()) throw std::runtime_error("Live fill preview failed.");
        auto fillStart=Clock::now();
        if (!history.Fill(project,*seed,brush,visible)) throw std::runtime_error("Live fill failed.");
        logFile<<"Fill us "<<elapsed(fillStart)<<"\n";
        auto filled=BuildLodPreview(project,LodTier::Lod0_2_5cm).cells;
        for (auto c:region) if (filled.at(c).material_id!=brush.active_material_id)
            throw std::runtime_error("Fill disagreed with the preview.");
        if (!history.Undo(project)) throw std::runtime_error("Live fill undo failed.");
        auto hoverStart=Clock::now();
        size_t targets=0;
        for (int x=650;x<=790;++x) {
            auto h=ray(x,y);
            if (h) targets+=history.PreviewStroke(project,{&*h,1},brush,visible,&feedback).size();
        }
        logFile<<"Mean hover us (pick and plan) "<<elapsed(hoverStart)/141<<", targets "<<targets<<"\n";
        double total=0;
        for (int i=0;i<11;++i) {
            auto start=Clock::now();
            BrushPath stroke(650,y,*seed);
            stroke.extend(790,y,viewport->SampleStep(),false,ray);
            if (stroke.stopped || stroke.hits.size()<12 || stroke.hits.back().position.x<1 ||
                !history.ApplyStroke(project,stroke.hits,brush,visible) || history.UndoCount()!=count+1)
                throw std::runtime_error("Dense seam stroke failed, hits "+std::to_string(stroke.hits.size()));
            if (i) total+=elapsed(start);
            if (i==10) logFile<<"140 px, "<<stroke.hits.size()<<" centers, mean us sampling + commit "<<total/10<<"\n";
            if (!history.Undo(project)) throw std::runtime_error("Stroke undo failed.");
        }
        if (!history.Redo(project)) throw std::runtime_error("Stroke redo failed.");
        auto start=Clock::now();
        refreshSculpt("Continuous seam stroke / Undo and redo verified");
        logFile<<"Refresh CPU us "<<elapsed(start)<<"\n";
        indexed.clear();
        sample(indexed,false);
        if (reference!=indexed) throw std::runtime_error("Paint refresh changed indexed picks.");

        // Replay registered callbacks without moving the desktop pointer.
        auto move=glfwSetCursorPosCallback(window,nullptr);
        auto button=glfwSetMouseButtonCallback(window,nullptr);
        auto focusChanged=glfwSetWindowFocusCallback(window,nullptr);
        glfwSetCursorPosCallback(window,move);
        glfwSetMouseButtonCallback(window,button);
        glfwSetWindowFocusCallback(window,focusChanged);
        auto expected=BuildLodPreview(project,LodTier::Lod0_2_5cm).cells;
        std::map<std::pair<int,int>,int> front;
        for (auto& [c,v]:before) {
            auto [it,fresh]=front.emplace(std::pair{c.x,c.y},c.z);
            if (!fresh) it->second=std::max(it->second,c.z);
        }
        for (auto& [c,v]:expected)
            if (v!=before.at(c) && c.z!=front.at({c.x,c.y})) throw std::runtime_error("Far-side paint.");
        for (int x=650;x<=790;++x) {
            auto h=ray(x,y);
            if (!h || expected.at(h->position).material_id!=brush.active_material_id)
                throw std::runtime_error("Gap in seam stroke.");
        }
        dispatch("undo");
        move(window,650,y);
        button(window,GLFW_MOUSE_BUTTON_LEFT,GLFW_PRESS,0);
        if (!path) throw std::runtime_error("Press failed to start a gesture.");
        focusChanged(window,GLFW_FALSE);
        button(window,GLFW_MOUSE_BUTTON_LEFT,GLFW_RELEASE,0);
        if (path || history.UndoCount()!=count) throw std::runtime_error("Focus loss committed a gesture.");
        button(window,GLFW_MOUSE_BUTTON_LEFT,GLFW_PRESS,GLFW_MOD_ALT);
        if (!dragging || path) throw std::runtime_error("Orbit started a gesture.");
        button(window,GLFW_MOUSE_BUTTON_LEFT,GLFW_RELEASE,GLFW_MOD_ALT);
        dispatch("stroke1");
        button(window,GLFW_MOUSE_BUTTON_LEFT,GLFW_PRESS,0);
        move(window,670,y+10);
        move(window,-1,y); // Line recovers after leaving the viewport.
        move(window,790,y);
        button(window,GLFW_MOUSE_BUTTON_LEFT,GLFW_RELEASE,0);
        if (path || history.UndoCount()!=count+1 || expected!=BuildLodPreview(project,LodTier::Lod0_2_5cm).cells)
            throw std::runtime_error("Line callback result differs from straight drag.");
        logFile<<"Simulated focus cancellation, Alt orbit and line release passed.\n";
    }

    void checkLibrary(bool weapon) {
        auto root=fs::temp_directory_path()/("studio-library-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        if (!fs::create_directory(root)) throw std::runtime_error("Cannot isolate equipment fixtures.");
        struct Cleanup {
            fs::path folder;
            ~Cleanup() { std::error_code ec; fs::remove_all(folder,ec); }
        } cleanup{root};
        auto& lib=ui.library;
        auto verify=[&](bool ok){if (!ok) throw std::runtime_error("Equipment library regression: "+lib.notice+" "+core.LastError());};
        auto settle=[&] {
            double deadline=glfwGetTime()+30;
            while (loadingPage || loadingPick) {
                verify(glfwGetTime()<deadline);
                glfwWaitEventsTimeout(.002);
                pollLibrary();
            }
        };
        for (int i=0;i<2;++i) {
            auto helmet=core.CreatePiece(project,Slot::Head,2,i*4);
            helmet.asset_name=i ? "Harbor helm / Ember" : "Harbor helm / Arctic";
            helmet.material_lut[0].albedo_rgb=i ? std::array<float,3>{.85f,.18f,.07f} : std::array<float,3>{.04f,.43f,.77f};
            verify(core.SaveProjectJson(helmet,desktop::utf8(root/(i ? "ember.json" : "arctic.json"))));
        }
        verify(core.SaveProjectJson(core.CreatePiece(project,Slot::Back),desktop::utf8(root/"cape.json")));
        std::ofstream(root/"bad.json")<<"{";
        auto file=root/"Beacon.vox";
        std::ofstream(file,std::ios::binary)<<fixtures::weaponVox();
        dispatch("craft");
        dispatch("slot7");
        history.MarkUnsaved();

        // Force multiple pages of equal names, then change the folder under the index.
        auto bulk=root/"bulk";
        fs::create_directory(bulk);
        for (int i=15;i>=0;--i)
            fs::copy_file(root/"ember.json",bulk/std::format("{:02}.json",i));
        libraryAction("library",bulk);
        context->Update();
        verify(loadingPage && lib.cards.empty() && history.Dirty());
        pollLibrary();
        logFile<<"Scan pending after UI update: "<<loadingPage<<"\n";
        dispatch("libnext");
        settle();
        verify(lib.page==1 && lib.cards.size()==4 && lib.cards.front().filename=="04.json");
        dispatch("libpick1");
        dispatch("libcancel");
        verify(!loadingPick && !candidate && history.Dirty());
        fs::remove(bulk/"04.json");
        dispatch("libpick0");
        settle();
        verify(!candidate && !lib.notice.empty() && history.Dirty());
        dispatch("libprev");
        dispatch("libnext");
        settle();
        verify(lib.page==1 && lib.cards.size()==3 && lib.cards.front().filename=="05.json" && !lib.notice.empty());
        libraryAction("librefresh",bulk);
        dispatch("libclose");
        verify(!lib.open && !loadingPage && history.Dirty());
        libraryAction("library",bulk);
        libraryAction("librefresh",root/"bad.json");
        settle();
        verify(lib.cards.empty() && !lib.notice.empty());
        {
            LibraryLoader closing;
            closing.refresh(bulk);
            closing.browse(lib);
            glfwWaitEventsTimeout(.005);
        }
        logFile<<"Busy scan, sorted paging, deleted card, close/reopen, shutdown and superseding refresh passed.\n";
        libraryAction("library",root);
        verify(loadingPage && lib.paths.empty());
        settle();
        verify(lib.summary.find("1 skipped")!=std::string::npos && lib.cards.size()==3 && !candidate);
        dispatch("libnextslot");
        settle();
        verify(lib.cards.size()==2 && lib.pixels[0]!=lib.pixels[1]);
        libraryAction("libfile",root/"ember.json");
        settle();
        verify(candidate && lib.highlight==-1);
        dispatch("libpick0");
        dispatch("libaccept");
        verify(loadingPick && !candidate && !author && lib.open);
        dispatch("libpick1");
        settle();
        verify(candidate && lib.highlight==1 && candidate->asset_name==lib.cards[1].name);
        dispatch("libcancel");
        logFile<<"Manual JSON pick, superseded preview and blocked stale acceptance passed."<<std::endl;
        context->Update();
        auto field=context->GetDocument(0)->GetElementById("query");
        field->Focus();
        auto type=glfwSetCharCallback(window,nullptr);
        glfwSetCharCallback(window,type);
        auto key=glfwSetKeyCallback(window,nullptr);
        glfwSetKeyCallback(window,key);
        for (char c:std::string("EMBER")) type(window,c);
        key(window,GLFW_KEY_ENTER,0,GLFW_PRESS,0);
        verify(pending=="libsearch");
        dispatch(std::exchange(pending,{}));
        settle();
        verify(lib.cards.size()==1 && lib.cards.front().filename=="ember.json");
        dispatch("libpick0");
        settle();
        verify(candidate && !author && history.Dirty());
        dispatch("libcancel");
        verify(!candidate && !author && history.Dirty());
        lib.query="helm";
        dispatch("libsearch");
        settle();
        libraryAction("libvox",root/"bad.json");
        verify(!candidate && !lib.notice.empty() && !author && history.Dirty());
        libraryAction("libvox",file);
        verify(candidate && lib.importing && core.PieceSlot(*candidate)==Slot::MainHand);
        dispatch("libout");
        fs::remove(file);
        dispatch("libturn");
        verify(candidate && !lib.notice.empty() && lib.turns==0 && candidate->offsets[0].z==5);
        std::ofstream(file,std::ios::binary)<<fixtures::weaponVox();
        dispatch("libturn");
        verify(candidate && candidate->offsets[0].z==5 && lib.turns==1 && lib.dimensions.starts_with("17.0 x 681.4 x 187.4"));
        dispatch("libaccept");
        verify(author && history.Dirty() && author->history.Dirty() && project.asset_name=="Beacon");
        dispatch("details");
        context->Update();
        auto name=context->GetDocument(0)->GetElementById("assetname");
        name->Focus();
        type(window,'X');
        key(window,GLFW_KEY_ESCAPE,0,GLFW_PRESS,0);
        verify(pending.empty() && ui.assetText=="Beacon");
        context->Update();
        name->Focus();
        type(window,'Z');
        key(window,GLFW_KEY_ENTER,0,GLFW_PRESS,0);
        verify(pending=="assetname");
        dispatch(std::exchange(pending,{}));
        auto renamed=project.asset_name;
        verify(renamed.size()==7 && renamed.find('Z')!=std::string::npos);
        dispatch("undo");
        verify(project.asset_name=="Beacon");
        dispatch("redo");
        verify(project.asset_name==renamed);
        auto saved=desktop::utf8(root/"saved.json");
        StudioProject restored;
        verify(core.SaveProjectJson(project,saved) && core.LoadProjectJson(saved,restored));
        verify(restored.asset_name==renamed && BuildLodPreview(restored,LodTier{}).cells==BuildLodPreview(project,LodTier{}).cells);
        history.MarkSaved();
        dispatch("cancelpiece");
        verify(!author && history.Dirty() && !project.equipmentStorage());
        libraryAction("library",root);
        dispatch("libnextslot");
        lib.query="helm";
        dispatch("libsearch");
        settle();
        if (weapon) {
            dispatch("libclear");
            settle();
            libraryAction("libvox",file);
            for (int i=0;i<4;++i) dispatch("libout");
            verify(candidate && candidate->offsets[0].z==20 && lib.fit.find("/ 0 clips")!=std::string::npos);
        }
        else dispatch("libpick0");
        settle();
        verify(candidate && lib.cards.size()==(weapon ? 4 : 2) && lib.highlight==(weapon ? -1 : 0));
        dispatch("libside");
        verify(lib.angle==90 && previewCamera.yaw_deg==90);
        dispatch("libfront");
        verify(lib.angle==0 && previewCamera.yaw_deg==0);
        logFile<<"Isolated helmet search, slot filter, preview rollback, failed and successful weapon rotation, rename input, undo/redo, reload and Hero restoration passed.\n";
    }

    void checkColorInput() {
        auto* doc=context->GetDocument(0);
        auto move=glfwSetCursorPosCallback(window,nullptr);
        auto button=glfwSetMouseButtonCallback(window,nullptr);
        auto key=glfwSetKeyCallback(window,nullptr);
        auto type=glfwSetCharCallback(window,nullptr);
        glfwSetCursorPosCallback(window,move);
        glfwSetMouseButtonCallback(window,button);
        glfwSetKeyCallback(window,key);
        glfwSetCharCallback(window,type);
        auto count=history.UndoCount();
        auto before=project.material_lut.at(materialIndex);
        for (auto id:{"sv","hue"}) {
            auto* field=doc->GetElementById(id);
            auto origin=field->GetAbsoluteOffset();
            auto point=[&](float t){move(window,origin.x+field->GetClientWidth()*.65f,origin.y+field->GetClientHeight()*t);};
            point(.4f);
            button(window,GLFW_MOUSE_BUTTON_LEFT,GLFW_PRESS,0);
            point(.5f);
            point(.23f);
            if (!previewMaterial || history.UndoCount()!=count || path || dragging)
                throw std::runtime_error("Color drag did not stay in preview");
            button(window,GLFW_MOUSE_BUTTON_LEFT,GLFW_RELEASE,0);
            context->Update();
            if (history.UndoCount()!=++count || previewMaterial) throw std::runtime_error("Color drag history failed");
        }
        auto after=project.material_lut.at(materialIndex);
        auto enter=[&](const char* value,int accept) {
            doc->GetElementById("hex-input")->Focus();
            key(window,GLFW_KEY_A,0,GLFW_PRESS,GLFW_MOD_CONTROL);
            for (;*value;++value) type(window,*value);
            key(window,accept,0,GLFW_PRESS,0);
            if (!pending.empty()) dispatch(std::exchange(pending,{}));
            context->Update();
        };
        enter("badHEX",GLFW_KEY_ENTER);
        if (history.UndoCount()!=count || ui.hexText!="badHEX") throw std::runtime_error("Invalid hex accepted");
        enter("#123abc",GLFW_KEY_ESCAPE);
        if (history.UndoCount()!=count || ui.hexText=="#123abc") throw std::runtime_error("Hex cancel failed");
        enter("#26B6CD",GLFW_KEY_ENTER);
        auto expected=before;
        expected.albedo_rgb={38/255.f,182/255.f,205/255.f};
        if (project.material_lut.at(materialIndex)!=expected || ui.hexText!="#26b6cd" || history.UndoCount()!=count+1)
            throw std::runtime_error("Hex precision or material preservation failed");
        dispatch("undo");
        if (project.material_lut.at(materialIndex)!=after) throw std::runtime_error("Hex undo failed");
        dispatch("redo");
        if (project.material_lut.at(materialIndex)!=expected) throw std::runtime_error("Hex redo failed");
        logFile<<"SV and hue drag preview, one edit per release, hex validation, cancel, exact RGB and undo/redo passed."<<std::endl;
    }

    void checkWorkspaceInput(const std::wstring& option) {
        auto click=[&](const char* id,const char* expected) {
            auto* button=context->GetDocument(0)->GetElementById(id);
            if (!button) throw std::runtime_error(id);
            button->ScrollIntoView(false);
            context->Update();
            context->ProcessMouseMove(int(button->GetAbsoluteLeft()+button->GetClientWidth()/2),
                                      int(button->GetAbsoluteTop()+button->GetClientHeight()/2),0);
            context->ProcessMouseButtonDown(0,0);
            context->ProcessMouseButtonUp(0,0);
            if (pending!=expected) throw std::runtime_error(std::string("Click failed: ")+id);
            dispatch(std::exchange(pending,{}));
            ui.History(history,parked && parked->history.Dirty(),author && author->history.Dirty());
            context->Update();
        };
        if (option.starts_with(L"--ui-heroes")) {
            auto verify=[](bool ok){ if (!ok) throw std::runtime_error("Hero chooser regression"); };
            click("new-body","new");
            verify(!ui.heroes.empty() && ui.heroChoice==0);
            for (int i=int(ui.heroes.size())-1;i>=0;--i) {
                click(("hero-"+std::to_string(i)).c_str(),("herochoice"+std::to_string(i)).c_str());
                verify(ui.heroChoice==i && ui.baseCells==heroTemplates[i].bodyCells());
                logFile<<ui.base.name<<" / "<<ui.baseCells<<" stored / "<<125000-ui.baseCells<<" free"<<std::endl;
            }
            if (option.find(L"armor")!=std::wstring::npos)
                throw std::runtime_error("Retired chooser option. Open a saved armor project by path.");
            if (option.find(L"rowan")!=std::wstring::npos || option.find(L"casual")!=std::wstring::npos) {
                auto name=option.find(L"casual")!=std::wstring::npos ? "Alden-Casual" : "Rowan";
                auto found=std::ranges::find(ui.heroes,name,&LibraryCard::filename);
                verify(found!=ui.heroes.end());
                int i=int(found-ui.heroes.begin());
                click(("hero-"+std::to_string(i)).c_str(),("herochoice"+std::to_string(i)).c_str());
            }
            if (option.find(L"create")==std::wstring::npos) return;
            auto gear=bodyPreview->equipmentStorage();
            click("create-hero","basecreate");
            verify(!ui.creating && history.Dirty() && !project.runtimePreview && !history.UndoCount());
            auto hair=std::ranges::find(project.layers,VoxelLayerKind::HairAndAppendages,&VoxelLayer::kind);
            verify(hair!=project.layers.end() && hair->visible);
            int index=int(hair-project.layers.begin());
            dispatch("eye"+std::to_string(index));
            verify(!project.layers[index].visible && history.UndoCount()==1);
            if (option.find(L"scalp")!=std::wstring::npos) {
                dispatch("face"); dispatch("light6"); return;
            }
            dispatch("undo");
            verify(project.layers[index].visible && history.Dirty());
            dispatch("stacknew");
            auto count=project.layers.size();
            verify(count==heroTemplates.at(ui.heroChoice).layers.size()+1);
            auto folder=fs::temp_directory_path()/("studio-hero-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            verify(fs::create_directory(folder));
            auto file=folder/"edited.json";
            verify(!bundled(file) && bundled(heroFolder/"Rowan.json"));
            verify(core.SaveProjectJson(project,desktop::utf8(file)));
            history.MarkSaved();
            load(file,false,false);
            fs::remove(file);
            fs::remove(folder);
            verify(!history.Dirty() && project.layers.size()==count && project.bodyCells()==ui.baseCells &&
                   project.equipmentStorage()==gear);
            context->Update();
            auto angle=[&](const char* id,const char* action,float yaw) {
                click(id,action);
                verify(camera.orthographic && !controls.spin && camera.pitch_deg==0 && camera.yaw_deg==yaw);
            };
            angle("left-view","axis8",-90);
            angle("right-view","axis5",90);
            angle("back-view","axis7",180);
            angle("front-view","axis4",0);
            click("face-view","face");
            click("studio-soft","light6");
            verify(controls.focus==2 && controls.environment==6 && camera.yaw_deg==0);
            logFile<<"Create, hair hide/undo, add layer, save/reopen, four views and portrait passed."<<std::endl;
            return;
        }
        if (option.starts_with(L"--ui-view")) {
            auto key=glfwSetKeyCallback(window,nullptr);
            glfwSetKeyCallback(window,key);
            auto press=[&](int code) {key(window,code,0,GLFW_PRESS,0); key(window,code,0,GLFW_RELEASE,0);};
            click("featured-1","featured1");
            if (materialIndex!=ui.featured[1] || controls.panel!=2) throw std::runtime_error("Palette routing failed");
            context->GetDocument(0)->GetElementById("swatchname")->Focus();
            press(GLFW_KEY_F10);
            if (!pending.empty()) throw std::runtime_error("View shortcut during typing");
            click("character-tab","details");
            click("portrait","portrait");
            if (controls.panel!=3 || controls.focus!=2) throw std::runtime_error("Portrait route failed");
            click("add-layer","stacknew");
            auto edits=history.UndoCount();
            auto distance=camera.distance_m;
            press(GLFW_KEY_F10);
            if (pending!="viewonly") throw std::runtime_error("F10 shortcut failed");
            dispatch(std::exchange(pending,{}));
            context->Update();
            press(GLFW_KEY_ESCAPE);
            if (!ui.viewing || pending!="viewonly") throw std::runtime_error("Escape shortcut failed");
            dispatch(std::exchange(pending,{}));
            context->Update();
            click("view-toggle","viewonly");
            click("restore","viewonly");
            if (ui.viewing || !history.Dirty() || history.UndoCount()!=edits || camera.distance_m!=distance)
                throw std::runtime_error("View failed to preserve workspace");
            click("preferences","settings");
            press(GLFW_KEY_F10);
            if (!pending.empty() || ui.viewing || !ui.settings) throw std::runtime_error("View shortcut inside Settings");
            click("done","settings");
            click("undo-action","undo");
            if (history.UndoCount()!=edits-1) throw std::runtime_error("Undo lost after viewing");
            click("character-tab","details");
            click("studio-starry","light0");
            click("studio-soft","light6");
            if (controls.environment!=6) throw std::runtime_error("Soft studio selection failed");
            click("studio-matte","light5");
            click("stats-toggle","stats");
            logFile<<"View round trip, palette, portrait, typing, history and lighting passed."<<std::endl;
        }
        click("sculpt-tab","sculpt");
        click("paint-tool","tool2");
        click("mirror-toggle","mirror");
        if (!controls.layersOpen || !controls.mirror || controls.tool!=2)
            throw std::runtime_error("Sculpt routing failed");
        click("preferences","settings");
        bool previous=ui.telemetry, dirtyBefore=history.Dirty();
        click("timing","prefstats");
        if (preference(L"Telemetry",previous)==previous || history.Dirty()!=dirtyBefore)
            throw std::runtime_error("Preference persistence failed");
        click("timing","prefstats");
        if (preference(L"Telemetry",!previous)!=previous || history.Dirty()!=dirtyBefore) throw std::runtime_error("Settings restoration failed");
        click("done","settings");
        if (option.starts_with(L"--ui-close") || option.starts_with(L"--ui-materials") || option.starts_with(L"--ui-layers")) {
            click("width-5","size5");
            click("sphere","shape1");
            if (brush.brush_size_voxels!=5 || brush.shape!=BrushShape::Sphere) throw std::runtime_error("Brush choices failed");
            if (option.starts_with(L"--ui-layers")) {
                click("color-fold","foldcolor");
                click("stack-fold","foldstack");
                click("stack-fold","foldstack");
                if (ui.colorOpen || !ui.stackOpen) throw std::runtime_error("Section toggle failed");
                click("color-fold","foldcolor");
                if (!ui.colorOpen) throw std::runtime_error("Cannot restore material editor");
                click("tool-0","tool0");
                auto n=project.layers.size();
                click("add-layer","stacknew");
                if (project.layers.size()!=n+1 || controls.layer!=project.sculptIndex()) throw std::runtime_error("Layer creation failed");
                click("undo-action","undo");
                if (project.layers.size()!=n) throw std::runtime_error("Layer undo failed");
                dispatch("redo");
                context->Update();
                auto doc=context->GetDocument(0);
                auto last=doc->GetElementById("delete-layer");
                auto key=glfwSetKeyCallback(window,nullptr);
                glfwSetKeyCallback(window,key);
                doc->GetElementById("clear-layer")->Focus();
                key(window,GLFW_KEY_TAB,0,GLFW_PRESS,0);
                key(window,GLFW_KEY_TAB,0,GLFW_RELEASE,0);
                context->Update();
                if (!last || context->GetFocusElement()!=last) throw std::runtime_error("Last layer action not reachable");
                context->ProcessMouseMove(int(last->GetAbsoluteLeft()+12),int(last->GetAbsoluteTop()+12),0);
                if (!last->IsPseudoClassSet("hover")) throw std::runtime_error("Layer action outside scroll area");
                click("camera-fold","foldcamera");
                click("camera-fold","foldcamera");
                if (!ui.cameraOpen) throw std::runtime_error("Cannot restore camera");
                if (option.starts_with(L"--ui-layers-folded")) {
                    click("stack-fold","foldstack");
                    click("camera-fold","foldcamera");
                }
                logFile<<"Layer controls, section restoration and keyboard scroll passed.\n";
            } else {
                showDetail();
                context->Update();
                click("quick-4","choosemat4");
                click("quick-5","choosemat5");
                if (materialIndex!=5 || brush.active_material_id!=project.material_lut[5].id) throw std::runtime_error("Quick palette failed");
                if (option.starts_with(L"--ui-materials")) click("materials-tab","materials");
                else click("face-view","face");
                checkColorInput();
            }
            context->GetDocument(0)->GetElementById("tools")->SetScrollTop(0);
            context->GetDocument(0)->GetElementById("inspector")->SetScrollTop(0);
        }
        if (option.starts_with(L"--ui-color")) {
            if (option.starts_with(L"--ui-color-classic")) {
                click("character-tab","details");
                click("switch-grid","grid");
            } else {
                click("equipment-tab","assembly");
                click("kit2","slot2");
                click("new-draft","draft");
            }
            click("materials-tab","materials");
            checkColorInput();
        }
        if (option.starts_with(L"--ui-home") || option.starts_with(L"--ui-export")) {
            auto root=fs::temp_directory_path()/("studio-project-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            if (!fs::create_directory(root)) throw std::runtime_error("Cannot isolate project fixtures");
            struct Cleanup {
                fs::path folder;
                ~Cleanup() { std::error_code ec; fs::remove_all(folder,ec); }
            } cleanup{root};
            recentFile=root/"recent.txt";
            auto key=glfwSetKeyCallback(window,nullptr);
            glfwSetKeyCallback(window,key);
            auto escape=[&] {
                key(window,GLFW_KEY_ESCAPE,0,GLFW_PRESS,0);
                if (pending.empty()) throw std::runtime_error("Missing Escape action");
                dispatch(std::exchange(pending,{}));
                context->Update();
            };
            auto publish=[&](std::string stem) {
                auto folder=root/stem;
                fs::create_directory(folder);
                auto file=folder/"Character.wolchar";
                auto json=folder/"Character.json";
                auto count=history.UndoCount();
                auto deadline=glfwGetTime()+10;
                while (!report && glfwGetTime()<deadline) {
                    pollRig();
                    glfwWaitEventsTimeout(.002);
                }
                context->Update();
                if (!report || !report->IsValidForExport()) throw std::runtime_error("Preflight unavailable");
                captureExport.clear();
                click("publish","publish");
                if (ui.exported || !ui.exporting || fs::exists(file)) throw std::runtime_error("Export cancel failed");
                captureExport=file;
                click("publish","publish");
                if (!ui.exported || history.UndoCount()!=count) throw std::runtime_error("Pair export failed / "+ui.exportMessage);
                click("publish","publish");
                captureExport.clear();
                if (ui.exported) throw std::runtime_error("Pair collision overwrote files");
                StudioProject editable,runtime;
                if (!core.LoadProjectJson(desktop::utf8(json),editable) || !core.LoadRuntime(desktop::utf8(file),runtime) ||
                    editable.grid!=project.grid || runtime.grid!=project.grid ||
                    BuildLodPreview(editable,LodTier{}).cells!=BuildLodPreview(runtime,LodTier{}).cells)
                    throw std::runtime_error("Export pair reload failed");
            };
            click("character-tab","details");
            click("switch-grid","grid");
            click("export-tab","pair");
            publish("Classic mannequin");
            escape();
            click("home-tab","home");
            click("recent-0","recent0");
            if (ui.home || project.grid!=GridProfile::Classic || history.Dirty())
                throw std::runtime_error("Clean recent project did not reopen");
            dispatch("assembly");
            dispatch("equip");
            dispatch("grid");
            context->Update();
            click("equipment-tab","assembly");
            click("equip-all","set");
            click("export-tab","pair");
            publish("Meridian Hero");
            escape();
            readRecent();
            if (recent.size()!=2 || ui.recent[0].file!=ui.recent[1].file || ui.recent[0].folder==ui.recent[1].folder)
                throw std::runtime_error("Recent project persistence failed");
            click("home-tab","home");
            click("home-new","new");
            escape();
            if (!ui.home || ui.creating) throw std::runtime_error("Body preview cancel did not restore Home");
            click("recent-1","recent1");
            if (!ui.home || !parked || !parked->history.Dirty() || !history.Dirty() || project.grid!=GridProfile::Hero)
                throw std::runtime_error("Parked document changed on decline");
            click("recent-0","recent0");
            if (!ui.home || !history.Dirty() || !project.equipmentStorage())
                throw std::runtime_error("Active document changed on decline");
            escape();
            if (ui.home || ui.exporting || history.UndoCount()!=1) throw std::runtime_error("Project escape lost history");
            click("home-tab","home");
            if (option.starts_with(L"--ui-export")) click("home-export","pair");
            logFile<<"Hero and Classic pair reload, collisions, recent persistence, Escape, simulated active and parked declines passed."<<std::endl;
        }
        if (option.starts_with(L"--ui-settings")) click("preferences","settings");
        if (option.starts_with(L"--ui-character")) click("character-tab","details");
        if (option.starts_with(L"--ui-classic")) {
            click("character-tab","details");
            click("switch-grid","grid");
            click("equipment-tab","assembly");
            click("classic-alt","second");
            click("equip-single","equip");
            if (core.Equipped(project,Slot::Head)!=2) throw std::runtime_error("Classic kit selection failed");
        }
        if (option.starts_with(L"--ui-base")) {
            click("character-tab","details");
            click("new-body","new");
            click("broad-base","broad");
            click("cancel-base","basecancel");
            if (bodyPreview || history.Dirty() || ui.creating) throw std::runtime_error("Body cancel failed");
            click("new-body","new");
            click("broad-base","broad");
            click("waist-less","waistless");
            if (ui.base.waist!=115 || history.Dirty()) throw std::runtime_error("Proportion preview failed");
            auto slider=context->GetDocument(0)->GetElementById("waist-slider");
            context->ProcessMouseMove(int(slider->GetAbsoluteLeft()+4),int(slider->GetAbsoluteTop()+8),0);
            context->ProcessMouseButtonDown(0,0);
            context->ProcessMouseButtonUp(0,0);
            context->Update();
            if (ui.proportions.waist>=115) throw std::runtime_error("Slider pointer input failed");
            bodyAction("proportions");
            context->Update();
            int before=ui.base.waist;
            slider->Focus();
            auto key=glfwSetKeyCallback(window,nullptr);
            glfwSetKeyCallback(window,key);
            key(window,GLFW_KEY_RIGHT,0,GLFW_PRESS,0);
            key(window,GLFW_KEY_RIGHT,0,GLFW_RELEASE,0);
            context->Update();
            bodyAction("proportions");
            if (ui.base.waist!=before+5 || history.Dirty()) throw std::runtime_error("Slider keyboard input failed");
            logFile<<"Pointer and keyboard proportion preview passed.\n";
        }
        if (option.starts_with(L"--ui-equipment") || option.starts_with(L"--ui-fit") || option.starts_with(L"--ui-lock") ||
            option.starts_with(L"--ui-outfit") || option.starts_with(L"--ui-pose")) {
            click("equipment-tab","assembly");
            click("kit2","slot2");
            if (controls.slot!=2 || history.Dirty()) throw std::runtime_error("Slot selection edited the model");
            click("equip-single","equip");
            if (core.Equipped(project,Slot::Chest)!=1) throw std::runtime_error("Chest equip failed");
            click("undo-action","undo");
            if (core.Equipped(project,Slot::Chest)!=0) throw std::runtime_error("Chest undo failed");
            click("new-draft","draft");
            if (!author || controls.panel!=4) throw std::runtime_error("Craft routing failed");
            if (option.starts_with(L"--ui-fit")) {
                auto offsets=project.offsets;
                click("move-up","nudgeYup");
                if (project.offsets==offsets) throw std::runtime_error("Placement failed");
                click("undo-action","undo");
                if (project.offsets!=offsets || history.RedoCount()!=1) throw std::runtime_error("Placement undo failed");
            } else {
                click("exit-craft","cancelpiece");
                if (author || controls.panel!=0 || history.RedoCount()!=1) throw std::runtime_error("Craft restore failed");
                if (!option.starts_with(L"--ui-equipment")) {
                    click("equip-all","set");
                    for (int i=0;i<int(kSlots.size());++i)
                        if (core.Equipped(project,Slot(i))!=1) throw std::runtime_error("Incomplete outfit");
                    if (option.starts_with(L"--ui-outfit")) {
                        click("ember-finish","finish5");
                        auto& ember=kHeroFinishes[5];
                        auto glow=std::ranges::find(project.material_lut,ember.key,&VoxelMaterialDef::key);
                        if (glow==project.material_lut.end() || glow->albedo_rgb!=ember.rgb)
                            throw std::runtime_error("Finish chip did not apply Ember");
                        click("undo-action","undo");
                        if (history.UndoCount()!=1) throw std::runtime_error("Finish undo failed");
                    }
                    if (option.starts_with(L"--ui-lock")) {
                        auto layer=std::ranges::find(project.layers,"Studio Chest",&VoxelLayer::name);
                        if (layer==project.layers.end() || !history.EditLayer(project,layer-project.layers.begin(),LayerAction::Lock))
                            throw std::runtime_error("Equipment lock failed");
                        refreshSculpt("Chest locked");
                        context->Update();
                        if (context->GetDocument(0)->GetElementById("new-draft")->IsVisible())
                            throw std::runtime_error("Locked slot allowed a new draft");
                    }
                    if (option.starts_with(L"--ui-pose")) {
                        click("inspect-tab","rig");
                        click("walk-pose","pose2");
                        click("show-bones","bones");
                        if (!inspecting() || controls.pose!=2 || controls.bones) throw std::runtime_error("Pose routing failed");
                        click("leave-inspect","editview");
                        if (inspecting() || controls.pose || history.UndoCount()!=1) throw std::runtime_error("Inspection restore failed");
                        click("inspect-tab","rig");
                        click("walk-pose","pose2");
                    }
                }
            }
            logFile<<"Equipment selection, equip and Craft history checks passed."<<std::endl;
        }
        if (option.starts_with(L"--ui-rig")) dispatch("rig");
        if (auto* focused=context->GetFocusElement()) focused->Blur();
        context->ProcessMouseMove(0,0,0);
        if (option.starts_with(L"--ui-home-focus")) {
            auto row=context->GetDocument(0)->GetElementById("recent-0");
            if (!row || !row->Focus()) throw std::runtime_error("Cannot focus recent file");
        }
        logFile<<"Workspace clicks and isolated preference round trip passed."<<std::endl;
    }

    void checkLayerInput() {
        auto name=context->GetDocument(0)->GetElementById("layername");
        auto key=glfwSetKeyCallback(window,nullptr);
        glfwSetKeyCallback(window,key);
        auto type=glfwSetCharCallback(window,nullptr);
        glfwSetCharCallback(window,type);
        auto index=project.sculptIndex();
        auto before=project.layers.at(index).name;
        name->Focus();
        type(window,'X');
        key(window,GLFW_KEY_ESCAPE,0,GLFW_PRESS,0);
        if (!pending.empty() || ui.layerText!=before) throw std::runtime_error("Layer rename cancel failed");
        context->Update();
        name->Focus();
        type(window,'Z');
        key(window,GLFW_KEY_ENTER,0,GLFW_PRESS,0);
        if (pending!="stackname") throw std::runtime_error("Layer Enter failed");
        dispatch(std::exchange(pending,{}));
        if (project.layers.at(index).name.find('Z')==std::string::npos)
            throw std::runtime_error("Layer text binding failed");
        dispatch("undo");
        if (project.layers.at(index).name!=before) throw std::runtime_error("Layer rename undo failed");
        logFile<<"Layer rename Enter, Escape and undo passed.\n";
    }

    void checkMaterialInput() {
        // Exercise the bound controls with a hidden window, including release before the next action.
        auto before=project.material_lut.at(materialIndex);
        auto count=history.UndoCount();
        auto doc=context->GetDocument(0);
        auto name=doc->GetElementById("swatchname");
        auto key=glfwSetKeyCallback(window,nullptr);
        glfwSetKeyCallback(window,key);
        auto type=glfwSetCharCallback(window,nullptr);
        glfwSetCharCallback(window,type);
        name->Focus();
        type(window,'X');
        key(window,GLFW_KEY_ESCAPE,0,GLFW_PRESS,0);
        if (!pending.empty() || project.material_lut.at(materialIndex)!=before ||
            ui.renameText!=before.display_name) throw std::runtime_error("Escape did not cancel rename");
        context->Update();
        name->Focus();
        type(window,'F');
        key(window,GLFW_KEY_ENTER,0,GLFW_PRESS,0);
        if (pending!="rename") throw std::runtime_error("Enter did not schedule rename");
        dispatch(std::exchange(pending,{}));
        auto renamed=project.material_lut.at(materialIndex);
        if (history.UndoCount()!=count+1 || renamed.display_name.find('F')==std::string::npos)
            throw std::runtime_error("Rename did not commit");
        dispatch("undo");
        if (history.UndoCount()!=count || project.material_lut.at(materialIndex)!=before)
            throw std::runtime_error("Rename undo failed");
        dispatch("redo");
        if (project.material_lut.at(materialIndex)!=renamed) throw std::runtime_error("Rename redo failed");
        dispatch("undo");
        doc->GetElementById("inspector")->SetScrollTop(0);
        context->Update();
        auto slider=doc->QuerySelector(".c0");
        auto origin=slider->GetAbsoluteOffset(Rml::BoxArea::Border);
        context->ProcessMouseMove(int(origin.x+30),int(origin.y+8),0);
        context->ProcessMouseButtonDown(0,0);
        updateSliders(false);
        context->ProcessMouseButtonUp(0,0);
        updateSliders(true);
        auto after=project.material_lut.at(materialIndex);
        if (history.UndoCount()!=count+1 || before.albedo_rgb==after.albedo_rgb ||
            before.roughness!=after.roughness) throw std::runtime_error("Slider commit failed");
        dispatch("undo");
        if (project.material_lut.at(materialIndex)!=before) throw std::runtime_error("Slider undo failed");
        dispatch("redo");
        if (project.material_lut.at(materialIndex)!=after) throw std::runtime_error("Slider redo failed");
        logFile<<"GLFW rename Enter/Escape, bound slider commit, undo and redo passed.\n";
    }

    void setupInput() {
        glfwSetWindowUserPointer(window,this);
        glfwSetWindowFocusCallback(window, [](GLFWwindow* w,int focused) {
            if (!focused) {
                auto& a=app(w);
                a.path.reset();
                a.dragging=a.panning=a.movingLight=false;
                a.ui.EndPicker();
            }
        });
        glfwSetWindowSizeCallback(window, [](GLFWwindow* w,int,int){ app(w).path.reset(); });
        glfwSetCursorPosCallback(window, [](GLFWwindow* w, double x, double y) {
            auto& a = app(w);
            RmlGLFW::ProcessCursorPosCallback(a.context,w,x,y,0);
            if (a.ui.DragPicker(float(x),float(y))) {
                a.updateSliders(false);
                a.lastX=x; a.lastY=y;
                return;
            }
            if (a.path) a.extendStroke(x,y);
            if (a.dragging || a.panning || a.movingLight) a.hover.reset();
            if (a.movingLight) {
                a.state.lightYawDegrees=std::remainder(a.state.lightYawDegrees+float(x-a.lastX)*.5f,360.f);
                a.state.lightLift=std::clamp(a.state.lightLift+float(a.lastY-y)/240.f,-1.f,1.f);
            }
            if (a.dragging) {
                a.camera.yaw_deg -= float(x-a.lastX)*.35f;
                a.camera.pitch_deg = std::clamp(a.camera.pitch_deg+float(y-a.lastY)*.3f,-89.f,90.f);
            }
            if (a.panning) {
                int width,height;
                glfwGetWindowSize(w,&width,&height);
                a.viewport->Pan(a.camera,float(x-a.lastX),float(y-a.lastY),height);
            }
            a.lastX = x; a.lastY = y;
        });
        glfwSetMouseButtonCallback(window, [](GLFWwindow* w, int button, int action, int mods) {
            auto& a = app(w);
            RmlGLFW::ProcessMouseButtonCallback(a.context,button,action,mods);
            if (a.movingLight) {
                if (button==GLFW_MOUSE_BUTTON_RIGHT && action==GLFW_RELEASE) {
                    a.movingLight=false;
                    a.ui.Status("Light moved / Shift + R to reset");
                }
                return;
            }
            if (button==GLFW_MOUSE_BUTTON_LEFT && action==GLFW_RELEASE) {
                a.finishStroke();
                a.updateSliders(true);
                a.ui.EndPicker();
            }
            if (a.ui.Dialog() || a.path || a.ui.creating || a.ui.library.open) return;
            if (action==GLFW_PRESS && button==GLFW_MOUSE_BUTTON_LEFT && !a.inspecting() &&
                a.ui.BeginPicker(a.context->GetHoverElement(),float(a.lastX),float(a.lastY))) {
                a.updateSliders(false);
                return;
            }
            if (action == GLFW_PRESS && !a.context->IsMouseInteracting()) a.updateSliders(true);
            if (action == GLFW_RELEASE) { a.dragging = a.panning = false; return; }
            if (a.context->IsMouseInteracting()) return;
            if (a.ui.viewing) {
                a.dragging=button==GLFW_MOUSE_BUTTON_LEFT;
                a.panning=button==GLFW_MOUSE_BUTTON_RIGHT;
                if ((a.dragging || a.panning) && a.controls.spin) a.dispatch("spin");
                return;
            }
            if (button==GLFW_MOUSE_BUTTON_RIGHT && (mods&GLFW_MOD_SHIFT) && !a.dragging) {
                a.movingLight=true;
                return;
            }
            if (a.inspecting() && button==GLFW_MOUSE_BUTTON_LEFT &&
                ((a.controls.panel==3 && !(mods&GLFW_MOD_ALT)) ||
                 (a.controls.panel==2 && (mods&(GLFW_MOD_SHIFT|GLFW_MOD_CONTROL))))) {
                a.ui.Status("Leave inspection and choose LOD 0 to edit");
                return;
            }
            if (a.controls.panel==3 && button==GLFW_MOUSE_BUTTON_LEFT && !(mods&GLFW_MOD_ALT)) {
                auto hit=a.pick();
                if (!hit) { a.ui.Status("Click a voxel on the mannequin"); return; }
                if ((mods&GLFW_MOD_SHIFT) && a.project.grid==GridProfile::Hero) {
                    auto cells=a.project.selection;
                    if (!cells.erase(hit->position)) cells.insert(hit->position);
                    if (a.history.Select(a.project,std::move(cells)))
                        a.refreshSculpt(a.project.selection.empty() ? "Mask cleared" : "Selection changed");
                    else a.ui.Status("Selection limit reached");
                    return;
                }
                if (a.brush.active_tool==SculptTool::Eyedropper) {
                    int index=a.core.MaterialAt(a.project,hit->position,false);
                    if (index<0) { a.ui.Status(a.core.LastError()); return; }
                    a.selectMaterial(index);
                    a.dispatch("tool2");
                    a.ui.Status("Sampled "+a.original.display_name+" - Paint ready");
                } else if (a.controls.strokeMode==2) {
                    if (a.history.Fill(a.project,*hit,a.brush,a.visible)) a.refreshSculpt("Fill applied");
                    else a.ui.Status("No fill. Check matching surface, locks and 4096-cell limit.");
                } else {
                    if (a.controls.spin) a.dispatch("spin");
                    a.panning=false;
                    a.path.emplace(a.lastX,a.lastY,*hit);
                    a.previewDirty=true;
                }
                return;
            }
            if (!a.author && a.controls.panel==2 && button==GLFW_MOUSE_BUTTON_LEFT && (mods & (GLFW_MOD_SHIFT|GLFW_MOD_CONTROL))) {
                auto hit=a.pick();
                if (!hit) { a.ui.Status("Click a voxel on the model"); return; }
                bool unique=(mods&GLFW_MOD_CONTROL)!=0;
                int index=unique ? a.history.MakeUnique(a.core,a.project,hit->position) :
                                   a.core.MaterialAt(a.project,hit->position,false);
                if (index<0) { a.ui.Status(a.core.LastError()); return; }
                if (unique) a.viewport->UploadProjectVoxels(a.project,LodTier::Lod0_2_5cm);
                a.selectMaterial(index);
                a.ui.Project(a.project,unique ? "Single voxel material created" : "Shared material selected");
                return;
            }
            a.dragging = button == GLFW_MOUSE_BUTTON_LEFT;
            a.panning = button == GLFW_MOUSE_BUTTON_RIGHT;
            if ((a.dragging || a.panning) && a.controls.spin) a.dispatch("spin");
        });
        glfwSetScrollCallback(window, [](GLFWwindow* w, double, double y) {
            auto& a = app(w);
            if (a.context->IsMouseInteracting()) {
                RmlGLFW::ProcessScrollCallback(a.context,y,0);
                return;
            }
            if (a.ui.Dialog() || a.ui.creating || a.ui.library.open || a.path) return;
            a.hover.reset();
            float size = a.viewport->FramingHeight();
            a.camera.distance_m = std::clamp(a.camera.distance_m*std::pow(.89f,float(y)),12.f*a.project.voxelMeters(),7.f*size);
        });
        glfwSetCharCallback(window, [](GLFWwindow* w,unsigned int code) {
            RmlGLFW::ProcessCharCallback(app(w).context,code);
        });
        glfwSetKeyCallback(window, [](GLFWwindow* w, int key, int, int action, int mods) {
            auto context=app(w).context;
            auto focus=context->GetFocusElement();
            auto& studio=app(w);
            if (studio.ui.viewing) {
                if (action==GLFW_PRESS && (key==GLFW_KEY_ESCAPE || key==GLFW_KEY_F10)) studio.pending="viewonly";
                if (action==GLFW_PRESS && key==GLFW_KEY_F12) studio.screenshot=true;
                return;
            }
            bool dialog=app(w).ui.Dialog() && !app(w).ui.creating;
            if (dialog && key==GLFW_KEY_ESCAPE && action==GLFW_PRESS) {
                app(w).pending=app(w).ui.settings ? "settings" : "back";
                return;
            }
            if (key==GLFW_KEY_TAB || (focus && focus->IsClassSet("range") &&
                    (key==GLFW_KEY_LEFT || key==GLFW_KEY_RIGHT))) {
                RmlGLFW::ProcessKeyCallback(context,key,action,mods);
                if (key==GLFW_KEY_TAB && action!=GLFW_RELEASE && context->GetFocusElement())
                    context->GetFocusElement()->ScrollIntoView(Rml::ScrollIntoViewOptions(Rml::ScrollAlignment::Nearest));
                return;
            }
            if (dialog ||
                (focus && focus->GetTagName()=="button" && key==GLFW_KEY_ENTER)) {
                if (key==GLFW_KEY_ENTER && focus && focus->GetTagName()=="button") {
                    if (action==GLFW_PRESS && !focus->HasAttribute("disabled")) focus->Click();
                } else RmlGLFW::ProcessKeyCallback(context,key,action,mods);
                return;
            }
            if (focus && focus->GetId()=="hex-input") {
                if (action==GLFW_PRESS && (key==GLFW_KEY_ENTER || key==GLFW_KEY_ESCAPE)) {
                    if (key==GLFW_KEY_ENTER) app(w).pending="applyhex";
                    else app(w).ui.CancelHex();
                    focus->Blur();
                } else RmlGLFW::ProcessKeyCallback(context,key,action,mods);
                return;
            }
            if (app(w).ui.creating) {
                if (action==GLFW_PRESS && key==GLFW_KEY_ESCAPE) app(w).pending="basecancel";
                else if (focus && focus->GetId()=="basename") {
                    if (key==GLFW_KEY_ENTER) focus->Blur();
                    else RmlGLFW::ProcessKeyCallback(context,key,action,mods);
                }
                return;
            }
            if (app(w).ui.library.open || (focus && focus->GetId()=="assetname")) {
                if (action==GLFW_PRESS && (key==GLFW_KEY_ENTER || key==GLFW_KEY_ESCAPE)) {
                    auto& a=app(w);
                    if (key==GLFW_KEY_ENTER) a.pending=a.ui.library.open ? "libsearch" : "assetname";
                    else if (a.ui.library.open) a.pending=(a.candidate || a.loadingPick) ? "libcancel" : "libclose";
                    else a.ui.Project(a.project,"Name unchanged");
                    if (focus) focus->Blur();
                } else if (focus && (focus->GetId()=="query" || focus->GetId()=="assetname"))
                    RmlGLFW::ProcessKeyCallback(context,key,action,mods);
                return;
            }
            if (focus && (focus->GetId()=="swatchname" || focus->GetId()=="layername")) {
                if (action==GLFW_PRESS && (key==GLFW_KEY_ENTER || key==GLFW_KEY_ESCAPE)) {
                    if (key==GLFW_KEY_ENTER) app(w).pending=focus->GetId()=="layername" ? "stackname" : "rename";
                    else if (focus->GetId()=="layername") {
                        app(w).selectLayer(app(w).controls.layer);
                        app(w).ui.Controls(app(w).controls);
                    }
                    else app(w).ui.SelectMaterial(app(w).project,app(w).materialIndex);
                    focus->Blur();
                } else RmlGLFW::ProcessKeyCallback(context,key,action,mods);
                return;
            }
            if (action != GLFW_PRESS) return;
            auto& a = app(w);
            if (key==GLFW_KEY_F10 && !mods && !a.path && !a.dragging && !a.panning && !a.movingLight &&
                glfwGetMouseButton(w,GLFW_MOUSE_BUTTON_LEFT)!=GLFW_PRESS && a.pending.empty()) a.pending="viewonly";
            if (key==GLFW_KEY_ESCAPE) a.path.reset();
            if (mods & GLFW_MOD_CONTROL) {
                if (key == GLFW_KEY_Z) a.pending = (mods&GLFW_MOD_SHIFT) ? "redo" : "undo";
                if (key == GLFW_KEY_Y) a.pending = "redo";
                if (key == GLFW_KEY_N) a.pending = "new";
                if (key == GLFW_KEY_O) a.pending = "open";
                if (key == GLFW_KEY_I) a.pending = "import";
                if (key == GLFW_KEY_E) a.pending = "pair";
                if (key == GLFW_KEY_S) a.pending = "save";
            } else {
                if (key>=GLFW_KEY_F1 && key<=GLFW_KEY_F4) a.pending="lod"+std::to_string(key-GLFW_KEY_F1);
                if (key == GLFW_KEY_F) a.pending="focuscell";
                if (key == GLFW_KEY_O) a.pending="projection";
                if (key == GLFW_KEY_V && a.author) a.pending="volume";
                if (key == GLFW_KEY_B && a.author) a.pending="framevolume";
                if (key>=GLFW_KEY_4 && key<=GLFW_KEY_7) a.pending="axis"+std::to_string(key-GLFW_KEY_0);
                if (key == GLFW_KEY_R) a.pending = (mods&GLFW_MOD_SHIFT) ? "resetlight" : "reset";
                if (key == GLFW_KEY_1) a.pending = "body";
                if (key == GLFW_KEY_2) a.pending = "torso";
                if (key == GLFW_KEY_3) a.pending = "face";
                if (key == GLFW_KEY_SPACE) a.pending = "spin";
                if (key == GLFW_KEY_F12) a.screenshot = true;
            }
        });
        glfwSetDropCallback(window, [](GLFWwindow* w, int count, const char** paths) {
            if (count > 0 && !app(w).ui.viewing && !app(w).ui.Dialog() && !app(w).ui.creating && !app(w).ui.library.open) app(w).dropped = fs::u8path(paths[0]);
        });
    }

    void openPath(const fs::path& file) {
        auto ext = file.extension().wstring();
        if (!_wcsicmp(ext.c_str(),L".vox")) load(file,true,!captureMode);
        else if (!_wcsicmp(ext.c_str(),L".json") || !_wcsicmp(ext.c_str(),L".wolchar")) load(file,false,false);
        else throw std::runtime_error("Use a .vox model, .json project or .wolchar package.");
    }

    void processDrop() {
        if (dropped.empty()) return;
        if (ui.viewing || (inspecting() && !project.runtimePreview) || ui.Dialog() || ui.creating || ui.library.open) dropped.clear();
        if (!dropped.empty()) openPath(std::exchange(dropped,{}));
    }

    void checkGridDrops() {
        auto verify=[](bool ok) { if (!ok) throw std::logic_error("Cross-grid drop regression"); };
        auto folder=fs::temp_directory_path()/("studio-drop-"+std::to_string(GetCurrentProcessId()));
        auto hero=folder/L"Hero-\u03b1.json",classic=folder/"Classic.json";
        auto callback=glfwSetDropCallback(window,nullptr);
        glfwSetDropCallback(window,callback);
        verify(callback!=nullptr);
        auto drop=[&](const fs::path& file) {
            auto name=desktop::utf8(file);
            const char* path=name.c_str();
            callback(window,1,&path);
            verify(dropped==file);
            processDrop();
            verify(dropped.empty());
        };
        verify(fs::create_directory(folder));
        try {
            verify(core.SaveProjectJson(project,desktop::utf8(hero)));
            verify(core.SaveProjectJson(core.CreateDefaultPlaceholderProject(),desktop::utf8(classic)));
            dispatch("stacknew");
            auto layers=project.layers.size();
            drop(classic);
            verify(project.grid==GridProfile::Classic && parked && parked->history.Dirty());
            dispatch("key0");
            verify(history.Dirty());
            bool failed=false;
            try { drop(folder/"missing.json"); }
            catch (const std::runtime_error&) { failed=true; }
            verify(failed && dropped.empty() && history.Dirty() && parked && parked->history.Dirty());
            // Capture mode declines replacement of the active or parked target.
            drop(classic);
            drop(hero);
            verify(project.grid==GridProfile::Classic && history.Dirty() && parked && parked->project.layers.size()==layers);
            dispatch("grid");
            drop(classic);
            verify(project.grid==GridProfile::Hero && history.Dirty() && parked && parked->history.Dirty());
            verify(history.Undo(project) && project.layers.size()==layers-1 && history.Redo(project));
            verify(core.SaveProjectJson(project,desktop::utf8(folder/"edited.json")));
            history.MarkSaved();
            dispatch("grid");
            verify(project.grid==GridProfile::Classic && history.Undo(project) && history.Redo(project));
            drop(hero);
            verify(project.grid==GridProfile::Hero && !history.Dirty() && parked && parked->history.Dirty());
            verify(project.layers.size()==layers-1);
        } catch (...) {
            std::error_code ec;
            fs::remove_all(folder,ec);
            throw;
        }
        fs::remove_all(folder);
    }

public:
    Workstation(GLFWwindow* w, Rml::Context* c, const fs::path& base) :
        viewport(makeViewport(base/"shaders")), window(w), context(c) {
        heroFolder=base/"presets";
        if (!viewport->Initialize(1,1)) throw std::runtime_error("Shadow framebuffer unavailable.");
        ui.Initialize(*context,desktop::utf8(base/"ui"/"workstation.rml"),
                      [this](std::string command){ pending = command; });
        try {
            presets=LoadMaterialPresets(desktop::utf8(base/"data"/"materials_palette.json"));
            ui.ShowPreset(presets.front());
        } catch (const std::exception& e) {
            ui.presetName="Unavailable";
            logFile<<e.what()<<std::endl;
        }
        setupInput();
    }

    void checkBody(const std::wstring& option) {
        auto verify=[](bool ok){ if (!ok) throw std::runtime_error("New Hero regression"); };
        auto shell=project.bodyCells();
        dispatch("stacknew");
        verify(history.Dirty());
        dispatch("new");
        dispatch("broad");
        dispatch("waistless");
        verify(ui.base.waist==115 && ui.creating && shell==project.bodyCells());
        context->Update();
        auto field=context->GetDocument(0)->GetElementById("basename");
        field->Focus();
        auto type=glfwSetCharCallback(window,nullptr);
        glfwSetCharCallback(window,type);
        auto key=glfwSetKeyCallback(window,nullptr);
        glfwSetKeyCallback(window,key);
        type(window,'Z');
        verify(ui.base.name.find('Z')!=std::string::npos);
        auto custom=ui.base;
        auto folder=fs::temp_directory_path()/("studio-base-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        verify(fs::create_directory(folder));
        auto file=folder/"named.json";
        bodyAction("basesave",file);
        dispatch("standard");
        bodyAction("baseload",file);
        fs::remove(file);
        fs::remove(folder);
        verify(ui.base==custom);
        dispatch("basecreate");
        verify(ui.creating && history.Dirty() && project.bodyCells()==shell);
        key(window,GLFW_KEY_ESCAPE,0,GLFW_PRESS,0);
        verify(pending=="basecancel");
        dispatch(std::exchange(pending,{}));
        verify(!ui.creating && history.Dirty() && history.Undo(project) && history.Redo(project));
        dispatch("grid");
        verify(project.grid==GridProfile::Classic);
        dispatch("new");
        dispatch("basecreate");
        verify(ui.creating && parked && parked->history.Dirty() && project.grid==GridProfile::Classic);
        dispatch("basecancel");
        dispatch("grid");
        verify(history.Dirty() && history.Undo(project));
        history.MarkSaved();
        dispatch("new");
        dispatch(option.ends_with(L"broad") ? "broad" : "slender");
        verify(ui.creating && ui.baseCells!=shell);
        if (option.starts_with(L"--base-fit")) {
            auto chest=core.CreateChest(project,2,0);
            dispatch("basecreate");
            verify(!ui.creating && history.Dirty() && project.bodyCells()==ui.baseCells);
            beginCraft(std::move(chest));
            verify(author && (controls.clips>0)==option.ends_with(L"broad"));
            logFile<<"Original chest clips "<<controls.clips<<std::endl;
        }
    }

    void run(StudioRenderer& renderer, const fs::path& capture, const fs::path& input, const std::wstring& captureView) {
        thumbnails=&renderer;
        renderer.library=&ui.library;
        captureMode = !capture.empty();
        if (!captureMode) {
            preferences=desktop::preferenceFile();
            if (!preferences.empty()) {
                recentFile=preferences.parent_path()/"recent.txt";
                readRecent();
            }
        }
        else if (input.wstring().starts_with(L"--ui-")) preferences=capture.wstring()+L".ini";
        ui.hints=preference(L"Hints",true);
        ui.telemetry=preference(L"Telemetry",false);
        if (input==L"--classic") replace(core.CreateDefaultPlaceholderProject(),"Classic ready");
        else {
            replace(core.CreateHeroProject(),"Hero ready");
            auto option=input.wstring();
            if (option==L"--new-hero") dispatch("new");
            else if (option==L"--sculpt") dispatch("sculpt");
            else if (captureMode && option.starts_with(L"--ui-")) { /* Click after layout. */ }
            else if (captureMode && option==L"--grid-drops") checkGridDrops();
            else if (captureMode && option.starts_with(L"--pose-")) {
                auto body=core.CreateHeroProject(option.ends_with(L"broad") ?
                    HeroBase{"Broad",110,120,115} : HeroBase{"Slender",85,75,85});
                auto arms=core.CreatePiece(body,Slot::Arms);
                if (!core.MovePiece(arms,{1,0,3},1) || !core.MovePiece(arms,{-2,1,4},-1) ||
                    !core.AttachChest(body,core.CreateChest(body,2,0))) throw std::runtime_error(core.LastError());
                replace(std::move(body),"Pose inspection");
                if (!history.WearChest(core,project,arms)) throw std::runtime_error(core.LastError());
                refreshSculpt("Asymmetric guards");
                auto rest=BuildLodPreview(project,LodTier{}).cells;
                dispatch("rig");
                dispatch("pose2");
                dispatch("undo");
                dispatch("pose4");
                dispatch("viewport");
                if (controls.pose || history.UndoCount()!=1 || !history.Dirty() ||
                    rest!=BuildLodPreview(project,LodTier{}).cells) throw std::runtime_error("Pose changed project");
                if (option.find(L"runtime")!=std::wstring::npos) {
                    auto file=capture;
                    file+=".wolchar";
                    if (!core.ExportPair(project,desktop::utf8(file))) throw std::runtime_error(core.LastError());
                    history.MarkSaved();
                    load(file,false,false);
                    fs::remove(file);
                    fs::remove(file.replace_extension(".json"));
                    if (!project.runtimePreview || rest!=BuildLodPreview(project,LodTier{}).cells)
                        throw std::runtime_error("Runtime preview mismatch");
                    for (auto level:{"lod1","lod2","lod3","lod0"}) dispatch(level);
                    if (option.find(L"coarse")!=std::wstring::npos) dispatch("lod3");
                }
                dispatch("rig");
                dispatch("bones");
                dispatch("mounts");
                dispatch("pivots");
                dispatch(option.starts_with(L"--pose-walk") ? "pose2" :
                         option.starts_with(L"--pose-combat") ? "pose4" : "pose0");
                camera.yaw_deg=-45;
                if (option.find(L"markers")!=std::wstring::npos) {
                    dispatch("pivots"); dispatch("mounts"); dispatch("bones");
                }
            }
            else if (captureMode && option.starts_with(L"--base-")) checkBody(option);
            else if (captureMode && option.starts_with(L"--library")) checkLibrary(option.starts_with(L"--library-weapon"));
            else if (captureMode && option.starts_with(L"--inspect")) checkInspection(option);
            else if (captureMode && option.starts_with(L"--layers")) {
                dispatch("layers");
                dispatch("stacknew");
                ui.layerText="Horns";
                dispatch("stackname");
                auto cells=BuildLodPreview(project,LodTier::Lod0_2_5cm).cells;
                int x=12,y=316;
                while (y>0 && !cells.contains({x,y,0})) --y;
                SculptBrushState add{SculptTool::AddBrush,3,BrushShape::Cube,true};
                for (int step=0;step<8;++step) {
                    if (step==7) add.brush_size_voxels=1;
                    if (!history.Apply(project,{{x,y,0},{x,y+1,0}},add))
                        throw std::runtime_error("Horns stroke failed");
                    y+=add.brush_size_voxels;
                    if (step<6) x+=step<4 ? 1 : -1;
                }
                dispatch("stackdown");
                dispatch("undo");
                dispatch("masklayer");
                if (project.selection.empty() || project.layers.at(project.sculptIndex()).name!="Horns")
                    throw std::runtime_error("Layer controls failed");
                SculptBrushState paint{SculptTool::PaintColor,1,BrushShape::Cube,true};
                paint.active_material_id=3;
                if (!history.Apply(project,{{x,y,0},{x,y+1,0}},paint)) throw std::runtime_error("Tip paint failed");
                auto piece=core.ExtractSelection(project,Slot::Head);
                if (option==L"--layers-piece") {
                    dispatch("eye"+std::to_string(controls.layer));
                    beginCraft(std::move(piece));
                    if (!author || controls.clips) throw std::runtime_error("Horns fit failed");
                    dispatch("layers");
                    dispatch("stackcopy");
                    dispatch("eye"+std::to_string(controls.layer));
                }
                focus(2);
                camera.target_m.y=310*kHeroVoxelMeters;
                camera.distance_m=1.25f;
                refreshSculpt(author ? "Extracted headwear / original hidden" : "Horns / cyan selection");
            } else if (option.starts_with(L"--craft")) {
                if (option.find(L"edited")!=std::wstring::npos) showDetail();
                dispatch("craft");
                controls.slot=2;
                if (option.size()>7 && option[7]>=L'0' && option[7]<=L'7') controls.slot=int(option[7]-L'0');
                if (option.starts_with(L"--craft-all")) {
                    for (int i=0;i<int(Slot::Count);++i) {
                        controls.slot=i;
                        dispatch("draft");
                        if (!author || controls.clips) throw std::runtime_error("Draft failed at slot "+std::to_string(i));
                        dispatch("wear");
                        if (author) throw std::runtime_error(core.LastError());
                    }
                    history.MarkSaved();
                    if (option.ends_with(L"edit")) {
                        if (option.size()>11 && option[11]>=L'0' && option[11]<=L'7') controls.slot=int(option[11]-L'0');
                        dispatch("editgear");
                        if (option.find(L"conflicts")!=std::wstring::npos) dispatch("conflicts");
                    }
                } else dispatch("draft");
                if (captureMode && option.starts_with(L"--craft2-material")) {
                    dispatch("materials");
                    for (int i=0;i<19;++i) dispatch("presetnext");
                    dispatch("addpreset");
                    if (brush.active_material_id!=5) throw std::runtime_error("Preset import failed");
                    ui.renameText="Violet inlay";
                    dispatch("rename");
                    auto grid=BuildLodPreview(project,LodTier::Lod0_2_5cm).cells;
                    std::vector<CellHit> hits;
                    for (auto& [pos,v]:grid) {
                        auto [x,y,z]=pos;
                        if (z>0 && !grid.contains({x,y,z+1}) && std::abs(std::abs(x)*2+std::abs(y-222)-24)<=5)
                            hits.push_back({pos,{x,y,z+1}});
                    }
                    auto paint=brush;
                    paint.active_tool=SculptTool::PaintColor;
                    paint.symmetry_x=false;
                    if (!history.ApplyStroke(project,hits,paint)) throw std::runtime_error("Accent stroke failed");
                    refreshSculpt("Violet inlay / Fifth material painted on fitted chest");
                    pieceView(0);
                    if (option.ends_with(L"wear")) {
                        history.MarkSaved();
                        dispatch("wear");
                        if (author) throw std::runtime_error(core.LastError());
                        dispatch("materials");
                        selectMaterial(int(project.material_lut.size())-1);
                        focus(1);
                    }
                }
                if (captureMode && option==L"--craft3-switch") {
                    dispatch("leftpiece");
                    beginCraft(core.CreatePiece(author->project,Slot::MainHand));
                    if (controls.equipmentSide || brush.equipmentSide || core.PieceSlot(project)!=Slot::MainHand)
                        throw std::runtime_error("Side filter survived a direct draft switch.");
                }
                if (option.find(L"isolated")!=std::wstring::npos) dispatch("guide");
                if (option.find(L"blank")!=std::wstring::npos) dispatch("blank",true);
                if (captureMode && option.starts_with(L"--craft3-fit")) {
                    dispatch("leftpiece");
                    for (int i=0;i<6;++i) dispatch("nudgeXup");
                    dispatch("nudgeYup");
                    dispatch("depthup");
                    dispatch("rightpiece");
                    dispatch("nudgeXdown");
                    dispatch("depthup");
                    dispatch("depthup");
                    dispatch("both");
                    if (project.offsets!=SocketOffsets{Vec3i{6,1,1},Vec3i{-1,0,2}} || controls.clips)
                        throw std::runtime_error("Asymmetric placement failed");
                    if (option.ends_with(L"worn")) {
                        history.MarkSaved();
                        dispatch("wear");
                        if (author) throw std::runtime_error("Asymmetric equip failed");
                    }
                }
                if (captureMode && option==L"--craft3-decline") {
                    auto shell=BuildLodPreview(project,LodTier::Lod0_2_5cm).cells;
                    SculptBrushState paint{SculptTool::PaintColor,1,BrushShape::Cube,false};
                    for (int side:{-1,1}) {
                        auto [pos,v]=*std::ranges::find_if(shell,[&](auto& c){return (c.first.x<0 ? -1 : 1)==side;});
                        paint.active_material_id=v.material_id==4 ? 2 : 4;
                        if (!history.Apply(project,{pos,{pos.x,pos.y,pos.z+1}},paint))
                            throw std::runtime_error("Paired paint fixture failed.");
                    }
                    dispatch("leftpiece");
                    dispatch("depthup");
                    auto before=project;
                    auto count=history.UndoCount();
                    for (auto action:{"refit","blank","gapup","widthdown"}) dispatch(action);
                    if (project.layers[0].bricks!=before.layers[0].bricks || project.layers[1].bricks!=before.layers[1].bricks ||
                        project.material_lut!=before.material_lut || project.offsets!=before.offsets ||
                        project.clearance!=before.clearance || project.widthAdjustment!=before.widthAdjustment ||
                        controls.equipmentSide!=1 || count!=history.UndoCount())
                        throw std::runtime_error("Declined rebuild modified paired edits.");
                    refreshSculpt("Rebuild cancelled / Both sides preserved");
                }
                if (option.find(L"clip")!=std::wstring::npos) for (int i=0;i<6;++i) dispatch("depthup");
                if (option.find(L"cancel")!=std::wstring::npos) {
                    dispatch("cancelpiece");
                    if (author || project.isPiece() || history.UndoCount()!=1 || !history.Dirty())
                        throw std::runtime_error("Cancel failed to restore Hero edits.");
                }
                if (option.find(L"wear")!=std::wstring::npos) dispatch("wear");
                if (captureMode && option.find(L"stroke")!=std::wstring::npos) {
                    dispatch("sculpt");
                    dispatch("tool2");
                    dispatch("size5");
                    selectMaterial(int(project.material_lut.size())-1);
                    if (controls.mirror) dispatch("mirror");
                    if (author) pieceView(0);
                    else {
                        for (auto& layer:project.layers) if (layer.name=="Studio Chest") layer.visible=false;
                        upload();
                        focus(1);
                    }
                    camera.pitch_deg=camera.yaw_deg=0;
                }
                if (captureMode && option==L"--craft2-limits") {
                    auto grid=BuildLodPreview(project,LodTier::Lod0_2_5cm).cells;
                    auto tip=std::ranges::max_element(grid,{},[](auto& e){return e.first.z;})->first;
                    while (tip.z<79) {
                        auto next=tip;
                        ++next.z;
                        if (!history.Apply(project,{tip,next},SculptTool::AddBrush))
                            throw std::runtime_error("Could not reach slot edge.");
                        tip=next;
                    }
                    refreshSculpt("Chest / Add near front limit");
                    if (controls.mirror) dispatch("mirror");
                    dispatch("size3");
                    frameCell(tip);
                    camera.target_m.z+=.5f*project.voxelMeters();
                    camera.yaw_deg=55;
                    camera.pitch_deg=18;
                    camera.orthographic=true;
                }
                if (captureMode && option==L"--craft7-volume") frameVolume();
                if (option.ends_with(L"side")) pieceView(90);
                if (option.ends_with(L"back")) pieceView(180);
                if (option.ends_with(L"front")) pieceView(0);
            } else if (input==L"--meridian" || input==L"--meridian-coral") {
                dispatch("assembly");
                dispatch("set");
                if (input==L"--meridian-coral") {
                    dispatch("finish1");
                    dispatch("finish3");
                    dispatch("finish5");
                }
                controls.focus=-1;
                camera.target_m.y=165*kHeroVoxelMeters;
                camera.distance_m=5.3f;
                camera.yaw_deg=input==L"--meridian-coral" ? 22.f : -12.f;
                ui.Controls(controls);
            } else if (input==L"--detail") {
                dispatch("sculpt");
                showDetail();
            } else if (!input.empty() && input!=L"--hero" && !(captureMode && input==L"--light-test")) openPath(input);
        }
        int width = 0, height = 0, frames = 0;
        if (captureMode && !captureView.empty()) {
            logFile<<"Project "<<project.asset_name<<" / body "<<project.bodyCells()<<" / gear "<<project.equipmentStorage()
                   <<" / materials "<<project.material_lut.size()<<std::endl;
            if (captureView.starts_with(L"face") || captureView.starts_with(L"portrait")) dispatch("face");
            if (captureView.starts_with(L"details")) dispatch("stats");
            if (captureView.find(L"soft")!=std::wstring::npos) dispatch("light6");
            if (captureView.find(L"left")!=std::wstring::npos) dispatch("axis8");
            if (captureView.find(L"profile")!=std::wstring::npos) dispatch("axis5");
            if (captureView.find(L"front")!=std::wstring::npos) dispatch("axis4");
            if (captureView.find(L"back")!=std::wstring::npos) dispatch("axis7");
            if (captureView.find(L"raised")!=std::wstring::npos) camera.pitch_deg=5;
            if (captureView.find(L"tight")!=std::wstring::npos) camera.distance_m*=.83f;
            if (captureView.find(L"starry")!=std::wstring::npos) dispatch("light0");
            if (captureView.starts_with(L"walk") || captureView.starts_with(L"combat") || captureView.starts_with(L"neutral")) {
                dispatch("rig");
                dispatch(captureView.starts_with(L"walk") ? "pose2" : captureView.starts_with(L"combat") ? "pose4" : "pose0");
            }
            if (captureView.find(L"clean")!=std::wstring::npos) dispatch("viewonly");
        }
        if (captureMode && input==L"--light-test") {
            auto move=glfwSetCursorPosCallback(window,nullptr);
            auto button=glfwSetMouseButtonCallback(window,nullptr);
            auto key=glfwSetKeyCallback(window,nullptr);
            glfwSetCursorPosCallback(window,move);
            glfwSetMouseButtonCallback(window,button);
            glfwSetKeyCallback(window,key);
            auto drag=[&] {
                move(window,720,450);
                button(window,GLFW_MOUSE_BUTTON_RIGHT,GLFW_PRESS,GLFW_MOD_SHIFT);
                move(window,530,570);
                button(window,GLFW_MOUSE_BUTTON_RIGHT,GLFW_RELEASE,0);
                if (movingLight || panning || state.lightYawDegrees!=-95 || state.lightLift!=-.5f || history.Dirty())
                    throw std::runtime_error("Light drag failed");
            };
            drag();
            key(window,GLFW_KEY_R,0,GLFW_PRESS,GLFW_MOD_SHIFT);
            dispatch(std::exchange(pending,{}));
            if (state.lightYawDegrees || state.lightLift) throw std::runtime_error("Light reset failed");
            drag();
        }
        float dp = 1;
        double previous = glfwGetTime(), start = previous;
        bool warmed = false;
        for (;;) {
            const double frameStart = glfwGetTime();
            glfwPollEvents();
            if (!pending.empty() || !dropped.empty() || glfwWindowShouldClose(window)) {
                path.reset();
                ui.EndPicker();
            }
            if (path && glfwGetMouseButton(window,GLFW_MOUSE_BUTTON_LEFT)!=GLFW_PRESS) finishStroke();
            updateSliders(!pending.empty() || !dropped.empty() ||
                          glfwGetMouseButton(window,GLFW_MOUSE_BUTTON_LEFT)!=GLFW_PRESS);
            // Close events can arrive in either PollEvents or WaitEventsTimeout.
            if (glfwWindowShouldClose(window)) {
                if ((!history.Dirty() && !(author && author->history.Dirty()) && !(parked && parked->history.Dirty())) ||
                    desktop::confirmDiscard(window,L"Close Studio and discard unsaved character and equipment edits?")) break;
                glfwSetWindowShouldClose(window,GLFW_FALSE);
            }
            if (ui.creating && (ui.proportions.chest!=ui.base.chest || ui.proportions.waist!=ui.base.waist ||
                                ui.proportions.hips!=ui.base.hips)) bodyAction("proportions");
            if (!pending.empty()) dispatch(std::exchange(pending,{}));
            if (loadingPage || loadingPick) pollLibrary();
            try { processDrop(); }
            catch (const std::exception& e) { desktop::error(window,e.what()); }
            int w,h;
            glfwGetFramebufferSize(window,&w,&h);
            if (w <= 0 || h <= 0) { glfwWaitEventsTimeout(.1); continue; }
            if (w != width || h != height) {
                width = w; height = h;
                hover.reset();
                viewport->Resize(w,h);
                renderer.SetViewport(w,h);
                float dpi;
                glfwGetWindowContentScale(window,&dpi,nullptr);
                dp = std::min({w/960.f,h/620.f,std::max(dpi,std::min(w/1450.f,h/900.f))});
                context->SetDensityIndependentPixelRatio(dp);
                context->SetDimensions({w,h});
            }
            double now = glfwGetTime();
            float dt = float(std::min(.1,now-previous));
            previous = now;
            if (controls.spin && !ui.Dialog() && !ui.creating && !ui.library.open) camera.yaw_deg += dt * 20;
            state.preview_lod=LodTier(controls.lod);
            state.backdrop=controls.environment==6 ? StudioBackdrop::Soft :
                           controls.environment==5 ? StudioBackdrop::Matte : StudioBackdrop::Environment;
            state.environment=state.backdrop!=StudioBackdrop::Environment ? ViewportEnvironment::StarrySpace : ViewportEnvironment(controls.environment);
            state.show_scale_ruler = controls.ruler;
            state.show_voxel_edges = controls.edges;
            state.bloom = controls.bloom;
            state.show_rig_joints=controls.rigOpen && controls.pivots;
            state.show_sockets=controls.rigOpen && controls.mounts;
            state.show_bones=controls.rigOpen && controls.bones;
            state.pose=ViewportPose(controls.pose);
            state.show_bounds=controls.rigOpen && !controls.pose && controls.bounds;
            state.volume.reset();
            if (author && showVolume) state.volume=core.PieceVolume(Slot(controls.slot),controls.equipmentSide);
            if (ui.viewing) {
                state.show_scale_ruler=state.show_voxel_edges=state.show_rig_joints=false;
                state.show_sockets=state.show_bones=state.show_bounds=false;
                state.volume.reset();
            }
            if (candidate) {
                state.show_sockets=true;
                state.show_scale_ruler=state.show_rig_joints=state.show_bones=state.show_bounds=false;
            }
            if (ui.creating) {
                state.pose=ViewportPose(0);
                state.preview_lod=LodTier{};
                state.backdrop=StudioBackdrop::Soft;
                state.show_scale_ruler=state.show_voxel_edges=false;
                state.show_rig_joints=state.show_sockets=state.show_bones=state.show_bounds=false;
            }
            auto view=candidate || ui.creating ? previewCamera : camera;
            if (candidate && width/dp<1120.f && !ui.library.importing) view.distance_m*=1.25f;
            viewport->SetCamera(view);
            viewport->SetViewportState(state);
            if (captureMode && !warmed && !frames && input==L"--craft7-workspace") checkWorkspace();
            if (captureMode && !warmed && !frames && (input==L"--craft-all-stroke" || input==L"--craft-all2-stroke-edit"))
                checkStrokes();
            if (captureMode && !warmed && !frames && input==L"--craft-all2-pick-edit") {
                auto sample=[&] {
                    std::map<std::pair<int,int>,Vec3i> hits;
                    for (int y=1;y<10;++y) for (int x=1;x<16;++x)
                        if (auto cell=viewport->PickCell(x/16.f,y/10.f)) hits[{x,y}]=cell->position;
                    return hits;
                };
                auto guided=sample();
                dispatch("guide");
                if (guided.empty() || guided.size()==135 || guided!=sample())
                    throw std::runtime_error("Fit guides changed draft picking.");
                logFile<<"Matched guided and isolated draft picks on 135 rays, "<<guided.size()<<" hits.\n";
                dispatch("guide");
            }
            std::optional<CellHit> hit;
            if (!ui.viewing && !ui.Dialog() && !ui.creating && !ui.library.open && !inspecting() && controls.panel==3 && !dragging && !panning && !movingLight && !context->IsMouseInteracting() &&
                glfwGetWindowAttrib(window,GLFW_HOVERED)) hit=pick();
            if (input==L"--craft2-limits" && !capture.empty()) {
                hit=viewport->PickCell(.5f,.5f);
                if (!hit || hit->adjacent.z!=80) throw std::runtime_error("Expected chest front face.");
            }
            pollRig();
            pollFit();
            if (path || !hit || controls.spin) hover.reset();
            if (path) {
                if (previewDirty) previewStroke(path->hits);
                previewDirty=false;
            } else if (hit) {
                if (hit!=hover) previewStroke({&*hit,1});
                hover=hit;
            } else if (!ui.viewing && !ui.creating && !ui.library.open && !controls.lod && marker) {
                SculptBrushState warning;
                warning.active_tool=SculptTool::SubtractChisel;
                viewport->SetBrushPreview(warning,{*marker});
            } else viewport->SetBrushPreview(brush,{});
            if (!path && !hit) brushHint.clear();
            if (captureMode && input==L"--craft2-limits" && !brushHint.starts_with("18 rejected / Outside slot"))
                throw std::runtime_error("Missing slot rejection hint.");
            int direction=-1;
            if (camera.orthographic && camera.pitch_deg==0 && std::fmod(camera.yaw_deg,90.f)==0)
                direction=(int(std::fmod(camera.yaw_deg,360.f))+360)%360;
            if (ui.direction!=direction) { ui.direction=direction; ui.RefreshDialog(); }
            ui.Workspace(camera.orthographic,showVolume,brushHint);
            viewport->RenderFrame(dt);
            ui.PositionRuler(viewport->Measure(),dp,height);
            renderer.pollKit(ui,controls.panel==0 && !author);
            ui.History(history,parked && parked->history.Dirty(),author && author->history.Dirty());
            context->Update();
            if (captureMode && !warmed && !frames && input.wstring().starts_with(L"--ui-")) checkWorkspaceInput(input.wstring());
            if (captureMode && !warmed && frames==1 && input.wstring().starts_with(L"--ui-close")) {
                auto move=glfwSetCursorPosCallback(window,nullptr);
                auto button=glfwSetMouseButtonCallback(window,nullptr);
                glfwSetCursorPosCallback(window,move);
                glfwSetMouseButtonCallback(window,button);
                auto count=history.UndoCount();
                move(window,width*.47,height*.34);
                button(window,GLFW_MOUSE_BUTTON_LEFT,GLFW_PRESS,0);
                move(window,width*.495,height*.30);
                button(window,GLFW_MOUSE_BUTTON_LEFT,GLFW_RELEASE,0);
                if (history.UndoCount()!=count+1) throw std::runtime_error("Close-up paint stroke failed");
                dispatch("undo");
                dispatch("redo");
                logFile<<"Close-up mirrored paint stroke and history passed."<<std::endl;
            }
            if (captureMode && !warmed && !frames && input==L"--layers-input") checkLayerInput();
            if (captureMode && !warmed && !frames && input==L"--craft2-material-input") checkMaterialInput();
            renderer.BeginFrame();
            context->Render();
            renderer.EndFrame();

            if (screenshot) {
                screenshot = false;
                try {
                    fs::create_directories("output");
                    auto time = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::system_clock::now().time_since_epoch()).count();
                    desktop::capture("output/Studio-" + std::to_string(time) + ".png",width,height);
                    ui.Status("Screenshot saved in output");
                } catch (const std::exception& e) { desktop::error(window,e.what()); }
            }
            ++frames;
            if (!warmed && frames>=2 && now-start > .35) {
                frames = 0; start = now; warmed = true;
            } else if (warmed && now-start >= 1.) {
                double fps=frames/(now-start);
                ui.FrameStats(fps,!capture.empty());
                if (captureMode) {
                    logFile << "Hidden capture (uncapped request, swap interval 0, no host limiter)   "
                            << width << " x " << height << "   " << std::round(fps) << " FPS   "
                            << 1000.0/fps << " ms/frame   "
                            << (bodyPreview ? ui.baseCells : project.integrity.total_shell_voxels) << " shell voxels\n";
                    if (glGetError() != GL_NO_ERROR) throw std::runtime_error("OpenGL error during capture.");
                    captureMode = false;
                }
                frames = 0; start = now;
            } else if (!capture.empty() && !captureMode) {
                desktop::capture(capture,width,height);
                break;
            }
            glfwSwapBuffers(window);
            // Some drivers ignore the requested swap interval. Yield to input
            // instead of continuously saturating the GPU on a static model.
            const double remaining = 1.0/120.0 - (glfwGetTime()-frameStart);
            if (remaining > 0 && capture.empty()) glfwWaitEventsTimeout(remaining);
        }
        viewport->Shutdown();
    }
};

void launch(const fs::path& root, const fs::path& capture, const fs::path& input, const std::wstring& captureView) {
    if (!glfwInit()) throw std::runtime_error("Could not initialize GLFW.");
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,6);
    glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_VISIBLE, capture.empty() ? GLFW_TRUE : GLFW_FALSE);
    glfwWindowHint(GLFW_SAMPLES,4);
    int x, y, w, h;
    glfwGetMonitorWorkarea(glfwGetPrimaryMonitor(),&x,&y,&w,&h);
    int width = capture.empty() ? std::min(1600,w-64) : 1440;
    int height = capture.empty() ? std::min(1000,h-100) : 900;
    if (!capture.empty() && captureView.ends_with(L"-small")) { width=960; height=620; }
    if (!capture.empty() && (input.wstring().starts_with(L"--ui-") || input.wstring().starts_with(L"--library")) && input.wstring().ends_with(L"-small")) { width=960; height=620; }
    auto* window = glfwCreateWindow(width,height,"Voxel Character Studio - v0.8",nullptr,nullptr);
    if (!window) throw std::runtime_error("OpenGL 4.6 Core is required.");
    glfwSetWindowSizeLimits(window,960,620,GLFW_DONT_CARE,GLFW_DONT_CARE);
    glfwMakeContextCurrent(window);
    glfwSwapInterval(capture.empty() ? 1 : 0);
    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress) || !GLAD_GL_VERSION_4_6)
        throw std::runtime_error("Could not load OpenGL 4.6.");
    logFile << glGetString(GL_RENDERER) << "   " << glGetString(GL_VERSION) << std::endl;
    {
        Platform platform(window);
        StudioRenderer renderer;
        if (!renderer) throw std::runtime_error("Could not load RmlUi renderer.");
        Rml::SetSystemInterface(&platform);
        Rml::SetRenderInterface(&renderer);
        if (!Rml::Initialise()) throw std::runtime_error("Could not initialize RmlUi.");
        using namespace Rml::Style;
        if (!Rml::LoadFontFace(desktop::fontPath("segoeui.ttf"),"Studio",FontStyle::Normal,FontWeight::Normal) ||
            !Rml::LoadFontFace(desktop::fontPath("seguisb.ttf"),"Studio",FontStyle::Normal,FontWeight::Bold) ||
            !Rml::LoadFontFace(desktop::fontPath("segmdl2.ttf"),"Symbols",FontStyle::Normal,FontWeight::Normal))
            throw std::runtime_error("Segoe UI and Segoe MDL2 Assets fonts are required.");
        auto* context = Rml::CreateContext("studio",{width,height});
        if (!context) throw std::runtime_error("Could not create studio UI context.");
        Workstation host(window,context,root);
        host.run(renderer,capture,input,captureView);
        Rml::Shutdown();
    }
    glfwDestroyWindow(window);
    glfwTerminate();
}
} // namespace

int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int) {
    int argc;
    auto args = CommandLineToArgvW(GetCommandLineW(),&argc);
    fs::path root = fs::absolute(args[0]).parent_path(), capture, input;
    std::wstring captureView;
    for (int i=1; i<argc; ++i) {
        if (!wcscmp(args[i],L"--capture") && i+1<argc) capture = args[++i];
        else if (!wcscmp(args[i],L"--capture-view") && i+1<argc) captureView=args[++i];
        else input = args[i];
    }
    LocalFree(args);
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if (!capture.empty()) logFile.open(capture.wstring()+L".log");
    try {
        launch(root,capture,input,captureView);
        CoUninitialize();
        return 0;
    } catch (const std::exception& e) {
        logFile << e.what() << std::endl;
        if (capture.empty()) desktop::error(nullptr,e.what());
        return 1;
    }
}
