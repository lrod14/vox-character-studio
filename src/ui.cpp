#include "ui.hpp"
#include <algorithm>
#include <cmath>
#include <charconv>
#include <format>
#include <stdexcept>

namespace wol::studio {
void StudioUI::Initialize(Rml::Context& context, const std::string& file,
                          std::function<void(std::string)> dispatch) {
    // RmlUi evaluates bindings while loading the document, before Project().
    worn.resize(kSlots.size());
    kitNames={"Helm","Braid","Plate","Guards","Greaves","Wings","Shield","Blade"};
    for (auto& def:kSlots) slotNames.emplace_back(def.label);
    for (int i=0;i<int(kSlots.size());++i) {
        kitImages.push_back("kit-preview-"+std::to_string(i));
        for (int j=0;j<2;++j) classicImages.push_back("kit-preview-"+std::to_string(8+i*2+j));
    }
    sample="#ffffff";
    hueColor="#ff0000";
    huePos=satPos=valuePos="0%";
    auto data = context.CreateDataModel("studio");
    data.RegisterArray<std::vector<std::string>>();
    auto row=data.RegisterStruct<LayerRow>();
    row.RegisterMember("label",&LayerRow::label);
    row.RegisterMember("kind",&LayerRow::kind);
    row.RegisterMember("active",&LayerRow::active);
    row.RegisterMember("index",&LayerRow::index);
    row.RegisterMember("visible",&LayerRow::visible);
    row.RegisterMember("locked",&LayerRow::locked);
    data.RegisterArray<std::vector<LayerRow>>();
    data.RegisterTransformFunc("grouped",[](const Rml::VariantList& args) -> Rml::Variant {
        return Rml::Variant(groupedCount(args.at(0).Get<int>()));
    });
    auto card=data.RegisterStruct<LibraryCard>();
    card.RegisterMember("slot",&LibraryCard::slot);
    card.RegisterMember("name",&LibraryCard::name);
    card.RegisterMember("filename",&LibraryCard::filename);
    card.RegisterMember("metadata",&LibraryCard::metadata);
    card.RegisterMember("image",&LibraryCard::image);
    data.RegisterArray<std::vector<LibraryCard>>();
    auto entry=data.RegisterStruct<Recent>();
    entry.RegisterMember("path",&Recent::path);
    entry.RegisterMember("file",&Recent::file);
    entry.RegisterMember("folder",&Recent::folder);
    data.RegisterArray<std::vector<Recent>>();
    data.Bind("recent",&recent);
    data.Bind("parkedtitle",&parkedTitle);
    data.Bind("home",&home);
    data.Bind("exporting",&exporting);
    data.Bind("exported",&exported);
    data.Bind("exportmessage",&exportMessage);
    data.Bind("exportready",&exportReady);
    data.Bind("budgetok",&budgetOk);
    data.Bind("requiredjoints",&requiredJoints);
    data.Bind("loadingpage",&library.loadingPage);
    data.Bind("loadingpick",&library.loadingPick);
    data.Bind("highlight",&library.highlight);
    data.Bind("libangle",&library.angle);
    data.Bind("libpage",&library.page);
    data.Bind("libpages",&library.pageCount);
    data.Bind("creating",&creating);
    data.Bind("basename",&base.name);
    data.Bind("chestslider",&proportions.chest);
    data.Bind("waistslider",&proportions.waist);
    data.Bind("hipsslider",&proportions.hips);
    data.Bind("heroes",&heroes);
    data.Bind("herochoice",&heroChoice);
    data.Bind("direction",&direction);
    data.Bind("baseview",&baseView);
    data.Bind("coloropen",&colorOpen);
    data.Bind("stackopen",&stackOpen);
    data.Bind("cameraopen",&cameraOpen);
    data.Bind("gearpercent",&gearPercent);
    data.Bind("painttarget",&paintTarget);
    data.Bind("sculpttarget",&sculptTarget);
    for (auto& f:kHeroFinishes) {
        auto byte=[](float c){return int(std::round(c*255));};
        finishColors.push_back(std::format("#{:02x}{:02x}{:02x}",byte(f.rgb[0]),byte(f.rgb[1]),byte(f.rgb[2])));
    }
    data.Bind("finishcolors",&finishColors);
    data.Bind("basechest",&base.chest);
    data.Bind("basewaist",&base.waist);
    data.Bind("basehips",&base.hips);
    data.Bind("basecells",&baseCells);
    data.Bind("basenotice",&baseNotice);
    data.Bind("cards",&library.cards);
    data.Bind("browsing",&library.open);
    data.Bind("query",&library.query);
    data.Bind("filterlabel",&library.filterLabel);
    data.Bind("summary",&library.summary);
    data.Bind("notice",&library.notice);
    data.Bind("selectedpiece",&library.selected);
    data.Bind("importing",&library.importing);
    data.Bind("piecetitle",&library.title);
    data.Bind("dimensions",&library.dimensions);
    data.Bind("mount",&library.mount);
    data.Bind("orientation",&library.orientation);
    data.Bind("depthlabel",&library.depthLabel);
    data.Bind("fitmessage",&library.fit);
    data.Bind("assettext",&assetText);
    data.Bind("stack",&layers);
    data.Bind("layertext",&layerText);
    data.Bind("maskcount",&maskCount);
    data.Bind("previewopen",&controls.previewOpen);
    data.Bind("bones",&controls.bones);
    data.Bind("pivots",&controls.pivots);
    data.Bind("mounts",&controls.mounts);
    data.Bind("bounds",&controls.bounds);
    data.Bind("rigopen",&controls.rigOpen);
    data.Bind("joints",&joints);
    data.Bind("bridges",&bridges);
    data.Bind("orphans",&orphans);
    data.Bind("visiblecells",&visibleCells);
    data.Bind("rigbusy",&rigBusy);
    data.Bind("rigwarning",&rigWarning);
    data.Bind("floating",&floating);
    data.Bind("bridgezone",&bridgeZone);
    data.Bind("rigstatus",&rigStatus);
    data.Bind("layersopen",&controls.layersOpen);
    data.Bind("selectedlayer",&controls.layer);
    data.Bind("layerstat",&layerStat);
    data.Bind("layertype",&layerType);
    data.Bind("selectedsculpt",&selectedSculpt);
    data.Bind("socketname",&socketName);
    data.Bind("page",&page);
    data.Bind("pages",&pages);
    data.Bind("title", &name);
    data.Bind("source", &source);
    data.Bind("count", &count);
    data.Bind("meters", &meters);
    data.Bind("units", &units);
    data.Bind("percent", &percent);
    data.Bind("sockets", &sockets);
    data.Bind("materials", &materials);
    data.Bind("viewing",&viewing);
    data.Bind("statsopen",&statsOpen);
    data.Bind("morelights",&moreLights);
    data.Bind("swatches", &swatches);
    data.Bind("ortho",&ortho);
    data.Bind("volume",&volume);
    data.Bind("hint",&hint);
    data.Bind("status", &status);
    data.Bind("undos",&undoCount);
    data.Bind("redos",&redoCount);
    data.Bind("framestats", &frameStats);
    data.Bind("runtime",&runtime);
    data.Bind("pose",&controls.pose);
    data.Bind("posefit",&poseFit);
    data.Bind("lod",&controls.lod);
    data.Bind("hero",&hero);
    data.Bind("projected",&controls.projected);
    data.Bind("replacing",&controls.replacing);
    data.Bind("targetlocked",&controls.targetLocked);
    data.Bind("editside",&controls.equipmentSide);
    data.Bind("craft",&craft);
    data.Bind("ghost",&controls.ghost);
    data.Bind("conflicts",&controls.conflicts);
    data.Bind("shared",&controls.shared);
    data.Bind("fitslots",&controls.fitSlots);
    data.Bind("clips",&controls.clips);
    data.Bind("bodycount",&controls.bodyCount);
    data.Bind("gearcount",&gearCount);
    data.Bind("gap",&clearance);
    data.Bind("fitwidth",&fitWidth);
    data.Bind("movex",&moveX);
    data.Bind("movey",&moveY);
    data.Bind("movez",&moveZ);
    data.Bind("budget",&budget);
    data.Bind("basespacing",&baseSpacing);
    data.Bind("brushwidth",&brushWidth);
    data.Bind("spacing",&spacing);
    data.Bind("focus", &controls.focus);
    data.Bind("slot",&controls.slot);
    data.Bind("brushsize",&controls.brushSize);
    data.Bind("shape",&controls.shape);
    data.Bind("mirror",&controls.mirror);
    data.Bind("strokemode",&controls.strokeMode);
    data.Bind("tool",&controls.tool);
    data.Bind("settings",&settings);
    data.Bind("hints",&hints);
    data.Bind("telemetry",&telemetry);
    data.Bind("prefnotice",&preferenceNotice);
    data.Bind("dirty",&dirty);
    data.Bind("parkeddirty",&parkedDirty);
    data.Bind("parentdirty",&parentDirty);
    data.Bind("readonly",&readOnly);
    data.Bind("panel",&controls.panel);
    data.Bind("environment",&controls.environment);
    data.Bind("materialname",&materialName);
    data.Bind("renameinput",&renameText);
    data.Bind("presetname",&presetName);
    data.Bind("presetcolor",&presetColor);
    data.Bind("hextext",&hexText);
    data.Bind("hexerror",&hexError);
    data.Bind("huecolor",&hueColor);
    data.Bind("huepos",&huePos);
    data.Bind("satpos",&satPos);
    data.Bind("valuepos",&valuePos);
    data.Bind("hsvlabel",&hsvLabel);
    for (int i=0;i<6;++i) data.Bind("finish"+std::to_string(i),&finishSelected[i]);
    data.Bind("freecount",&freeCount);
    data.Bind("pagestart",&pageStart);
    data.Bind("palettenames",&paletteNames);
    data.Bind("palettecolors",&paletteColors);
    data.Bind("matindex",&materialIndex);
    data.Bind("sample",&sample);
    for (int i=0;i<8;++i) data.Bind("channel"+std::to_string(i),&sliders[i]);
    data.Bind("worn",&worn);
    data.Bind("slotnames",&slotNames);
    data.Bind("slotname",&slotName);
    data.Bind("kitnames",&kitNames);
    data.Bind("kitname",&kitName);
    data.Bind("kitimages",&kitImages);
    data.Bind("kitready",&kitReady);
    data.Bind("emptyslots",&emptySlots);
    data.Bind("meridian",&meridian);
    data.Bind("slotlocked",&slotLocked);
    data.Bind("classicfirst",&classicFirst);
    data.Bind("classicsecond",&classicSecond);
    data.Bind("first",&first);
    data.Bind("second",&second);
    data.Bind("anchor",&anchor);
    data.Bind("selection", &controls.selection);
    data.Bind("equipped", &equipped);
    data.Bind("ruler", &controls.ruler);
    data.Bind("edges", &controls.edges);
    data.Bind("bloom", &controls.bloom);
    data.Bind("spin", &controls.spin);
    data.BindEventCallback("action", [dispatch](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        auto command=args.at(0).Get<Rml::String>();
        if (args.size()>1) command+=std::to_string(args[1].Get<int>());
        dispatch(command);
    });
    model = data.GetModelHandle();
    doc = context.LoadDocument(file);
    if (!doc) throw std::runtime_error("Cannot load workstation.rml");
    doc->Show();
}

void StudioUI::Project(const StudioProject& p, std::string message) {
    hero=p.grid==GridProfile::Hero;
    runtime=p.runtimePreview;
    craft=p.isPiece();
    gearCount=int(p.equipmentStorage());
    gearPercent=std::format("{:.2f}%",std::min(100.f,100.f*gearCount/kEquipmentBudget));
    clearance=p.clearance;
    fitWidth=p.widthAdjustment;
    auto value=[](int a,int b){return a==b ? std::to_string(a) : std::format("{} / {}",a,b);};
    auto [left,right]=p.offsets;
    moveX=value(left.x,right.x);
    moveY=value(left.y,right.y);
    moveZ=value(left.z,right.z);
    baseSpacing=hero ? std::format("{:.3f} mm",1000*p.voxelMeters()) : "2.5 cm";
    budget=groupedCount(p.shellBudget());
    name = assetText = p.asset_name;
    maskCount=int(p.selection.size());
    layers.clear();
    layerStats.clear();
    paintTarget="No paint layer";
    sculptTarget="No sculpt layer";
    for (auto& layer:p.layers) if (layer.kind==VoxelLayerKind::VoxelPaint)
        paintTarget=layer.name+(layer.locked ? " (locked)" : !layer.visible ? " (hidden)" : "");
    if (p.sculptIndex()<p.layers.size()) sculptTarget=p.layers[p.sculptIndex()].name;
    socketNames.clear();
    for (auto& s:p.sockets) {
        auto label=s.socket_id;
        if (label.starts_with("socket_")) label.erase(0,7);
        std::replace(label.begin(),label.end(),'_',' ');
        if (!label.empty() && label.front()>='a' && label.front()<='z') label.front()-='a'-'A';
        socketNames.push_back(label);
    }
    for (auto& l:p.layers) {
        int count=0;
        for (auto& b:l.bricks) count+=b.occupied_count;
        layers.push_back({l.name,int(layers.size()),int(l.kind),layers.size()==p.sculptIndex(),l.visible,l.locked});
        auto stat=groupedCount(count)+(l.kind==VoxelLayerKind::VoxelPaint ? " painted" : " voxels");
        if (l.source) stat=groupedCount(l.source->bodyCells())+" stored";
        if (!l.cuts.empty()) stat+=" / "+groupedCount(l.cuts.size())+" cuts";
        layerStats.push_back(stat);
    }
    std::reverse(layers.begin(),layers.end());
    pages=(int(layers.size())+5)/6;
    for (int i=0;i<6;++i) {
        auto& preset=kHeroFinishes[i];
        auto item=std::ranges::find(p.material_lut,preset.key,&VoxelMaterialDef::key);
        finishSelected[i]=item!=p.material_lut.end() && item->albedo_rgb==preset.rgb;
    }
    worn.clear();
    emptySlots=meridian=false;
    for (size_t i=0;i<kSlots.size();++i) {
        auto& def=kSlots[i];
        int v=variants[i]=StudioCore::Equipped(p,Slot(i));
        auto layer=std::ranges::find(p.layers,std::string("Studio ")+def.label,&VoxelLayer::name);
        locks[i]=layer!=p.layers.end() && layer->locked;
        auto attached=p.attached_modular_parts.find(def.socket);
        bool custom=attached!=p.attached_modular_parts.end() && attached->second==CraftedId(Slot(i));
        emptySlots|=v==0;
        meridian|=hero && v==1 && !custom;
        std::string label=v==0 ? "Empty" : v==3 ? "Unavailable" :
            hero ? (custom ? "Custom" : kitNames[i]) : v==1 ? def.first : def.second;
        if (layer!=p.layers.end() && !layer->visible) label="Hidden";
        if (locks[i]) label="Locked";
        worn.push_back(std::move(label));
    }
    Controls(controls);
    source = runtime ? (hero ? "Hero WOLC v2" : "Classic WOLC v1") : hero ? "Hero Grid · Native authoring" : p.base_source == BaseAssetSource::ImportedVox ? "MagicaVoxel import" :
             p.base_source==BaseAssetSource::LoadedProject ? "Compiled runtime base" : "Procedural base";
    auto size = p.bodyCells();
    budgetOk=size<=p.shellBudget() && p.equipmentStorage()<=kEquipmentBudget;
    count = groupedCount(size);
    percent = std::format("{:.2f}%", 100.f * size / p.shellBudget());
    meters = std::format("{:.2f} m", p.height_voxels*p.voxelMeters());
    units = std::to_string(p.height_voxels);
    sockets = int(p.sockets.size());
    materials = int(p.material_lut.size());
    // Greedy farthest-point sampling keeps large palettes useful even when
    // adjacent entries are near-identical shades of the same surface.
    featured.clear();
    swatches.clear();
    std::vector<float> distance(materials,4.f);
    for (int i=0;i<std::min(materials,10);++i) {
        auto pick=std::max_element(distance.begin(),distance.end());
        if (*pick<0) break;
        int index=int(pick-distance.begin());
        featured.push_back(index);
        auto rgb=p.material_lut[index].albedo_rgb;
        auto byte=[](float c) { return int(std::round(255*std::clamp(c,0.f,1.f))); };
        swatches.push_back(std::format("#{:02x}{:02x}{:02x}",byte(rgb[0]),byte(rgb[1]),byte(rgb[2])));
        *pick=-1;
        for (int j=0;j<materials;++j) {
            float d=0;
            for (int c=0;c<3;++c) {
                float delta=rgb[c]-p.material_lut[j].albedo_rgb[c];
                d+=delta*delta;
            }
            distance[j]=std::min(distance[j],d);
        }
    }
    status = std::move(message);
    model.DirtyAllVariables();
}

namespace {
std::string swatch(const VoxelMaterialDef& m) {
    auto byte=[](float c) { return int(std::round(255*std::clamp(c,0.f,1.f))); };
    auto rgb=m.albedo_rgb;
    return std::format("#{:02x}{:02x}{:02x}",byte(rgb[0]),byte(rgb[1]),byte(rgb[2]));
}

std::array<float,3> hsv(float h,float s,float v) {
    auto channel=[&](float offset) {
        float k=std::fmod(offset+h*6,6.f);
        return v*(1-s*std::clamp(std::min(k,4-k),0.f,1.f));
    };
    return {channel(5),channel(3),channel(1)};
}
}

void StudioUI::SyncColor(const VoxelMaterialDef& m,bool fromPicker) {
    if (!fromPicker) {
        auto [r,g,b]=m.albedo_rgb;
        brightness=std::max({r,g,b});
        float range=brightness-std::min({r,g,b});
        saturation=brightness>0 ? range/brightness : 0;
        if (range>0) {
            float sector=brightness==r ? (g-b)/range : brightness==g ? 2+(b-r)/range : 4+(r-g)/range;
            hue=(sector<0 ? sector+6 : sector)/6;
        }
    }
    VoxelMaterialDef tint;
    tint.albedo_rgb=hsv(hue,1,1);
    hueColor=swatch(tint);
    auto position=[](float v){return std::format("{:.2f}%",100*v);};
    huePos=position(hue);
    satPos=position(saturation);
    valuePos=position(1-brightness);
    hsvLabel=std::format("{:.0f}°  /  {:.0f}%  /  {:.0f}%",360*hue,100*saturation,100*brightness);
    sample=hexText=swatch(m);
    hexError.clear();
    paletteColors.at(materialIndex-pageStart)=sample;
    for (size_t i=0;i<featured.size();++i)
        if (featured[i]==materialIndex) swatches[i]=sample;
}

bool StudioUI::BeginPicker(Rml::Element* target,float x,float y) {
    if (!target || (target->GetId()!="sv" && target->GetId()!="hue")) return false;
    picker=target;
    return DragPicker(x,y);
}

bool StudioUI::DragPicker(float x,float y) {
    if (!picker) return false;
    auto origin=picker->GetAbsoluteOffset();
    float u=std::clamp((x-origin.x)/std::max(1.f,picker->GetClientWidth()-1),0.f,1.f);
    float v=std::clamp((y-origin.y)/std::max(1.f,picker->GetClientHeight()-1),0.f,1.f);
    if (picker->GetId()=="hue") hue=v;
    else { saturation=u; brightness=1-v; }
    pickedColor=hsv(hue,saturation,brightness);
    return true;
}

bool StudioUI::ApplyHex() {
    std::string_view text=hexText;
    if (text.starts_with('#')) text.remove_prefix(1);
    unsigned rgb=0;
    auto [end,ec]=std::from_chars(text.data(),text.data()+text.size(),rgb,16);
    if (text.size()!=6 || ec!=std::errc{} || end!=text.data()+text.size()) {
        hexError="Use six hex digits, e.g. #48b6cf";
        model.DirtyVariable("hexerror");
        return false;
    }
    if (std::format("#{:06x}",rgb)==sample) {
        CancelHex();
        return false;
    }
    pickedColor=std::array<float,3>{(rgb>>16)/255.f,((rgb>>8)&255)/255.f,(rgb&255)/255.f};
    return true;
}

void StudioUI::CancelHex() {
    hexText=sample;
    hexError.clear();
    model.DirtyVariable("hextext");
    model.DirtyVariable("hexerror");
}

void StudioUI::ShowPreset(const VoxelMaterialDef& m) {
    presetName=m.display_name;
    presetColor=swatch(m);
    model.DirtyVariable("presetname");
    model.DirtyVariable("presetcolor");
}

void StudioUI::SelectMaterial(const StudioProject& p,int index) {
    materialIndex=index;
    auto& m=p.material_lut.at(index);
    materialName=renameText=m.display_name;
    freeCount=AvailableMaterials(p);
    pageStart=index/6*6;
    paletteNames.clear();
    paletteColors.clear();
    for (int i=pageStart;i<std::min(pageStart+6,int(p.material_lut.size()));++i) {
        paletteNames.push_back(p.material_lut[i].display_name);
        paletteColors.push_back(swatch(p.material_lut[i]));
    }
    pickedColor.reset();
    SyncColor(m);
    auto rgb=m.albedo_rgb;
    auto percent=[](float v){ return int(std::round(std::clamp(v,0.f,4.f)*100)); };
    sliders={percent(rgb[0]),percent(rgb[1]),percent(rgb[2]),percent(m.roughness),
             percent(m.metallic),percent(m.emissive),percent(m.translucency),percent(m.color_jitter)};
    previous=sliders;
    model.DirtyAllVariables();
}

bool StudioUI::ApplySliders(VoxelMaterialDef& m) {
    if (previous==sliders && !pickedColor) return false;
    float* channels[]={&m.albedo_rgb[0],&m.albedo_rgb[1],&m.albedo_rgb[2],&m.roughness,
                       &m.metallic,&m.emissive,&m.translucency,&m.color_jitter};
    for (int i=0;i<8;++i)
        if (sliders[i]!=previous[i]) *channels[i]=sliders[i]*.01f;
    if (pickedColor) {
        m.albedo_rgb=*pickedColor;
        for (int i=0;i<3;++i) sliders[i]=int(std::round(100*m.albedo_rgb[i]));
    }
    previous=sliders;
    SyncColor(m,picker!=nullptr);
    pickedColor.reset();
    model.DirtyAllVariables();
    return true;
}

void StudioUI::Controls(const ViewControls& c) {
    bool nextReadOnly=runtime || c.lod || c.rigOpen || c.previewOpen;
    if (controls.panel!=c.panel || controls.tool!=c.tool || readOnly!=nextReadOnly) CancelHex();
    if (controls.panel!=c.panel || readOnly!=nextReadOnly) doc->GetElementById("tools")->SetScrollTop(0);
    if (controls.panel!=c.panel || controls.tool!=c.tool || controls.layersOpen!=c.layersOpen || controls.rigOpen!=c.rigOpen || readOnly!=nextReadOnly)
        doc->GetElementById("inspector")->SetScrollTop(0);
    controls = c;
    readOnly=nextReadOnly;
    brushWidth=hero ? std::format("{:.3f} mm",1000*kHeroVoxelMeters*c.brushSize) : std::format("{} mm",10*kBaseVoxelSizeCm*c.brushSize);
    spacing=hero ? std::format("{:.3f} mm",1000*kHeroVoxelMeters*(1<<c.lod)) : std::format("{} cm",kBaseVoxelSizeCm*(1<<c.lod));
    page=1+std::max(0,int(layers.size())-1-c.layer)/6;
    layerStat=size_t(c.layer)<layerStats.size() ? layerStats[c.layer] : "";
    auto selected=std::ranges::find(layers,c.layer,&LayerRow::index);
    constexpr std::array kinds{"Base","Face","Hair","Outfit","Sculpt","Paint"};
    selectedSculpt=selected!=layers.end() && selected->kind==int(VoxelLayerKind::CustomSculpt);
    layerType=selected==layers.end() ? "" : selected->active ? "Active sculpt" : kinds.at(selected->kind);
    socketName=hero ? kSlots.at(c.slot).label : size_t(c.socket)<socketNames.size() ? socketNames[c.socket] : "No socket";
    auto& def=kSlots.at(c.slot);
    slotName=def.label;
    kitName=kitNames.at(c.slot);
    slotLocked=locks.at(c.slot);
    classicFirst=classicImages.at(c.slot*2);
    classicSecond=classicImages.at(c.slot*2+1);
    first=def.first;
    second=def.second;
    anchor=c.slot==int(Slot::Arms) ? "Both shoulders" : std::string(def.label)+" mount";
    equipped=variants.at(c.slot);
    model.DirtyAllVariables();
}
void StudioUI::Workspace(bool projection,bool bounds,const std::string& message) {
    if (ortho!=projection) { ortho=projection; model.DirtyVariable("ortho"); }
    if (volume!=bounds) { volume=bounds; model.DirtyVariable("volume"); }
    if (hint!=message) { hint=message; model.DirtyVariable("hint"); }
}

void StudioUI::Status(std::string message) {
    status = std::move(message);
    model.DirtyVariable("status");
}
void StudioUI::Rig(const RigIntegrityReport* r) {
    rigBusy=!r;
    exportReady=r && r->IsValidForExport() && r->visible_voxels && budgetOk;
    rigWarning=r && (!r->IsRigValid() || !r->visible_voxels);
    rigStatus=rigBusy ? "Checking rig" : rigWarning ? "Check rig" : runtime ? "Bindings OK" : "Rig OK";
    if (r) {
        requiredJoints=r->required_joints;
        joints=r->valid_joints;
        bridges=r->joint_bridge_count;
        orphans=r->orphan_voxel_count;
        visibleCells=r->visible_voxels;
        floating=r->allow_floating_voxels;
        bridgeZone=r->bridge_zone;
    }
    model.DirtyAllVariables();
}

void StudioUI::History(const CommandHistory& history, bool parked, bool parent) {
    if (dirty!=history.Dirty() || parkedDirty!=parked || parentDirty!=parent) {
        dirty=history.Dirty();
        parkedDirty=parked;
        parentDirty=parent;
        model.DirtyVariable("dirty");
        model.DirtyVariable("parkeddirty");
        model.DirtyVariable("parentdirty");
    }
    if (undoCount==int(history.UndoCount()) && redoCount==int(history.RedoCount())) return;
    undoCount=int(history.UndoCount());
    redoCount=int(history.RedoCount());
    model.DirtyVariable("undos");
    model.DirtyVariable("redos");
}
void StudioUI::FrameStats(double fps,bool hidden) {
    frameStats=std::format("{:.0f} FPS / {:.2f} ms / {}",fps,1000.0/fps,
                           hidden ? "Hidden, uncapped request" : "VSync requested, 120 cap");
    model.DirtyVariable("framestats");
}
void StudioUI::PositionRuler(Ruler r, float dp, int height) {
    auto* scale = doc->GetElementById("scale");
    auto top = std::round(r.top);
    auto length = std::round(r.bottom) - top;
    bool visible = controls.ruler && top > 65*dp && r.bottom < height-40*dp && length > 90*dp;
    scale->SetProperty("display",visible ? "block" : "none");
    if (!visible) return;
    scale->SetProperty("top",std::format("{}px",int(top)));
    scale->SetProperty("left",std::format("{}px",int(r.x)));
    scale->SetProperty("height",std::format("{}px",int(length)));
}
} // namespace wol::studio
