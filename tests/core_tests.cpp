#include "voxel_character_studio.hpp"
#include "../src/capture_weapon.hpp"
#include "../src/stroke_path.hpp"
#include <algorithm>
#include <lz4.h>
#include <cstring>
#include <nlohmann/json.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>

using namespace wol::studio;
namespace fs = std::filesystem;

void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

std::map<Vec3i, PackedVoxel> unpack(const StudioProject& project) {
    std::map<Vec3i, PackedVoxel> cells;
    for (auto& b : project.layers.at(0).bricks) {
        auto a = b.brick_coord;
        int count = 0;
        for (int i = 0; i < 512; ++i) {
            auto v = b.voxels[i];
            if (!v.material_id) continue;
            check(v.bone_id < 24, "bone id");
            cells[{8*a.x+i%8, 8*a.y+i/8%8, 8*a.z+i/64}] = v;
            ++count;
        }
        check(count == b.occupied_count, "brick occupancy");
    }
    check(cells.size() == project.integrity.total_shell_voxels, "total occupancy");
    return cells;
}

std::string word(int n) {
    return {char(n), char(n>>8), char(n>>16), char(n>>24)};
}
std::string chunk(std::string id, std::string bytes) {
    return id + word(int(bytes.size())) + word(0) + bytes;
}
std::string str(std::string s) { return word(int(s.size())) + s; }

std::string fixture(int root=0,int rotation=4) {
    std::string colors(1024, 0);
    colors[0] = colors[3] = colors[5] = colors[7] = char(255);
    auto nodes = chunk("nTRN",word(root)+word(0)+word(1)+word(-1)+word(-1)+word(1)+word(0)) +
                 chunk("nGRP",word(1)+word(0)+word(1)+word(2)) +
                 chunk("nTRN",word(2)+word(0)+word(3)+word(-1)+word(-1)+word(1)+
                       word(2)+str("_t")+str("4 6 9")+str("_r")+str(std::to_string(rotation))) +
                 chunk("nSHP",word(3)+word(0)+word(1)+word(0)+word(0));
    auto chunks = chunk("SIZE",word(4)+word(5)+word(48)) +
                  chunk("XYZI",word(2)+std::string{1,1,3,1, 3,4,42,2}) +
                  chunk("RGBA",colors) + nodes +
                  chunk("MATL",word(2)+word(1)+str("_rough")+str("0.2"));
    return "VOX " + word(150) + "MAIN" + word(0) + word(int(chunks.size())) + chunks;
}

// Recompress a deliberately malformed level so rejection reaches the
// brick parser or canonical LOD check, independent of LZ4 damage.
template<class Mutate>
std::string changeLevel(std::string bytes,const StudioProject& p,int level,Mutate mutate) {
    auto u32=[&](size_t offset) {
        uint32_t n;
        std::memcpy(&n,bytes.data()+offset,4);
        return n;
    };
    size_t pos=53+p.asset_name.size()+4+24*28+1;
    for (auto& m:p.material_lut) pos+=39+m.key.size()+m.display_name.size()+m.category.size();
    for (auto& s:p.sockets) pos+=27+s.socket_id.size();
    for (int i=0;i<level;++i) pos+=16+u32(pos+12);
    int length=int(u32(pos+8)),size=int(u32(pos+12));
    std::string raw(length,'\0');
    check(LZ4_decompress_safe(bytes.data()+pos+16,raw.data(),size,length)==length,"Read test block");
    mutate(raw);
    std::string block(LZ4_compressBound(length),'\0');
    int compressed=LZ4_compress_default(raw.data(),block.data(),length,int(block.size()));
    check(compressed>0,"Recompress test block");
    std::memcpy(bytes.data()+pos+12,&compressed,4);
    bytes.replace(pos+16,size,block.data(),compressed);
    return bytes;
}

void markOwnership(std::string& raw,bool equipment) {
    for (size_t pos=4;pos<raw.size();) {
        uint16_t count;
        std::memcpy(&count,raw.data()+pos+13,2);
        pos+=15;
        for (int i=0;i<count;++i,pos+=5) raw[pos+1]=(raw[pos+1]&1)|(equipment ? 2 : 0);
    }
}

void poseTests(const LodPreview& preview) {
    for (auto stance:{ViewportPose::TPose,ViewportPose::Walk,ViewportPose::Combat}) {
        auto pose=InspectHeroPose(preview,stance);
        float step=preview.meters_per_voxel/kHeroVoxelMeters;
        float bottom=1e6f;
        for (auto& [p,v]:preview.cells) {
            if (v.bone_id!=17 && v.bone_id!=18 && v.bone_id!=21 && v.bone_id!=22) continue;
            auto t=pose[v.bone_id];
            check(std::abs(t.sine)<1e-6f,"Flat foot support");
            bottom=std::min(bottom,t.Apply({0,p.y*step,p.z*step}).y);
        }
        check(std::abs(bottom)<.001f,"Grounded support");
        for (int child:{8,9,10,12,13,14,16,17,20,21}) {
            auto [x,y,z]=RigPivot(uint8_t(child),317);
            Vec3f pivot{float(x),float(y),float(z)};
            auto a=pose[child].Apply(pivot),b=pose[child-1].Apply(pivot);
            check(std::abs(a.y-b.y)+std::abs(a.z-b.z)<.001f,"Shared pivot");
            auto gear=pose[child].Apply({pivot.x,pivot.y+3,pivot.z+4});
            check(std::abs(std::hypot(gear.y-a.y,gear.z-a.z)-5)<.001f,"Rigid offset");
            if (stance==ViewportPose::TPose) check(a.y==pivot.y && a.z==pivot.z,"Identity rest");
        }
        if (stance!=ViewportPose::TPose) check(std::abs(pose[14].sine)>.3f,"Hand socket follows arm");
    }
}

void heroBaseTests(StudioCore& core,const fs::path& temp) {
    auto original=core.CreateHeroProject();
    auto chest=core.CreateChest(original,2,0);
    auto arms=core.CreatePiece(original,Slot::Arms);
    check(core.MovePiece(arms,{1,0,3},1) && core.MovePiece(arms,{-2,1,4},-1),"Offset paired guards");
    auto savedArmor=unpack(chest), savedArms=unpack(arms);
    auto recipe=(temp/"base.json").string(), file=(temp/"hero-body.json").string();
    for (HeroBase base:{HeroBase{"Slender",85,75,85},HeroBase{"Broad",110,120,115}}) {
        HeroBase loaded;
        check(core.SaveHeroBase(base,recipe) && core.LoadHeroBase(recipe,loaded) && loaded==base,"Reusable proportions");
        check(!core.SaveHeroBase({" ",100,100,100},recipe) && core.LoadHeroBase(recipe,loaded) &&
              loaded==base,"Protect good recipe on invalid save");
        auto body=core.CreateHeroProject(loaded);
        auto cells=unpack(body);
        auto rig=core.ValidateRig(body);
        check(rig.IsRigValid() && rig.valid_joints==24 && body.bodyCells()<=125000 &&
              body.voxelMeters()==.005678f && body.height_voxels==317,"Native body and rig");
        int low=317,high=-1;
        for (auto [p,v]:cells) {
            low=std::min(low,p.y);
            high=std::max(high,p.y);
            check(cells.contains({-1-p.x,p.y,p.z}),"Symmetric body");
        }
        check(low==0 && high==316 && body.sockets.size()==original.sockets.size(),"Grounded body");
        for (size_t i=0;i<body.sockets.size();++i) {
            auto& a=body.sockets[i];
            auto& b=original.sockets[i];
            check(a.socket_id==b.socket_id && a.parent_bone_id==b.parent_bone_id &&
                  a.local_voxel_offset==b.local_voxel_offset &&
                  RigPivot(a.parent_bone_id,body.height_voxels)==RigPivot(b.parent_bone_id,317),"Fixed rest socket");
        }
        StudioProject preview, reopened;
        check(core.SaveProjectJson(body,file) && core.LoadProjectJson(file,reopened) &&
              reopened.asset_name==base.name && unpack(reopened)==cells,"Body JSON exact cells");
        check(!core.LoadHeroBase(file,loaded) && loaded==base,"Keep recipe on project mismatch");
        int clips=0;
        check(core.FitChest(body,chest,preview,true,clips),"Check existing armor");
        std::cout<<base.name<<" body="<<cells.size()<<" old chest clips="<<clips<<std::endl;
        check((clips>0)==(base.name=="Broad"),"Old armor fit differs by build");
        check(core.AttachChest(body,chest)==(clips==0) && unpack(chest)==savedArmor,"Old plate unchanged");
        if (clips) {
            auto fitted=core.CreateChest(body,2,0);
            check(core.FitChest(body,fitted,preview,true,clips) && !clips && core.AttachChest(body,fitted),
                  "Fresh chest fits broader body");
        }
        CommandHistory history;
        check(history.WearChest(core,body,arms) && history.Undo(body) && history.Redo(body) &&
              core.SaveProjectJson(body,file) && core.LoadProjectJson(file,reopened),"Outfit history and JSON");
        body.sockets.push_back({"socket_test",14,{2,-1,3},{0,15,0}});
        auto package=temp/(base.name+".wolchar");
        auto editable=temp/(base.name+".json");
        StudioProject runtime;
        check(core.ExportPair(body,package.string()) && core.LoadRuntime(package.string(),runtime) &&
              core.LoadProjectJson(editable.string(),reopened),core.LastError());
        check(runtime.runtimePreview && runtime.grid==GridProfile::Hero && runtime.voxelMeters()==.005678f &&
              runtime.material_lut==body.material_lut && runtime.sockets.size()==body.sockets.size() &&
              runtime.equipmentCells()>0 && runtime.integrity.IsValidForExport(),"Hero WOLC metadata");
        for (size_t i=0;i<body.sockets.size();++i) {
            auto& a=body.sockets[i]; auto& b=runtime.sockets[i];
            check(a.socket_id==b.socket_id && a.parent_bone_id==b.parent_bone_id &&
                  a.local_voxel_offset==b.local_voxel_offset && a.local_euler_deg.y==b.local_euler_deg.y,"WOLC socket");
        }
        for (int i=0;i<4;++i) {
            auto stored=BuildLodPreview(runtime,LodTier(i));
            auto capped=stored;
            AddInspectionCaps(capped);
            poseTests(capped);
            auto worn=stored;
            AddInspectionCaps(worn,runtime,LodTier(i));
            for (auto stance:{ViewportPose::Walk,ViewportPose::Combat}) {
                auto before=InspectHeroPose(stored,stance),after=InspectHeroPose(worn,stance);
                for (size_t j=0;j<before.size();++j) {
                    auto a=before[j],b=after[j];
                    check(a.sine==b.sine && a.cosine==b.cosine && a.translation.x==b.translation.x &&
                          a.translation.y==b.translation.y && a.translation.z==b.translation.z,
                          "Inspection caps preserve exact transforms");
                }
            }
            if (!i) {
                check(capped.cells.size()>stored.cells.size(),"Stepped preview caps");
                for (auto& [p,v]:stored.cells) check(capped.cells.at(p)==v,"Caps preserve authored cells");
                for (uint8_t child:{9,13,16,20}) {
                    auto pivot=RigPivot(child,317);
                    check(capped.cells.contains(pivot),"Closed flexion center");
                }
            }
            check(stored.meters_per_voxel==.005678f*(1<<i) &&
                  stored.cells==BuildLodPreview(body,LodTier(i)).cells,"Hero runtime level");
            auto articulated=BuildArticulatedLod(runtime,LodTier(i));
            check(articulated.shell.cells==stored.cells &&
                  articulated.joints==BuildArticulatedLod(reopened,LodTier(i)).joints,
                  "Identical runtime and editable rigid joint layers");
            for (auto& [pos,v]:articulated.joints) {
                auto it=stored.cells.find(pos);
                check(v.material_id && v.bone_id<24 &&
                      (it==stored.cells.end() || it->second.bone_id!=v.bone_id),
                      "A joint may interlock with another binding only");
            }
        }
        check(!core.ExportPair(body,package.string()) && !core.SaveProjectJson(runtime,file),"Protect existing pair");
        std::ifstream input(package,std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(input)),{});
        input.close();
        check(bytes[4]==2,"Hero version");
        auto corrupt=[&](std::string data) {
            std::ofstream(package,std::ios::binary).write(data.data(),data.size());
            check(!core.LoadRuntime(package.string(),runtime) && runtime.asset_name==base.name,"Reject bad Hero atomically");
        };
        for (size_t pos:{size_t(4),size_t(8),size_t(16),size_t(20),size_t(24),size_t(48),bytes.size()-1}) {
            auto changed=bytes;
            changed[pos]^=64;
            corrupt(changed);
        }
        auto head=bytes.find("socket_head");
        check(head!=std::string::npos && head>32,"Stored head mount");
        auto bad=bytes;
        bad[head+11]=4;
        corrupt(bad); // valid bone, wrong standard parent
        bad=bytes;
        bad[head-3-24]=1; // last joint pivot
        corrupt(bad);
        bad=bytes;
        bad[52]=char(0xff);
        corrupt(bad);
        bad=bytes;
        bad[8]&=~2;
        corrupt(bad);
        bad=bytes;
        bad[52]=0;
        corrupt(bad);
        corrupt(changeLevel(bytes,body,0,[](auto& raw){ raw[20]|=4; }));
        corrupt(changeLevel(bytes,body,1,[](auto& raw){ raw[20]|=2; }));
        corrupt(changeLevel(bytes,body,0,[](auto& raw){ uint32_t n=60001; std::memcpy(raw.data(),&n,4); }));
        corrupt(changeLevel(bytes,body,0,[](auto& raw){ markOwnership(raw,false); }));
        check(core.LastError().find("125,000")!=std::string::npos,"Explicit body budget rejection");
        corrupt(changeLevel(bytes,body,0,[](auto& raw){
            size_t end=19+5*(uint8_t(raw[17])+256*uint8_t(raw[18]));
            std::rotate(raw.begin()+4,raw.begin()+end,raw.end());
        }));
        corrupt(bytes+"x");
        corrupt(bytes.substr(0,bytes.size()/2));
        fs::remove(package);
        check(!core.ExportPair(body,package.string()) && !fs::exists(package),"Protect Hero JSON");
        fs::remove(editable);
        auto stage=package.string()+".staging";
        fs::create_directory(stage);
        check(!core.ExportPair(body,package.string()) && fs::is_directory(stage) &&
              !fs::exists(editable) && !fs::exists(package),"Respect existing staging directory");
        fs::remove(stage);
        auto invalid=body;
        invalid.sockets.front().parent_bone_id=4;
        check(!core.ExportPair(invalid,package.string()) && !fs::exists(stage) &&
              !fs::exists(editable) && !fs::exists(package),"Roll back failed Hero verification");
        auto edited=core.EditEquipped(reopened,Slot::Arms);
        check(edited.offsets==arms.offsets && unpack(edited)==savedArms,"Rigid asymmetric armor preserved");
    }
    HeroBase prior;
    std::ofstream(recipe)<<R"({"hero_base":1,"name":"Bad","chest":200,"waist":80,"hips":90})";
    check(!core.LoadHeroBase(recipe,prior) && prior==HeroBase{},"Reject invalid proportions atomically");
    fs::remove(recipe);
    fs::remove(file);
}

void libraryTests(StudioCore& core,const fs::path& temp) {
    auto hero=core.CreateHeroProject();
    auto file=(temp/"Beacon.vox").string(), json=(temp/"weapon.json").string();
    std::ofstream(file,std::ios::binary)<<fixture();
    auto p=core.ImportPieceVox(hero,Slot::MainHand,file);
    auto pivot=RigPivot(14,317), offset=p.sockets.front().local_voxel_offset;
    auto grid=unpack(p);
    Vec3i a{pivot.x+offset.x-1,pivot.y+offset.y-5,pivot.z+offset.z+1};
    check(grid.at(a).bone_id==14 && grid.at({a.x+2,a.y+39,a.z-3}).bone_id==14 &&
          p.material_lut[1].roughness==.2f,"Native axes, socket, color and rigid hand");
    std::ofstream(file,std::ios::binary)<<fixtures::weaponVox();
    p=core.ImportPieceVox(hero,Slot::MainHand,file);
    check(p.asset_name=="Beacon" && p.voxelMeters()==kHeroVoxelMeters,"Native weapon name and scale");
    check(core.MovePiece(p,{-2,3,20}),core.LastError());
    auto expected=unpack(p);
    StudioProject loaded;
    check(core.SaveProjectJson(p,json) && core.LoadProjectJson(json,loaded) && unpack(loaded)==expected,
          "Weapon placement survives reload");
    CommandHistory history;
    check(history.WearChest(core,hero,loaded),core.LastError());
    check(core.SaveProjectJson(hero,json) && core.LoadProjectJson(json,loaded),core.LastError());
    auto edit=core.EditEquipped(loaded,Slot::MainHand);
    check(edit.offsets==p.offsets && unpack(edit)==expected && edit.asset_name=="Beacon","Named outfit edit baked once");
    check(history.Undo(hero) && !hero.equipmentStorage() && history.Redo(hero),"Weapon equip undo");
    auto reject=[&](std::string bytes) {
        std::ofstream(file,std::ios::binary)<<bytes;
        bool failed=false;
        try { p=core.ImportPieceVox(hero,Slot::MainHand,file); }
        catch (const std::exception&) { failed=true; }
        check(failed && unpack(p)==expected && unpack(core.EditEquipped(hero,Slot::MainHand))==expected,
              "Rejected VOX changed draft or worn item");
    };
    reject(fixture().substr(0,78));
    for (int count:{33,300001}) {
        std::string data;
        for (int i=0;i<count;++i)
            data+=std::string{char(i%100),char(i/100%100),char(i/10000),char(count==33 ? i+1 : 1)};
        auto chunks=chunk("SIZE",word(100)+word(100)+word(100))+chunk("XYZI",word(count)+data);
        reject("VOX "+word(150)+"MAIN"+word(0)+word(int(chunks.size()))+chunks);
    }
    fs::remove(file);
    fs::remove(json);
    std::cout<<"Native VOX weapon, placement, named outfit, undo and invalid import rollback passed.\n";
}

void bodyFitTests(StudioCore& core) {
    auto hero=core.CreateHeroProject();
    auto piece=core.CreateChest(hero,2,0,true);
    hero.layers={{"Body",VoxelLayerKind::CustomSculpt}};
    auto& shell=hero.layers.front().bricks.emplace_back();
    shell.brick_coord={0,28,0};
    auto put=[&](int x,int y,int z) {
        auto& v=shell.voxels[x+8*y+64*z];
        if (!v.material_id) ++shell.occupied_count;
        v={1,128,4};
    };
    auto& draft=piece.layers.front().bricks;
    draft={SparseBrick8x8x8{{0,28,0}}};
    draft.front().voxels[3+8*3+64*3]={1,128,4};
    draft.front().occupied_count=piece.integrity.total_shell_voxels=1;
    auto probe=[&](const char* name) {
        auto worn=hero;
        StudioProject preview;
        int clips=-1;
        check(core.FitChest(hero,piece,preview,true,clips),name);
        bool equipped=core.AttachChest(worn,piece);
        std::cout<<name<<" clips="<<clips<<" equip="<<equipped<<std::endl;
        check(equipped==(clips==0),"Fit and equip disagree");
        return clips;
    };
    for (int i=1;i<=5;++i) { put(3,i,1); put(3,i,5); put(3,5,i); }
    int arch=probe("Open arch");
    for (int i=1;i<=5;++i) for (int j=1;j<=5;++j)
        for (int k:{1,5}) { put(i,j,k); put(i,k,j); put(k,i,j); }
    check(probe("Sealed torso")==1,"Interior must block");
    check(!arch,"An arch is exterior air");
    put(3,3,7);
    check(probe("Lower sealed pocket")==1 && core.MoveChest(piece,3) &&
          probe("Upper exterior gap")==0 && core.MoveChest(piece,-3),"Separate air runs in one column");
    put(3,3,3);
    check(probe("Solid")==1,"Body surface must block");
    hero.layers.push_back({"Carve",VoxelLayerKind::CustomSculpt});
    hero.layers.back().cuts={{3,227,3},{1,227,3}};
    check(!probe("Masked opening"),"Carved tunnel must pass");
    hero.layers.back().visible=false;
    check(probe("Hide tunnel")==1,"Visibility change must invalidate cached exterior air");
    hero.layers.back().visible=true;
    check(!probe("Restore tunnel"),"Restored cuts must vent the shell again");
    hero.layers.back().cuts={{3,227,3},{1,225,1}};
    check(probe("Diagonal gap")==1,"Diagonal contact cannot vent a sealed shell");
    hero.layers.back().visible=false;
    check(probe("Hidden cut")==1,"Hidden cut cannot open a tunnel");
    hero=core.CreateHeroProject();
    piece=core.CreatePiece(hero,Slot::Legs,2,0,true);
    piece.layers.front().bricks={SparseBrick8x8x8{{0,5,0}}};
    piece.layers.front().bricks.front().voxels[0]={1,128,16};
    piece.layers.front().bricks.front().occupied_count=piece.integrity.total_shell_voxels=1;
    check(!probe("Hero shin gap"),"Free space between the mannequin legs");
}

void capSectionTests() {
    StudioProject hero;
    hero.grid=GridProfile::Hero;
    hero.height_voxels=kHeroHeight;
    hero.layers.resize(2);
    auto& body=hero.layers.front();
    body.kind=VoxelLayerKind::CustomSculpt;
    auto& gear=hero.layers.back();
    gear.kind=VoxelLayerKind::ModularOutfit;
    // Thin, off-center upper arm below a steel plate at the shoulder pivot.
    SparseBrick8x8x8 arm{{4,29,0}},plate{{5,30,0}};
    for (int x=2;x<8;++x) for (int z=0;z<6;++z) {
        if (x==2 || x==7 || z==0 || z==5) {
            arm.voxels[x+8*3+64*z]={1,128,8};
            ++arm.occupied_count;
        }
        plate.voxels[x+64*z]={2,128,8};
        ++plate.occupied_count;
    }
    body.bricks={arm};
    gear.bricks={plate};
    auto original=BuildLodPreview(hero,LodTier(0));
    auto view=original;
    AddInspectionCaps(view,hero,LodTier(0));
    check(view.cells.size()>original.cells.size(),"Shoulder section filled");
    for (auto& [pos,v]:view.cells) {
        if (original.cells.contains(pos)) check(original.cells.at(pos)==v,"Cap preserves armor and body");
        else check(v.bone_id==8 && v.material_id==1 && pos.y<=235 && pos.x>=34 && pos.x<=39 &&
                   pos.z>=0 && pos.z<=5,"Cap stays inside underlying arm and uses its finish");
    }
    check(BuildLodPreview(hero,LodTier(0)).cells==original.cells,"Caps leave source unchanged");

    // A covered knee needs lining on both segments. The authored shell
    // and the shape of the cap remain identical when the finish changes.
    body.bricks.clear();
    gear.bricks.clear();
    hero.material_lut={{1,"skin","Skin","organic"},{2,"pad","Pad","cloth"}};
    auto ring=[](VoxelLayer& layer,int y,int radius,uint8_t material,uint8_t bone) {
        for (int x:{22-radius,23+radius}) for (int z:{-1-radius,radius}) {
            SparseBrick8x8x8 b{{x>>3,y>>3,z>>3}};
            b.voxels[(x&7)+8*(y&7)+64*(z&7)]={material,128,bone};
            b.occupied_count=1;
            layer.bricks.push_back(b);
        }
    };
    auto knee=[&] {
        auto result=BuildLodPreview(hero,LodTier(0));
        AddInspectionCaps(result,hero,LodTier(0));
        return result.cells.at({23,82,0});
    };
    ring(body,80,5,1,16);
    check(knee().material_id==1,"Bare knee retains skin");
    ring(gear,80,8,2,16);
    check(knee().material_id==1,"Greave alone cannot cover a joint");
    ring(gear,84,8,2,15);
    check(knee().material_id==2 && knee().bone_id==16,"Wrapped cloth lines rigid knee");
    auto covered=BuildArticulatedLod(hero,LodTier(0));
    check(covered.joints.at({23,82,0}).material_id==2,"Runtime knee uses the cloth lining");
    hero.material_lut.back().metallic=.5f;
    check(knee().material_id==1,"Metal cannot supply lining");
    hero.material_lut.back().metallic=0;
    gear.visible=false;
    check(knee().material_id==1,"Hidden gear cannot supply lining");

    // A hollow hip splits below the pivot and turns down at the inner thigh.
    body.bricks.clear();
    for (int x=8;x<=12;++x) for (int y=136;y<=140;++y) for (int z:{-6,5}) {
        SparseBrick8x8x8 b{{x>>3,y>>3,z>>3}};
        b.voxels[(x&7)+8*(y&7)+64*(z&7)]={1,128,uint8_t(y==140 || x==8 ? 1 : 15)};
        b.occupied_count=1;
        body.bricks.push_back(b);
    }
    auto articulated=BuildArticulatedLod(hero,LodTier(0));
    for (int z=-5;z<5;++z) {
        check(articulated.joints.at({12,139,z}).bone_id==15 &&
              articulated.joints.at({12,140,z}).bone_id==1,"Closed hip end faces");
        check(articulated.joints.at({8,137,z}).bone_id==1 &&
              articulated.joints.at({9,137,z}).bone_id==15,"Inner thigh return");
    }
    check(articulated.joints.at({12,137,0}).bone_id==1,"Inset pelvis overlaps thigh");
}

void rigidEquipmentTests(StudioCore& core,const fs::path& temp) {
    auto hero=core.CreateHeroProject();
    {
        auto shirt=core.CreatePiece(hero,Slot::Chest,2,0,true);
        auto& parts=shirt.layers.front().bricks;
        parts.clear();
        for (int i=0;i<4;++i) {
            SparseBrick8x8x8 b{{0,20+i*3,6}};
            b.voxels[0]={1,128,uint8_t(i+1)};
            b.occupied_count=1;
            parts.push_back(b);
        }
        check(core.ValidateRig(shirt).IsValidForExport(),"All four torso segments mount");
        parts[0].voxels[5]={1,128,1};
        ++parts[0].occupied_count;
        check(core.ValidateRig(shirt).orphan_voxel_count==1,"Detached shirt island is still reported");
    }
    auto draft=(temp/"rigid-draft.json").string();
    auto cells=[](const StudioProject& p){return BuildLodPreview(p,LodTier(0)).cells;};
    for (auto slot:{Slot::Arms,Slot::Legs}) {
        auto piece=core.CreatePiece(hero,slot,2,0,true);
        auto& bricks=piece.layers.front().bricks;
        bricks.clear();
        auto add=[&](int x,int y,uint8_t bone) {
            SparseBrick8x8x8 b{{x,y,6}};
            b.voxels[0]={1,128,bone};
            b.occupied_count=1;
            bricks.push_back(b);
        };
        if (slot==Slot::Arms) {
            add(8,21,9); add(-8,21,13);
            check(!core.PieceCell(slot,{0,168,48},13) && !core.PieceCell(slot,{-1,168,48},9),"Forearm side");
            auto target=hero;
            std::ranges::find(target.sockets,"socket_shoulder_r",&NamedSocket::socket_id)->local_voxel_offset.x--;
            auto moved=piece;
            check(core.MovePiece(moved,{},0,false,&target) && cells(moved).contains({-65,168,48}) &&
                  cells(moved).contains({64,168,48}),"Forearms use their own shoulder");
        } else {
            add(0,19,1);
            add(3,14,15); add(-3,14,19);
            add(3,6,16); add(-3,6,20);
            add(3,1,17); add(-3,1,21);
            check(!core.PieceCell(slot,{0,8,48},21) && !core.PieceCell(slot,{-1,112,48},15) &&
                  !core.MovePiece(piece,{-1,0,0},1),"Paired leg placement");
        }
        piece.integrity=core.ValidateRig(piece);
        check(piece.integrity.IsValidForExport(),"Mounted rigid panels");
        piece.layers.back().bricks={bricks.front()};
        auto& paint=piece.layers.back().bricks.front().voxels[0];
        paint.material_id=4;
        paint.bone_id=slot==Slot::Arms ? 8 : 16;
        check(!core.AttachChest(hero,piece),"Reject paint on a different allowed bone");
        paint.bone_id=bricks.front().voxels[0].bone_id;
        StudioProject loaded;
        check(core.SaveProjectJson(piece,draft) && core.LoadProjectJson(draft,loaded) &&
              core.AttachChest(hero,loaded),core.LastError());
        auto edited=core.EditEquipped(hero,slot);
        check(cells(edited)==cells(piece) && core.Equip(hero,slot,0) && !core.Equipped(hero,slot) &&
              core.AttachChest(hero,edited),"Remove and re-equip painted panels");
    }
    auto path=(temp/"rigid.wolchar").string();
    StudioProject runtime,json;
    check(core.ExportPair(hero,path) && core.LoadRuntime(path,runtime) &&
          core.LoadProjectJson((temp/"rigid.json").string(),json),core.LastError());
    for (int i=0;i<4;++i)
        check(BuildLodPreview(runtime,LodTier(i)).cells==BuildLodPreview(json,LodTier(i)).cells,"Rigid LOD round trip");
    auto preview=BuildLodPreview(runtime,LodTier(0));
    for (auto stance:{ViewportPose::Walk,ViewportPose::Combat}) {
        auto pose=InspectHeroPose(preview,stance);
        auto verify=[&](Vec3i pos,int bone,int legacy) {
            check(preview.cells.at(pos).bone_id==bone && pose[bone].sine!=pose[legacy].sine,"Independent rigid pose");
        };
        verify({64,168,48},9,8); verify({-64,168,48},13,12);
        verify({24,8,48},17,16); verify({-24,8,48},21,20);
        verify({24,112,48},15,16); verify({-24,112,48},19,20);
        if (stance==ViewportPose::Combat) verify({0,152,48},1,4);
    }
    fs::remove(draft);
    fs::remove(path);
    fs::remove(temp/"rigid.json");
    std::cout<<"Rigid limb and pelvis bindings, paired placement, paint, re-equip and export passed.\n";
}

void placementTests(StudioCore& core,const fs::path& temp) {
    auto file=(temp/"placement.json").string();
    for (auto slot:{Slot::Arms,Slot::Legs}) {
        auto hero=core.CreateHeroProject();
        auto piece=core.CreatePiece(hero,slot,4,0,true);
        auto seeds=unpack(piece);
        auto left=seeds.rbegin()->first,right=seeds.begin()->first;
        CommandHistory history;
        SculptBrushState paint{SculptTool::PaintColor,1,BrushShape::Cube,false};
        paint.active_material_id=4;
        check(history.Apply(piece,{left,{left.x,left.y,left.z+1}},paint),"Paint left");
        check(history.Apply(piece,{right,{right.x,right.y,right.z+1}},SculptTool::AddBrush),"Extend right");
        if (slot==Slot::Arms) {
            piece.selection={left,right};
            piece.layers[0].cuts={{left.x,left.y+2,left.z}};
        }
        auto before=piece;
        auto cells=[](const StudioProject& p){return BuildLodPreview(p,LodTier(0)).cells;};
        auto original=cells(piece);
        auto next=piece;
        check(core.MovePiece(next,{3,2,1},1) && cells(next).at(right)==original.at(right),"Move left only");
        history.ReplaceDraft(piece,std::move(next));
        next=piece;
        check(core.MovePiece(next,{-2,-1,3},-1),"Move right only");
        history.ReplaceDraft(piece,std::move(next));
        auto moved=cells(piece);
        for (auto [c,v]:original) {
            auto d=c.x<0 ? Vec3i{-2,-1,3} : Vec3i{3,2,1};
            check(moved.at({c.x+d.x,c.y+d.y,c.z+d.z})==v,"Preserve painted and edited rigid cells");
        }
        if (slot==Slot::Arms)
            check(piece.selection.contains({right.x-2,right.y-1,right.z+3}) &&
                  piece.layers[0].cuts.contains({left.x+3,left.y+4,left.z+1}),"Move cuts and selection");
        check(history.Undo(piece) && piece.offsets[1]==Vec3i{} && history.Redo(piece) &&
              cells(piece)==moved,"Undo and redo one side");
        StudioProject saved;
        check(core.SaveProjectJson(piece,file) && core.LoadProjectJson(file,saved) &&
              saved.offsets==piece.offsets && cells(saved)==moved,"Reopen asymmetric draft");
        auto json=nlohmann::json::parse(std::ifstream(file));
        check(json["schema_version"]=="0.8.9","Gate XYZ placement from older editors");
        auto reject=[&](auto change) {
            auto bad=json;
            change(bad);
            std::ofstream(file)<<bad;
            check(!core.LoadProjectJson(file,saved) && cells(saved)==moved,"Reject corrupt placement atomically");
        };
        reject([](auto& j){j["socket_offsets"][1][0]=21;});
        reject([](auto& j){j["socket_offsets"][1][0]=UINT64_MAX;});
        reject([](auto& j){j["socket_offsets"][0][2]=4;});
        reject([](auto& j){j.erase("piece_fit");});
        reject([](auto& j){j["chest_fit"]=j["piece_fit"];});
        reject([](auto& j){j["schema_version"]="0.8.7";});
        reject([](auto& j){
            j["sockets"]=nlohmann::json::array({j["sockets"].at(0)});
            j["sockets"][0]["id"]="socket_chest";
            j["sockets"][0]["bone"]=4;
        });
        CommandHistory wear;
        check(wear.WearChest(core,hero,saved) && wear.Undo(hero) && wear.Redo(hero) &&
              core.SaveProjectJson(hero,file) && core.LoadProjectJson(file,saved),"Equip and reopen placement");
        auto edited=core.EditEquipped(saved,slot);
        check(edited.offsets==piece.offsets && cells(edited)==moved && edited.selection==piece.selection &&
              edited.layers.front().cuts==piece.layers.front().cuts &&
              edited.layers.back().bricks==piece.layers.back().bricks &&
              edited.material_lut[3].albedo_rgb==piece.material_lut[3].albedo_rgb,"Restore placement and finish");
        auto reset=edited;
        check(core.MovePiece(reset,{},1,true) && reset.offsets[1]==piece.offsets[1] &&
              cells(reset).at(left)==original.at(left),"Reset left only");
        CommandHistory edit;
        edit.ReplaceDraft(edited,std::move(reset));
        check(edit.Undo(edited) && edited.offsets==piece.offsets && cells(edited)==moved,"Undo after reopen");
        check(core.MovePiece(edited,{},0,true) && cells(edited)==original && edited.selection==before.selection,
              "Reset all preserves geometry");
        check(core.MovePiece(edited,{0,20,0},1) && !core.MovePiece(edited,{0,1,0}) &&
              !core.MovePiece(edited,{INT_MAX,0,0}) && edited.offsets[1]==Vec3i{},"Atomic offset limit");
        edited.selection={{0,120,0}};
        check(!core.MovePiece(edited,{-1,0,0},1),"Reject crossing center");
        edited.selection={{-200,120,0}};
        check(!core.MovePiece(edited,{-1,0,0},-1),"Reject outside volume");
        auto other=core.CreateHeroProject();
        auto mount=slot==Slot::Arms ? "socket_shoulder_r" : "socket_legs";
        std::ranges::find(other.sockets,mount,&NamedSocket::socket_id)->local_voxel_offset.x-=1;
        StudioProject preview;
        int clips=0;
        check(!core.FitChest(other,edited,preview,false,clips) && !core.AttachChest(other,edited) &&
              !other.equipmentCells(),"Rebased selection exceeds slot");
        edited.layers.front().cuts=edited.selection;
        edited.selection.clear();
        check(!core.FitChest(other,edited,preview,false,clips) && !core.AttachChest(other,edited),
              "Rebased cut exceeds slot");
        check(core.MoveChest(before,2) && core.SaveProjectJson(before,file) &&
              !nlohmann::json::parse(std::ifstream(file)).contains("socket_offsets") &&
              core.LoadProjectJson(file,saved) && saved.offsets[1].z==2 &&
              core.MovePiece(saved,{},0,true) && cells(saved)==original,"Read legacy shared depth");
    }
    fs::remove(file);
}

void inspectionTests(StudioCore& core,const fs::path& temp) {
    auto hero=core.CreateHeroProject();
    auto legacy=hero;
    check(core.Equip(legacy,Slot::Hair,1),"Attach hair");
    std::erase_if(legacy.sockets,[](auto& s){return s.socket_id=="socket_hair";});
    legacy.attached_modular_parts["socket_hair"]="custom_hair";
    check(core.ValidateRig(legacy).IsRigValid(),"Head socket anchors legacy hair with custom ID");
    VoxelLayer patch{"Custom patch",VoxelLayerKind::ModularOutfit};
    patch.bricks.push_back(hero.layers.front().bricks.front());
    legacy.layers.push_back(std::move(patch));
    check(core.ValidateRig(legacy).IsRigValid(),"Unslotted patch retains body connectivity");
    auto piece=core.CreatePiece(hero,Slot::Arms,2,0,true);
    auto seed=unpack(piece).rbegin()->first;
    CommandHistory history;
    while (seed.y>190) {
        Vec3i below{seed.x,seed.y-1,seed.z};
        check(history.Apply(piece,{seed,below},SculptTool::AddBrush),"Extend elbow plate");
        seed=below;
    }
    Vec3i loose{8,192,48};
    SparseBrick8x8x8 b{{1,24,6}};
    b.voxels[0]={1,128,8};
    b.occupied_count=1;
    auto& bricks=piece.layers.front().bricks;
    bricks.insert(bricks.begin(),b);
    ++piece.integrity.total_shell_voxels;
    auto inspect=[&](const StudioProject& p) {
        auto r=core.ValidateRig(p);
        check(r.joint_bridge_count==2 && r.first_bridge && r.bridge_zone=="Left elbow" &&
              r.orphan_voxel_count==1 && r.first_orphan==loose,"Locate elbow and loose cell independently");
    };
    inspect(piece);
    std::reverse(bricks.begin(),bricks.end());
    inspect(piece);
    auto file=(temp/"inspect.json").string();
    StudioProject loaded;
    check(core.SaveProjectJson(piece,file) && core.LoadProjectJson(file,loaded),"Reopen warning draft");
    inspect(loaded);
    check(core.AttachChest(hero,loaded),"Attach warning draft");
    inspect(hero);
    check(core.SaveProjectJson(hero,file) && core.LoadProjectJson(file,loaded),"Reopen warning outfit");
    inspect(loaded);
    inspect(core.EditEquipped(loaded,Slot::Arms));
    auto& arm=*std::ranges::find(loaded.layers,"Studio Arms",&VoxelLayer::name);
    auto invalid=loaded;
    std::erase_if(invalid.sockets,[](auto& s){return s.socket_id=="socket_shoulder_r";});
    check(core.ValidateRig(invalid).orphan_voxel_count==2,"Right seed requires a real shoulder mount");
    arm.visible=false;
    check(core.ValidateRig(loaded).IsRigValid(),"Hidden plate leaves intentional body caps valid");
    fs::remove(file);
    std::cout<<"Elbow bridge, detached cell, draft and worn round trips passed.\n";
}

void materialTests(StudioCore& core,const fs::path& temp) {
    auto presets=LoadMaterialPresets(STUDIO_PRESETS);
    check(presets.size()==24 && presets.front().display_name=="Matte Skin" &&
          presets.front().albedo_rgb[0]==224/255.f,"Read preset colors");
    auto file=(temp/"materials.json").string();
    auto data=nlohmann::json::parse(std::ifstream(STUDIO_PRESETS));
    for (auto key:{"albedo","roughness","name","id"}) {
        auto bad=data;
        bad["materials"][1][key]=key==std::string("id") ? "matte_skin" : " ";
        std::ofstream(file)<<bad;
        bool rejected=false;
        try { LoadMaterialPresets(file); } catch (const std::exception&) { rejected=true; }
        check(rejected,"Malformed bundled preset");
    }
    auto hero=core.CreateHeroProject();
    auto chest=core.CreatePiece(hero,Slot::Chest);
    CommandHistory edits;
    auto index=edits.AddMaterial(chest,presets.back());
    auto accent=chest.material_lut.at(index);
    accent.display_name="Special trim";
    check(accent.id==5 && edits.EditMaterial(chest,accent),"Fifth named swatch");
    auto duplicate=edits.AddMaterial(chest,accent);
    check(chest.material_lut[duplicate].id==6 && chest.material_lut[duplicate].key!=accent.key,"Independent copy");
    auto pos=unpack(chest).begin()->first;
    SculptBrushState paint{SculptTool::PaintColor,1,BrushShape::Cube,false};
    paint.active_material_id=5;
    check(edits.Apply(chest,{pos,{pos.x,pos.y,pos.z+1}},paint),"Paint accent");
    chest.layers.back().visible=false;
    check(edits.CleanMaterials(chest)==1 && chest.material_lut.back()==accent &&
          edits.Undo(chest) && chest.material_lut.size()==6 && edits.Redo(chest),"Hidden paint protection and cleanup undo");
    chest.layers.back().visible=true;
    StudioProject loaded;
    check(core.SaveProjectJson(chest,file) && core.LoadProjectJson(file,loaded) &&
          loaded.material_lut==chest.material_lut,"Piece palette round trip");
    auto invalid=chest;
    invalid.material_lut.back().id=4;
    check(!core.AttachChest(hero,invalid) && hero.material_lut.size()==3,"Reject duplicate IDs");
    invalid.material_lut.back().id=33;
    check(!core.SaveProjectJson(invalid,file) && core.LoadProjectJson(file,loaded) &&
          loaded.material_lut==chest.material_lut,"Invalid piece preserves good save");

    check(core.AttachChest(hero,core.CreatePiece(hero,Slot::Head)),"Neighbor slot");
    auto initial=hero.material_lut;
    auto head=core.EditEquipped(hero,Slot::Head);
    {
        auto collision=hero;
        collision.material_lut.front().key="voxel_251";
        auto original=collision.material_lut;
        check(core.AttachChest(collision,chest) && collision.material_lut.at(original.size()).key=="voxel_251_" &&
              core.Equip(collision,Slot::Chest,0) && collision.material_lut==original,"Avoid colliding worn keys");
    }
    for (int i=0;i<4;++i) {
        check(core.AttachChest(hero,chest) && !edits.CleanMaterials(hero),"Worn palettes stay intact");
        auto reopened=core.EditEquipped(hero,Slot::Chest);
        reopened.material_lut.back().roughness=.12f;
        check(core.AttachChest(hero,reopened) && hero.material_lut.size()==initial.size()+5 &&
              core.EditEquipped(hero,Slot::Chest).material_lut.back().roughness==.12f,"Replace without leaking");
        check(core.SaveProjectJson(hero,file) && core.LoadProjectJson(file,loaded) &&
              loaded.material_lut==hero.material_lut,"Outfit material round trip");
        check(core.Equip(hero,Slot::Chest,0) && hero.material_lut==initial &&
              core.EditEquipped(hero,Slot::Head).material_lut==head.material_lut,"No collateral changes");
    }
    {
        auto draft=chest;
        CommandHistory local;
        local.AddMaterial(draft,accent);
        local.AddMaterial(draft,accent);
        auto& base=draft.layers.front().bricks.front();
        auto cell=std::ranges::find_if(base.voxels,[](auto v){ return v.material_id!=0; });
        cell->material_id=7;
        check(local.CleanMaterials(draft)==1 && draft.material_lut.back().id==7,"Sparse palette stays valid");
        auto sparse=draft.material_lut;
        auto reused=local.AddMaterial(draft,accent);
        check(draft.material_lut.at(reused).id==6 && local.Undo(draft) && draft.material_lut==sparse &&
              local.Undo(draft) && draft.material_lut.size()==7 && local.Redo(draft) &&
              draft.material_lut==sparse,"Recycled IDs and undo restore exact table");
        auto worn=hero;
        check(core.AttachChest(worn,draft),"Equip sparse piece");
        auto layer=std::ranges::find(worn.layers,std::string("Studio Chest"),&VoxelLayer::name);
        check(layer!=worn.layers.end() && layer->palette.size()==6,"Sparse palette mapped once");
        layer->visible=false;
        check(!local.CleanMaterials(worn),"Keep hidden equipment palette");
        auto restored=core.EditEquipped(worn,Slot::Chest);
        check(restored.material_lut.size()==6 && restored.material_lut.back().display_name==accent.display_name,
              "Reopen sparse palette");
    }
    auto fill=[&](StudioProject& p) {
        CommandHistory history;
        while (AvailableMaterials(p)>0) history.AddMaterial(p,accent);
        auto before=p.material_lut;
        auto count=history.UndoCount();
        bool rejected=false;
        try { history.AddMaterial(p,accent); } catch (const std::exception&) { rejected=true; }
        check(rejected && before==p.material_lut && history.UndoCount()==count,"Atomic palette overflow");
    };
    fill(chest);
    auto capped=chest.material_lut;
    check(core.MaterialAt(chest,pos,true)<0 && chest.material_lut==capped,"Isolation respects piece capacity");
    {
        auto legacy=core.CreateHeroProject();
        check(core.Equip(legacy,Slot::Chest,1),"Implicit kit palette");
        auto& gear=*std::ranges::find(legacy.layers,std::string("Studio Chest"),&VoxelLayer::name);
        int isolated=0;
        for (auto& b:gear.bricks) for (int i=0;i<512 && isolated<32;++i) {
            if (!b.voxels[i].material_id) continue;
            auto c=b.brick_coord;
            if (core.MaterialAt(legacy,{8*c.x+i%8,8*c.y+i/8%8,8*c.z+i/64},true)>=0) ++isolated;
            else break;
        }
        check(isolated<32 && core.EditEquipped(legacy,Slot::Chest).material_lut.size()==32,
              "Legacy isolation keeps piece editable");
    }
    check(chest.material_lut.size()==32 && core.AttachChest(hero,chest),"Full piece accepted");
    fill(hero);
    auto full=hero.material_lut;
    check(full.size()==255 && core.AttachChest(hero,chest) && std::ranges::is_permutation(hero.material_lut,full),
          "Replace at full capacity using released IDs");
    full=hero.material_lut;
    check(!core.AttachChest(hero,core.CreatePiece(hero,Slot::Arms)) && hero.material_lut==full &&
          core.EditEquipped(hero,Slot::Chest).material_lut.size()==32,"Failed equip preserves full outfit");
    fs::remove(file);
    auto classic=core.CreateDefaultPlaceholderProject();
    CommandHistory classicHistory;
    check(classic.material_lut.at(classicHistory.AddMaterial(classic,accent)).id==12 &&
          classicHistory.CleanMaterials(classic)==1 && classic.material_lut.size()==3,"Classic reserved IDs");
}

void poseFitTests() {
    StudioProject hero;
    hero.grid=GridProfile::Hero;
    hero.height_voxels=317;
    hero.layers.resize(2);
    auto& gear=hero.layers.back();
    gear.kind=VoxelLayerKind::ModularOutfit;
    auto add=[](VoxelLayer& layer,Vec3i p,uint8_t bone) {
        auto& b=layer.bricks.emplace_back();
        b.brick_coord={p.x>>3,p.y>>3,p.z>>3};
        b.voxels[(p.x&7)+8*(p.y&7)+64*(p.z&7)]={1,128,bone};
        b.occupied_count=1;
    };
    // Walk turns the arm 22 degrees about Y=240, Z=0. The center
    // reaches (221.73,-6.84) and crosses two static shell cells.
    add(gear,{40,220,0},8);
    add(hero.layers.front(),{40,221,-7},0);
    add(hero.layers.front(),{40,222,-7},0);
    add(hero.layers.front(),{40,219,0},8); // face contact stays clean
    auto walk=InspectHeroFit(hero,ViewportPose::Walk);
    check(walk.complete && walk.gear==1 && walk.newClips==1 && !walk.restBlocked,"One Walk clip per gear cell");
    check(!InspectHeroFit(hero,ViewportPose::Combat).newClips,"Clean Combat pose");
    check(!InspectHeroFit(hero,ViewportPose::TPose).newClips,"Clean Neutral pose");
    add(hero.layers.front(),{40,220,0},0);
    walk=InspectHeroFit(hero,ViewportPose::Walk);
    check(walk.restBlocked==1 && !walk.newClips,"Existing fit failure excluded");
    gear.visible=false;
    check(!InspectHeroFit(hero,ViewportPose::Walk).gear,"Hidden gear ignored");
    gear.visible=true;
    hero.layers.emplace_back().cuts.insert({40,220,0});
    check(!InspectHeroFit(hero,ViewportPose::Walk).gear,"Cut gear ignored");
    std::cout<<"Pose fit passed: Walk 1 new, Combat 0, Neutral 0, existing 1 excluded.\n";
}

void poseFitLimitTest() {
    // In Combat, stack eleven rigid segments into one two-cell bin per X.
    // Gear in the neighboring bins is far enough away to avoid early hits.
    // 44 body x 142 gear x 1600 slices exceeds the real 8M comparison cap.
    StudioProject hero;
    hero.grid=GridProfile::Hero;
    hero.height_voxels=317;
    hero.layers.resize(2);
    hero.layers[1].kind=VoxelLayerKind::ModularOutfit;
    auto pose=InspectHeroPose({kHeroVoxelMeters,1,{}},ViewportPose::Combat);
    std::map<Vec3i,SparseBrick8x8x8> bricks[2];
    for (int bone:{0,3,5,8,9,12,13,15,16,19,20}) {
        auto t=pose[bone];
        float y=2001-t.translation.y,z=1001-t.translation.z;
        int cy=int(t.cosine*y+t.sine*z),cz=int(t.cosine*z-t.sine*y);
        for (int j=cy-5;j<=cy+5;++j) for (int k=cz-5;k<=cz+5;++k) {
            auto q=t.Apply({0,j+.5f,k+.5f});
            float r=std::max(std::abs(q.y-2001),std::abs(q.z-1001));
            if (r>=3 || (r>=1 && r<2.43f)) continue;
            for (int x=0;x<200;++x) {
                Vec3i c{x,j>>3,k>>3};
                auto& b=bricks[r>=1][c];
                b.brick_coord=c;
                for (int i=0;i<8;++i) b.voxels[i+8*(j&7)+64*(k&7)]={1,128,uint8_t(bone)};
                b.occupied_count+=8;
            }
        }
    }
    for (int i:{0,1}) for (auto& [c,b]:bricks[i]) hero.layers[i].bricks.push_back(b);
    auto fit=InspectHeroFit(hero,ViewportPose::Combat);
    check(!fit.complete && !fit.newClips && !fit.restBlocked,"Exhausted pose check cannot certify zero hits");
}

int main() try {
    capSectionTests();
    poseFitTests();
    poseFitLimitTest();
    StudioCore core;
    auto p = core.CreateDefaultPlaceholderProject();
    auto cells = unpack(p);
    check(BuildLodPreview(p,LodTier::Lod0_2_5cm).cells==cells,"exact authored preview");
    auto previousCount=cells.size();
    for (int level=1;level<4;++level) {
        auto preview=BuildLodPreview(p,LodTier(level));
        check(preview.meters_per_voxel==kBaseVoxelSizeMeters*(1<<level) &&
              preview.framing_height_m==1.75f && preview.cells.size()<previousCount,"LOD scale and reduction");
        previousCount=preview.cells.size();
        bool grounded=false, crown=false;
        for (const auto& [q,v]:preview.cells) {
            grounded|=q.y==0;
            crown|=q.y==(69>>level);
            check(preview.cells.contains({-q.x-1,q.y,q.z}),"signed LOD symmetry");
            bool found=false;
            int step=1<<level;
            for (int i=0;i<step*step*step && !found;++i) {
                auto it=cells.find({q.x*step+i%step,q.y*step+i/step%step,q.z*step+i/step/step});
                found=it!=cells.end() && it->second==v;
            }
            check(found,"real rigid source sample");
        }
        check(grounded && crown,"ground and crown placement");
    }
    check(unpack(p)==cells,"LOD preserves source");
    {
        auto scene=p;
        scene.layers.resize(1);
        scene.layers.front().bricks.assign(1,{});
        auto& v=scene.layers.front().bricks.front().voxels;
        auto sample=[&](LodTier tier) {return BuildLodPreview(scene,tier).cells.at({0,0,0});};
        v[0]={1,100,3};
        v[1]={3,110,6};
        check(sample(LodTier::Lod1_5_0cm)==v[1],"eye tie");
        scene.material_lut[0].emissive=1;
        check(sample(LodTier::Lod1_5_0cm)==v[0],"emissive tie");
        scene.material_lut[0].emissive=0;
        v[1]={2,111,5};
        scene.material_lut[1].metallic=.5f;
        check(sample(LodTier::Lod1_5_0cm)==v[1],"metallic tie");
        v[1]=v[8]=v[9]=v[0];
        v[2]=v[16]={2,115,5};
        check(sample(LodTier::Lod2_10_0cm)==v[2],"two sparse child cells outvote one dense cell");
    }
    {
        StudioProject scene;
        scene.layers.resize(3);
        for (auto& layer:scene.layers) layer.bricks.resize(1);
        auto& base=scene.layers[0].bricks[0].voxels;
        base[0]=base[1]={1,125,3};
        base[8]={2,115,4};
        scene.layers[1].cuts.insert({0,1,0});
        auto& paint=scene.layers[2];
        paint.kind=VoxelLayerKind::VoxelPaint;
        paint.bricks[0].voxels[0]=paint.bricks[0].voxels[8]={5,111,9};
        auto visible=BuildLodPreview(scene,LodTier::Lod0_2_5cm);
        check(visible.cells.size()==2 && visible.cells.at({0,0,0})==PackedVoxel{5,125,3},"paint on supported cells only");
        paint.visible=false;
        auto coarse=BuildLodPreview(scene,LodTier::Lod1_5_0cm);
        check(coarse.cells.size()==1 && coarse.cells.begin()->second==base[0],"hidden paint and cuts");
    }
    std::cout<<"LOD 0-3 scale, rigid binding, placement, paint and cuts passed.\n";
    int bottom = 100, top = 0;
    std::set<int> bones;
    for (auto& [a,v] : cells) {
        bottom = std::min(bottom,a.y);
        top = std::max(top,a.y);
        check(cells.contains({-a.x-1,a.y,a.z}), "X mirror");
        bones.insert(v.bone_id);
    }
    check(bottom == 0 && top == 69 && cells.size() <= 20000 && bones.size() == 22, "mannequin");
    check(p.layers.size() == 6 && p.sockets.size() == 10, "default metadata");
    std::set<Vec3i> connected;
    std::vector<Vec3i> stack{cells.begin()->first};
    while (!stack.empty()) {
        auto [x,y,z] = stack.back();
        stack.pop_back();
        for (auto q : {Vec3i{x+1,y,z}, Vec3i{x-1,y,z}, Vec3i{x,y+1,z}, Vec3i{x,y-1,z},
                       Vec3i{x,y,z+1}, Vec3i{x,y,z-1}})
            if (cells.contains(q) && connected.insert(q).second) stack.push_back(q);
    }
    check(connected.size() == cells.size(), "disconnected mannequin shell");
    std::cout << "Mannequin: " << cells.size() << " voxels, y=" << bottom << ".." << top << '\n';

    auto temp = fs::temp_directory_path() / ("studio-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directory(temp);
    rigidEquipmentTests(core,temp);
    heroBaseTests(core,temp);
    libraryTests(core,temp);
    bodyFitTests(core);
    placementTests(core,temp);
    inspectionTests(core,temp);
    materialTests(core,temp);
    {
        auto hero=core.CreateHeroProject();
        auto report=core.ValidateRig(hero);
        auto shell=unpack(hero);
        check(hero.height_voxels==317 && hero.voxelMeters()==.005678f &&
              hero.shellBudget()==125000 && hero.sockets.size()==p.sockets.size(),"Hero grid");
        check(report.IsRigValid() && report.IsValidForExport() &&
              report.visible_voxels==shell.size() && shell.size()<=125000,"Hero shell and rig");
        for (size_t i=0;i<p.sockets.size();++i)
            check(hero.sockets[i].socket_id==p.sockets[i].socket_id &&
                  hero.sockets[i].parent_bone_id==p.sockets[i].parent_bone_id,"Hero socket binding");
        check(hero.sockets.front().local_voxel_offset.y==45,"Hero head socket");
        int bottom=317,top=-1;
        for (auto& [pos,v]:shell) {
            bottom=std::min(bottom,pos.y);
            top=std::max(top,pos.y);
            check(shell.contains({-pos.x-1,pos.y,pos.z}),"Hero shell symmetry");
        }
        check(bottom==0 && top==316,"grounded Hero");
        for (int level=0;level<4;++level) {
            auto lod=BuildLodPreview(hero,LodTier(level));
            check(lod.meters_per_voxel==.005678f*(1<<level) &&
                  std::abs(lod.framing_height_m-1.799926f)<1e-6f,"Hero LOD scale");
            if (!level) check(lod.cells==shell,"Hero LOD 0 occupancy");
        }
        report.total_shell_voxels=125000;
        check(report.IsRigValid(),"Hero budget boundary");
        ++report.total_shell_voxels;
        check(!report.IsRigValid(),"Hero over budget");
        auto target=(temp/"hero.json").string();
        {
            auto target=(temp/"layers.json").string();
            auto model=hero;
            CommandHistory edits;
            auto base=model.sculptIndex();
            check(edits.Stack(model,base,StackAction::Create,"Horns"),"Create Horns");
            size_t horns=model.sculptIndex();
            CellHit top{{0,316,0},{0,317,0}}, tip{{0,317,0},{0,318,0}};
            SculptBrushState add{SculptTool::AddBrush,1,BrushShape::Cube,true};
            check(edits.Apply(model,top,add) && model.layers[base].bricks.empty() &&
                  model.bodyCells()==hero.bodyCells()+2,"Isolated horns");
            check(edits.EditLayer(model,horns,LayerAction::Visibility) &&
                  BuildLodPreview(model,LodTier(0)).cells==shell && !edits.Apply(model,top,add) &&
                  edits.Undo(model),"Hide horns and restore");
            check(edits.EditLayer(model,horns,LayerAction::Lock) &&
                  !edits.Stack(model,horns,StackAction::Delete) && !edits.Apply(model,tip,add) &&
                  edits.Undo(model),"Locked sculpt");
            check(edits.Select(model,{tip.position}) && !edits.Apply(model,tip,add) &&
                  core.MaterialAt(model,top.position,true)<0,"Mask restricts new cells and unique edits");
            SculptBrushState color{SculptTool::PaintColor,1,BrushShape::Cube,true};
            color.active_material_id=3;
            check(edits.Apply(model,tip,color) && model.layers.back().bricks.size()==1 &&
                  !edits.Apply(model,top,color),"Mask checks both mirror targets");
            check(edits.SelectLayer(model,horns) && model.selection.size()==2,"Select horns");
            bool rejected=false;
            try { core.ExtractSelection(model,Slot::Chest); }
            catch (const std::runtime_error&) { rejected=true; }
            check(rejected && model.selection.size()==2,"Reject horns outside chest volume");
            auto piece=core.ExtractSelection(model,Slot::Head);
            auto legs=core.ExtractSelection(model,Slot::Legs);
            auto legCells=BuildLodPreview(legs,LodTier(0)).cells;
            check(legCells.at({-1,317,0}).bone_id==20 && legCells.at({0,317,0}).bone_id==16,
                  "Paired extraction uses rigid side bindings");
            legs.selection=model.selection;
            legs.layers[0].cuts=legs.selection;
            check(core.MoveChest(legs,1) && legs.selection==legs.layers[0].cuts &&
                  legs.selection.contains({-1,317,1}) && legs.selection.contains({0,317,1}),"Translate both leg masks");
            check(piece.bodyCells()==2 && core.PieceSlot(piece)==Slot::Head &&
                  !piece.layers.back().bricks.empty() && model.selection.size()==2 &&
                  core.SaveProjectJson(piece,target),"Non-destructive headwear extraction");
            StudioProject loaded;
            auto reuse=hero;
            check(core.LoadProjectJson(target,loaded) && core.AttachChest(reuse,loaded),"Reuse extracted piece");
            check(edits.Stack(model,horns,StackAction::Duplicate,"Second"),"Duplicate sculpt");
            auto unpainted=Vec3i{-1,317,0};
            auto original=BuildLodPreview(model,LodTier(0)).cells.at(unpainted).material_id;
            for (auto& b:model.layers[horns+1].bricks) for (auto& v:b.voxels)
                if (v.material_id) v.material_id=original==1 ? 2 : 1;
            check(edits.Apply(model,tip,SculptTool::SubtractChisel) && !model.layers.back().bricks.empty() &&
                  edits.Undo(model),"Cut duplicate preserves underlying paint");
            check(edits.Stack(model,horns+1,StackAction::Lower) && model.layers[horns].name=="Second" &&
                  BuildLodPreview(model,LodTier(0)).cells.at(unpainted).material_id==original &&
                  edits.Undo(model) && model.layers[horns].name=="Horns" && edits.Redo(model) &&
                  edits.Undo(model),"Reorder, undo and redo overlapping layers");
            check(edits.Stack(model,horns+1,StackAction::Rename,"Backup") &&
                  edits.Stack(model,horns+1,StackAction::Activate)==false &&
                  edits.Stack(model,horns,StackAction::Activate) &&
                  core.SaveProjectJson(model,target) && core.LoadProjectJson(target,loaded) &&
                  loaded.sculptIndex()==horns && loaded.layers[horns+1].name=="Backup" &&
                  BuildLodPreview(loaded,LodTier(0)).cells.at(unpainted).material_id!=original &&
                  model.selection==loaded.selection && loaded.layers.back().bricks==model.layers.back().bricks,
                  "Reopen active sculpt, priority, mask and paint");
            check(edits.Stack(model,horns,StackAction::Delete) && !model.layers.back().bricks.empty() &&
                  edits.Undo(model),"Delete preserves paint with another support");
            auto full=model;
            full.integrity.total_shell_voxels=kHeroBudget;
            check(!edits.Stack(full,horns,StackAction::Duplicate) && full.layers.size()==model.layers.size(),
                  "Atomic layer budget");
            CommandHistory draft;
            auto guard=piece;
            check(draft.Stack(guard,0,StackAction::Create) && !draft.Stack(guard,0,StackAction::Delete) &&
                  draft.Stack(guard,1,StackAction::Delete) && guard.bodyCells()==2,"Keep last populated Craft layer");
            draft={};
            check(draft.Stack(piece,0,StackAction::Duplicate,"Spare") &&
                  draft.EditLayer(piece,1,LayerAction::Visibility) && draft.SelectLayer(piece,0) &&
                  core.SaveProjectJson(piece,target) && core.LoadProjectJson(target,loaded),"Layered piece JSON");
            auto outfit=hero;
            check(core.AttachChest(outfit,loaded) && outfit.equipmentStorage()==4 && outfit.equipmentCells()==2 &&
                  core.SaveProjectJson(outfit,target) && core.LoadProjectJson(target,loaded),"Worn layered source");
            auto reopened=core.EditEquipped(loaded,Slot::Head);
            check(reopened.selection==piece.selection && reopened.sculptIndex()==1 &&
                  !reopened.layers[1].visible && reopened.layers[1].name=="Spare" &&
                  reopened.layers.back().bricks==piece.layers.back().bricks &&
                  core.MoveChest(reopened,1) && reopened.selection.contains({0,317,1}),"Edit and move layered gear");
            fs::remove(target);
            std::cout<<"Horns, selection, overlap, extraction and layered outfit passed.\n";
        }
        {
            auto kit=hero;
            CommandHistory changes;
            bool ok=changes.Equip(core,kit,Slot::Head,1,true);
            auto rig=core.ValidateRig(kit);
            std::cout<<"Meridian "<<rig.total_shell_voxels<<" cells, "<<rig.orphan_voxel_count<<" orphans "<<core.LastError()<<"\n";
            check(ok && rig.IsRigValid() && rig.total_shell_voxels<=kHeroBudget,"Hero kit rig");
            for (auto& l:kit.layers) if (l.kind==VoxelLayerKind::ModularOutfit)
                for (auto& b:l.bricks) for (auto v:b.voxels)
                    if (v.material_id) {
                        auto def=std::ranges::find_if(kSlots,[&](auto& s){return l.name==std::string("Studio ")+s.label;});
                        check(def!=kSlots.end() && (l.name=="Studio Legs" ? v.bone_id==16 || v.bone_id==20 :
                              v.bone_id==def->bone || (l.name=="Studio Arms" && v.bone_id==12)),"Rigid kit");
                    }
            for (int i=0;i<int(Slot::Count);++i) {
                auto single=hero;
                check(core.Equipped(kit,Slot(i))==1 && core.Equip(single,Slot(i),1),"Hero catalog");
                auto report=core.ValidateRig(single);
                std::cout<<kSlots[i].label<<" "<<report.total_shell_voxels<<" cells, "<<report.orphan_voxel_count<<" orphans\n";
                check(report.IsRigValid() && core.Equip(single,Slot(i),0) &&
                      single.attached_modular_parts.empty(),"Independent Hero slot");
            }
            auto nearLimit=hero;
            VoxelLayer filled{"Reserved equipment",VoxelLayerKind::ModularOutfit};
            int remaining=kEquipmentBudget-int(kit.equipmentCells())+1;
            while (remaining>0) {
                SparseBrick8x8x8 b;
                b.occupied_count=uint16_t(std::min(remaining,512));
                filled.bricks.push_back(b);
                nearLimit.integrity.total_shell_voxels+=b.occupied_count;
                remaining-=b.occupied_count;
            }
            nearLimit.layers.push_back(std::move(filled));
            CommandHistory rejected;
            check(!rejected.Equip(core,nearLimit,Slot::Head,1,true) && !rejected.UndoCount() &&
                  nearLimit.layers.size()==hero.layers.size()+1 && nearLimit.attached_modular_parts.empty() &&
                  nearLimit.material_lut==hero.material_lut,"Reject over-budget set atomically");
            auto trim=std::ranges::find(kit.material_lut,"meridian_trim",&VoxelMaterialDef::key);
            check(trim!=kit.material_lut.end(),"Trim palette");
            auto saved=*trim;
            auto& paint=kit.layers.at(5);
            paint.bricks.push_back(kit.layers.front().bricks.front());
            for (auto& v:paint.bricks.back().voxels) if (v.material_id) v.material_id=saved.id;
            auto before=paint.bricks;
            check(changes.SetHeroFinish(kit,HeroFinish::Coral) && kit.layers.at(5).bricks==before &&
                  std::ranges::find(kit.material_lut,saved.id,&VoxelMaterialDef::id)->albedo_rgb==saved.albedo_rgb &&
                  changes.Undo(kit) && changes.Redo(kit),"Trim leaves sampled paint alone");
        }
        check(!core.ExportLayerJson(hero,0,0,target) &&
              !core.ExportPair(hero,(temp/"missing"/"hero.wolchar").string()) &&
              !fs::exists(target) && !fs::exists(temp/"hero.wolchar"),"Hero rejects Classic parts and missing directories");
        CommandHistory edits;
        check(edits.AddHeroSample(hero) && edits.Dirty(),"Hero sample");
        auto edited=BuildLodPreview(hero,LodTier::Lod0_2_5cm).cells;
        check(edited.size()>shell.size() && edited.size()<=kHeroBudget && core.ValidateRig(hero).IsRigValid(),
              "Raised Hero detail");
        check(edits.Undo(hero) && BuildLodPreview(hero,LodTier::Lod0_2_5cm).cells==shell &&
              edits.Redo(hero),"Hero undo/redo");
        check(core.SaveProjectJson(hero,target),"Save edited Hero");
        StudioProject reopened;
        check(core.LoadProjectJson(target,reopened) && reopened.grid==GridProfile::Hero &&
              reopened.integrity.grid==GridProfile::Hero && reopened.voxelMeters()==kHeroVoxelMeters &&
              reopened.material_lut==hero.material_lut && reopened.sockets.size()==hero.sockets.size() &&
              reopened.layers.at(4).bricks==hero.layers.at(4).bricks &&
              reopened.layers.at(5).bricks==hero.layers.at(5).bricks &&
              BuildLodPreview(reopened,LodTier::Lod0_2_5cm).cells==edited,"Hero JSON round trip");
        {
            auto kit=hero;
            CommandHistory changes;
            check(changes.Equip(core,kit,Slot::Chest,1) && core.ValidateRig(kit).IsRigValid() &&
                  changes.Equip(core,kit,Slot::Head,1,true) && changes.SetHeroFinish(kit,HeroFinish::Coral) &&
                  changes.SetHeroFinish(kit,HeroFinish::Violet) && changes.SetHeroFinish(kit,HeroFinish::Ember) &&
                  core.ValidateRig(kit).IsRigValid(),
                  "Equip over raised and painted crest");
            std::cout<<"Meridian over painted crest "<<kit.integrity.total_shell_voxels<<" cells.\n";
            StudioProject loaded;
            check(core.SaveProjectJson(kit,target) && core.LoadProjectJson(target,loaded) &&
                  loaded.material_lut==kit.material_lut && loaded.attached_modular_parts==kit.attached_modular_parts &&
                  BuildLodPreview(loaded,LodTier::Lod0_2_5cm).cells==BuildLodPreview(kit,LodTier::Lod0_2_5cm).cells,
                  "Reopen trimmed armor");
            CommandHistory remove;
            for (int i=0;i<int(Slot::Count);++i) {
                auto slot=Slot(i);
                auto other=slot==Slot::Chest ? Slot::Head : Slot::Chest;
                check(remove.Equip(core,loaded,slot,0) && core.Equipped(loaded,other)==1 &&
                      core.Equipped(loaded,slot)==0 && core.ValidateRig(loaded).IsRigValid() &&
                      remove.Undo(loaded) && remove.Redo(loaded) && remove.Undo(loaded),"Independent removal");
            }
            check(remove.Equip(core,loaded,Slot::Head,0,true) &&
                  BuildLodPreview(loaded,LodTier::Lod0_2_5cm).cells==edited &&
                  loaded.layers.at(4).bricks==hero.layers.at(4).bricks &&
                  loaded.layers.at(5).bricks==hero.layers.at(5).bricks,"Reveal intact sculpt and paint");
        }
        {
            auto hero=core.CreateHeroProject();
            auto arms=core.CreatePiece(hero,Slot::Arms,2,0,true);
            auto chest=core.CreateChest(hero,2,0,true);
            auto volume=core.PieceVolume(Slot::Chest);
            check(volume.contains({-72,154,-80}) && volume.contains({71,270,80}) &&
                  !volume.contains({72,270,80}) && !volume.contains({-72,153,-80}) &&
                  !volume.contains({0,200,81}) && !core.PieceVolume(Slot::Arms,1).contains({-1,200,0}) &&
                  !core.PieceVolume(Slot::Legs,-1).contains({0,200,0}),"Slot and paired limits");
            for (int y=153;y<=271;++y) for (uint8_t bone=0;bone<24;++bone) {
                bool segment=bone==(y<172 ? 1 : y<195 ? 2 : y<215 ? 3 : 4);
                bool legacy=bone==4 && y>=165;
                check(core.PieceCell(Slot::Chest,{0,y,0},bone)==(y>=154 && y<=270 && (segment || legacy)),
                      "Chest allows torso segments and legacy plates only");
            }
            auto seed=BuildLodPreview(chest,LodTier::Lod0_2_5cm).cells.begin()->first;
            CommandHistory edits;
            while (seed.z<79) {
                auto next=seed;
                ++next.z;
                check(edits.Apply(chest,{seed,next},SculptTool::AddBrush),"Extend to chest limit");
                seed=next;
            }
            StrokeFeedback feedback;
            CellHit edge{seed,{seed.x,seed.y,80}};
            SculptBrushState cube{SculptTool::AddBrush,3,BrushShape::Cube,false};
            auto accepted=edits.PreviewStroke(chest,{&edge,1},cube,{},&feedback);
            auto count=chest.bodyCells();
            check(accepted.size()==9 && feedback.rejected.size()==18 && feedback.reason.starts_with("Outside") &&
                  std::ranges::none_of(feedback.rejected,[&](Vec3i p){return volume.contains(p);}) &&
                  chest.bodyCells()==count && edits.Apply(chest,edge,cube) && chest.bodyCells()==count+9 &&
                  edits.Undo(chest) && chest.bodyCells()==count,"Partial stamp preview matches commit and undo");
            check(core.AttachChest(hero,arms),"Wear paired seeds");
            StudioProject preview;
            EquipmentFit fit;
            int clips=0;
            auto inspect=[&](bool guides,bool only=false) {
                check(core.FitChest(hero,arms,preview,guides,clips,&fit,only) && !clips,"Inspect paired seeds");
                auto cells=BuildLodPreview(preview,LodTier::Lod0_2_5cm).cells;
                std::set<Vec3i> picks;
                for (auto& [pos,v]:cells) if (EquipmentFit::pickable(preview,v.material_id)) picks.insert(pos);
                check(picks.size()==2,"Only draft cells are pickable");
                for (auto& [pos,v]:BuildLodPreview(arms,LodTier::Lod0_2_5cm).cells)
                    check(picks.contains(pos),"Both sides remain pickable");
                return cells;
            };
            check(inspect(true).size()>2 && !fit.shared && inspect(false).size()==2,
                  "Replacement excludes itself even with both shoulders visible");
            check(EquipmentFit::pickable(hero,33) && EquipmentFit::pickable(hero,35),"Normal palette IDs remain pickable");
            // Two independently socketed layers share both seed positions.
            for (auto slot:{Slot::Back,Slot::Offhand}) {
                auto other=core.CreatePiece(hero,slot,2,0,true);
                other.layers.front().bricks=arms.layers.front().bricks;
                for (auto& b:other.layers.front().bricks) for (auto& v:b.voxels)
                    if (v.material_id) v.bone_id=kSlots[size_t(slot)].bone;
                check(core.AttachChest(hero,other),"Intentional intersections allowed");
            }
            check(core.AttachChest(hero,core.CreatePiece(hero,Slot::Head)),"Add nonintersecting headwear");
            auto guided=inspect(true);
            check(std::ranges::any_of(guided,[](auto& cell){return cell.second.material_id==EquipmentFit::gearGuide;}),
                  "Visible gear cannot add brush targets");
            check(core.Equip(hero,Slot::Head,0),"Remove headwear");
            auto original=hero.layers.back().bricks;
            auto hits=inspect(true,true);
            check(hits.size()==2 && fit.shared==2 && fit.bySlot[size_t(Slot::Back)]==2 &&
                  fit.bySlot[size_t(Slot::Offhand)]==2 && !fit.bySlot[size_t(Slot::Arms)] &&
                  hits.begin()->second.material_id==EquipmentFit::overlap,"Count coordinates once across visible slots");
            check(inspect(false)==hits && hero.layers.back().bricks==original,"Isolating preserves report and source");
            hero.layers.back().visible=false;
            check(inspect(true).size()>2 && fit.shared==2 && !fit.bySlot[size_t(Slot::Offhand)],"Hidden neighbor excluded");
            auto& mask=hero.layers.emplace_back(VoxelLayer{"Mask",VoxelLayerKind::CustomSculpt});
            mask.cuts.insert(hits.begin()->first);
            inspect(true);
            check(fit.shared==1,"Higher sculpt mask hides one gear cell");
            hero.layers.pop_back();
            hero.layers[hero.layers.size()-2].visible=false;
            inspect(true);
            check(!fit.shared,"No visible neighbors");
        }
        {
            auto outfit=core.CreateHeroProject();
            auto body=outfit.bodyCells();
            CommandHistory history;
            StudioProject saved,preview;
            int clips=0;
            for (int i=0;i<int(Slot::Count);++i) {
                auto slot=Slot(i);
                auto draft=core.CreatePiece(outfit,slot,3,1);
                std::cout<<"Draft "<<kSlots[i].label<<" "<<draft.bodyCells()<<" cells\n";
                auto seed=core.CreatePiece(outfit,slot,2,0,true);
                auto pos=BuildLodPreview(seed,LodTier::Lod0_2_5cm).cells.begin()->first;
                CellHit hit{pos,{pos.x,pos.y,pos.z+1}};
                SculptBrushState brush{SculptTool::PaintColor,1,BrushShape::Cube,false};
                brush.active_material_id=2;
                CommandHistory edits;
                if (slot==Slot::Arms || slot==Slot::Legs) {
                    brush.equipmentSide=1;
                    check(!edits.Apply(seed,hit,brush),"Left edit excludes right");
                    brush.equipmentSide=-1;
                }
                check(edits.Apply(seed,hit,brush) && edits.Apply(seed,hit,SculptTool::AddBrush) &&
                      edits.Undo(seed) && edits.Redo(seed),"Paint and sculpt independent seed");
                if (slot==Slot::Arms || slot==Slot::Legs) {
                    brush.equipmentSide=0;
                    brush.symmetry_x=true;
                    brush.active_material_id=3;
                    check(edits.Apply(seed,hit,brush) && seed.layers.back().bricks.size()==2,"Mirror paired paint");
                }
                if (slot==Slot::Arms) {
                    auto paired=outfit;
                    auto unpainted=seed;
                    unpainted.layers.back().bricks.clear();
                    auto original=BuildLodPreview(unpainted,LodTier::Lod0_2_5cm).cells;
                    brush.symmetry_x=false;
                    brush.active_material_id=4;
                    check(edits.Apply(seed,hit,brush),"Independent right arm paint");
                    auto base=BuildLodPreview(seed,LodTier::Lod0_2_5cm).cells;
                    CommandHistory wear;
                    check(wear.WearChest(core,paired,seed) && wear.Undo(paired) && wear.Redo(paired) &&
                          core.SaveProjectJson(paired,target) && core.LoadProjectJson(target,saved),"Paired paint through equip and reload");
                    auto opened=core.EditEquipped(saved,slot);
                    check(opened.layers.back().bricks.size()==2 &&
                          BuildLodPreview(opened,LodTier::Lod0_2_5cm).cells==base,"Restore asymmetric finishes");
                    auto beforeRefit=opened;
                    CommandHistory restore;
                    restore.ReplaceDraft(opened,core.CreatePiece(saved,slot,4,2));
                    check(restore.Undo(opened) && opened.clearance==seed.clearance &&
                          opened.layers.back().bricks==beforeRefit.layers.back().bricks &&
                          opened.layers.front().bricks==beforeRefit.layers.front().bricks,"Undo paired refit");
                    brush.active_tool=SculptTool::Erase;
                    check(restore.Apply(opened,hit,brush) && restore.Undo(opened) &&
                          BuildLodPreview(opened,LodTier::Lod0_2_5cm).cells==base && restore.Redo(opened),"Undo paint erasure");
                    auto one=BuildLodPreview(opened,LodTier::Lod0_2_5cm).cells;
                    base[pos]=original.at(pos);
                    check(one==base,"Erase only one side, exposing original sculpt");
                    brush.symmetry_x=true;
                    check(restore.Apply(opened,hit,brush) &&
                          BuildLodPreview(opened,LodTier::Lod0_2_5cm).cells==original,"Erase both painted sides");
                    auto old=nlohmann::json::parse(std::ifstream(target));
                    check(old["schema_version"]=="0.8.3","Editable outfit version");
                    // A material used once on the surface can also be hidden under paint.
                    auto unique=paired;
                    auto& arm=*std::ranges::find_if(unique.layers,[](auto& l){return !l.piecePaint.empty();});
                    arm.piecePaint.at(pos).baseMaterial=arm.palette[3];
                    auto paletteSize=arm.palette.size();
                    check(core.MaterialAt(unique,pos,true)>=0 && arm.palette.size()==paletteSize+1 &&
                          arm.piecePaint.at(pos).baseMaterial==arm.palette[3],"Isolation preserves hidden sculpt material");
                    auto full=seed;
                    while (full.material_lut.size()<32) {
                        auto extra=full.material_lut.front();
                        extra.id=uint8_t(full.material_lut.size()+1);
                        full.material_lut.push_back(extra);
                    }
                    auto capped=outfit;
                    check(core.AttachChest(capped,full),"Equip full palette");
                    auto& cappedArm=*std::ranges::find_if(capped.layers,[](auto& l){return !l.piecePaint.empty();});
                    cappedArm.piecePaint.at(pos).baseMaterial=cappedArm.palette[3];
                    auto size=capped.material_lut.size();
                    check(core.MaterialAt(capped,pos,true)<0 && capped.material_lut.size()==size &&
                          cappedArm.palette.size()==32,"Reject 33rd worn material atomically");
                    auto corrupt=paired;
                    auto worn=std::ranges::find_if(corrupt.layers,[](auto& l){return !l.piecePaint.empty();});
                    worn->piecePaint.begin()->second.baseMaterial=0;
                    check(!core.SaveProjectJson(corrupt,target) && core.LoadProjectJson(target,saved) &&
                          core.EditEquipped(saved,slot).layers.back().bricks==beforeRefit.layers.back().bricks,
                          "Invalid underlying palette reference preserves good save");
                    old["schema_version"]="0.8.0";
                    std::ofstream(target)<<old;
                    check(!core.LoadProjectJson(target,saved),"Legacy version rejects extended cells");
                    for (auto& l:old["layers"]) for (auto& b:l["bricks"]) for (auto& c:b["cells"])
                        if (c.size()==9) c.erase(c.begin()+5,c.end());
                    std::ofstream(target)<<old;
                    check(core.LoadProjectJson(target,saved),"Legacy composed outfit");
                    opened=core.EditEquipped(saved,slot);
                    check(opened.layers.back().bricks.empty() && BuildLodPreview(opened,LodTier::Lod0_2_5cm).cells==
                          BuildLodPreview(seed,LodTier::Lod0_2_5cm).cells,"Legacy finish becomes sculpt");
                    auto arms=draft;
                    std::reverse(arms.sockets.begin(),arms.sockets.end());
                    check(core.PieceSlot(arms)==slot && core.ValidateRig(arms).IsRigValid(),"Unordered shoulders");
                    arms.sockets.front().parent_bone_id=8;
                    check(!core.ValidateRig(arms).IsRigValid(),"Reject wrong right shoulder binding");
                    arms.sockets.erase(arms.sockets.begin());
                    check(!core.ValidateRig(arms).IsRigValid(),"Reject missing right shoulder");
                    auto shifted=outfit;
                    auto right=std::ranges::find(shifted.sockets,"socket_shoulder_r",&NamedSocket::socket_id);
                    right->local_voxel_offset.z+=4;
                    auto shiftedSeed=seed;
                    check(core.MoveChest(shiftedSeed,0,&shifted) && core.AttachChest(shifted,seed),"Attach asymmetric paint to shifted sockets");
                    auto moved=core.EditEquipped(shifted,slot);
                    check(moved.layers[1].bricks==shiftedSeed.layers[1].bricks &&
                          BuildLodPreview(moved,LodTier::Lod0_2_5cm).cells==
                          BuildLodPreview(shiftedSeed,LodTier::Lod0_2_5cm).cells,"Right paint tracks its socket");
                    auto aligned=draft;
                    check(core.MoveChest(aligned,0,&shifted) &&
                          aligned.layers[0].bricks==core.CreatePiece(shifted,slot,3,1).layers[0].bricks,
                          "Only the right shoulder follows its shifted socket");
                }
                auto catalog=outfit;
                check(core.Equip(catalog,slot,1) && core.PieceSlot(core.EditEquipped(catalog,slot))==slot,
                      "Edit existing Meridian layer");
                draft.material_lut[0].albedo_rgb[0]=.1f*i;
                check(core.FitChest(outfit,draft,preview,false,clips) && !clips &&
                      core.SaveProjectJson(draft,target) && core.LoadProjectJson(target,saved) &&
                      core.PieceSlot(saved)==slot && core.Equipped(outfit,slot)==0,"Independent piece file");
                check(history.WearChest(core,outfit,saved) && core.Equipped(outfit,slot)==1 &&
                      outfit.bodyCells()==body,"Attach one draft");
            }
            auto chest=core.EditEquipped(outfit,Slot::Chest);
            EquipmentFit fit;
            check(core.FitChest(outfit,chest,preview,true,clips,&fit) && !clips &&
                  fit.bySlot[size_t(Slot::Arms)]>0 && fit.bySlot[size_t(Slot::Back)]>0 &&
                  !fit.bySlot[size_t(Slot::Chest)],"Fitted chest intersects guards and back without self-conflicts");
            check(core.SaveProjectJson(outfit,target) && core.LoadProjectJson(target,saved) &&
                  saved.equipmentCells()==outfit.equipmentCells() && saved.material_lut==outfit.material_lut &&
                  BuildLodPreview(saved,LodTier::Lod0_2_5cm).cells==BuildLodPreview(outfit,LodTier::Lod0_2_5cm).cells,
                  "Full outfit round trip");
            EquipmentFit reopenedFit;
            auto reopenedChest=core.EditEquipped(saved,Slot::Chest);
            check(core.FitChest(saved,reopenedChest,preview,true,clips,&reopenedFit) && !clips &&
                  reopenedFit.shared==fit.shared && reopenedFit.bySlot==fit.bySlot,
                  "Reopened outfit preserves unique overlap and per-slot counts");
            auto report=core.ValidateRig(saved);
            std::cout<<report.bridge_zone<<" "<<report.joint_bridge_count<<" bridges. Outfit rig "<<report.valid_joints<<" joints, "<<report.orphan_voxel_count<<" orphan cells\n";
            check(report.IsRigValid(),"Assembled rigid equipment");
            for (int i=0;i<int(Slot::Count);++i) {
                auto slot=Slot(i);
                auto draft=core.EditEquipped(saved,slot);
                check(draft.clearance==3 && draft.widthAdjustment==1 && draft.material_lut[0].albedo_rgb[0]==.1f*i,
                      "Restore local palette and dimensions");
                auto before=saved.equipmentCells();
                draft.material_lut[0].albedo_rgb[0]=.98f;
                CommandHistory change;
                check(change.WearChest(core,saved,draft) && saved.equipmentCells()==before &&
                      std::ranges::equal(saved.layers,outfit.layers,{},&VoxelLayer::name,&VoxelLayer::name) &&
                      change.Equip(core,saved,slot,0) && saved.equipmentCells()+draft.bodyCells()==before &&
                      change.Undo(saved) && change.Undo(saved) && saved.material_lut==outfit.material_lut,
                      "Replace, remove and undo one slot");
            }
        }
        {
            auto fresh=core.CreateHeroProject();
            auto plain=core.CreateChest(fresh,2,0);
            {
                auto large=plain;
                auto& bricks=large.layers.front().bricks;
                bricks.clear();
                static_assert(kEquipmentBudget==300000 && kHeroBudget==125000);
                for (int n=0; n<300000; n+=512) {
                    auto& b=bricks.emplace_back();
                    int k=n/512;
                    b.brick_coord={k%12-6,21+k/12%10,5+k/120};
                    b.occupied_count=uint16_t(std::min(512,300000-n));
                    for (int j=0;j<b.occupied_count;++j) b.voxels[j]={1,0,4};
                }
                large.integrity.total_shell_voxels=300000;
                StudioProject restored;
                check(core.SaveProjectJson(large,target) && core.LoadProjectJson(target,restored) &&
                      restored.bodyCells()==300000 && restored.shellBudget()==300000,"300k equipment save");
                auto oversized=plain;
                oversized.material_lut.front().display_name.assign(64*1024*1024,'X');
                check(!core.SaveProjectJson(oversized,target) && core.LastError().find("64 MiB")!=std::string::npos &&
                      core.LoadProjectJson(target,restored) && restored.bodyCells()==300000,"Oversize save preserves previous file");
                oversized={};
                auto pieceReport=core.ValidateRig(restored);
                check(pieceReport.equipment_voxels==300000 && pieceReport.IsRigValid(),"Standalone equipment rig");
                auto combined=fresh;
                check(core.Equip(combined,Slot::Head,1) && !core.AttachChest(combined,restored) &&
                      core.Equipped(combined,Slot::Head)==1 && core.Equipped(combined,Slot::Chest)==0 &&
                      core.Equip(combined,Slot::Head,0),"Reject combined overflow without replacing existing gear");
                restored.layers.back().bricks=restored.layers.front().bricks;
                for (auto& b:restored.layers.back().bricks) for (auto& v:b.voxels) if (v.material_id) v.material_id=4;
                restored.selection.insert({-48,168,40});
                check(core.AttachChest(combined,restored),"Attach 300k painted cells with editable source");
                auto start=std::chrono::steady_clock::now();
                check(core.SaveProjectJson(combined,target),"Save maximum painted outfit");
                std::cout<<"Painted 300k save "<<fs::file_size(target)<<" bytes in "
                         <<std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<<" s\n";
                std::ifstream compact(target);
                std::string firstLine;
                std::getline(compact,firstLine);
                compact.close();
                check(firstLine.size()+1==fs::file_size(target),"Large painted outfit uses compact JSON");
                check(fs::file_size(target)<=64*1024*1024 &&
                      core.LoadProjectJson(target,restored) && restored.equipmentCells()==300000 &&
                      restored.bodyCells()==fresh.bodyCells(),"300k equipped on Hero");
                auto painted=core.EditEquipped(restored,Slot::Chest);
                std::ranges::sort(painted.layers.front().bricks,{},&SparseBrick8x8x8::brick_coord);
                auto expected=bricks;
                std::ranges::sort(expected,{},&SparseBrick8x8x8::brick_coord);
                check(painted.selection.contains({-48,168,40}) && painted.layers.front().bricks==expected &&
                      painted.layers.back().bricks.size()==bricks.size(),"Maximum painted outfit editable");
                auto fullReport=core.ValidateRig(restored);
                check(fullReport.equipment_voxels==300000 && fullReport.IsRigValid(),"Combined equipment rig");
                auto fullPair=temp/"maximum.wolchar";
                StudioProject maximum;
                check(core.ExportPair(restored,fullPair.string()) && core.LoadRuntime(fullPair.string(),maximum) &&
                      maximum.equipmentCells()==300000 && maximum.bodyCells()==fresh.bodyCells(),"Maximum painted Hero pair");
                for (int i=0;i<4;++i)
                    check(maximum.runtimePreview && BuildLodPreview(maximum,LodTier(i)).cells==
                          BuildLodPreview(restored,LodTier(i)).cells,"Maximum painted LOD");
                std::ifstream stream(fullPair,std::ios::binary);
                std::string allGear((std::istreambuf_iterator<char>(stream)),{});
                stream.close();
                allGear=changeLevel(std::move(allGear),maximum,0,[](auto& raw){ markOwnership(raw,true); });
                std::ofstream(fullPair,std::ios::binary).write(allGear.data(),allGear.size());
                check(!core.LoadRuntime(fullPair.string(),maximum) &&
                      core.LastError().find("300,000")!=std::string::npos,"Explicit equipment budget rejection");
                fs::remove(fullPair);
                fs::remove(temp/"maximum.json");
                auto snapshot=nlohmann::json::parse(std::ifstream(target));
                snapshot["rig_integrity"]={{"total_shell_voxels",fullReport.total_shell_voxels}};
                std::ofstream(target)<<snapshot;
                check(core.LoadProjectJson(target,restored),"Combined rig snapshot");
                snapshot["equipment_budget_max"]=125000;
                snapshot.erase("rig_integrity");
                std::ofstream(target)<<snapshot;
                check(!core.LoadProjectJson(target,restored),"Reject overfilled legacy equipment");
                auto& last=bricks.back();
                last.voxels[last.occupied_count++]={1,0,4};
                ++large.integrity.total_shell_voxels;
                check(!core.SaveProjectJson(large,target),"Reject 300001 equipment cells");
                check(core.SaveProjectJson(plain,target),"Save legacy fixture");
                auto legacy=nlohmann::json::parse(std::ifstream(target));
                legacy["equipment_budget_max"]=125000;
                std::ofstream(target)<<legacy;
                check(core.LoadProjectJson(target,restored) && restored.layers[0].bricks==plain.layers[0].bricks,
                      "Read early 125k equipment");
            }
            check(plain.layers.front().bricks!=core.CreateChest(hero,2,0).layers.front().bricks,"Fit follows sculpt");
            for (auto* base:{&fresh,&hero}) {
                auto body=*base;
                auto piece=core.CreateChest(body,2,0);
                StudioProject preview,loaded;
                int clips=-1;
                check(core.FitChest(body,piece,preview,true,clips),"Chest fit preview");
                std::cout<<"Chest cells "<<piece.bodyCells()<<" clips "<<clips<<"\n";
                check(!clips && core.SaveProjectJson(piece,target) && core.LoadProjectJson(target,loaded) && loaded.isPiece(),"Piece file");
                CommandHistory equip;
                check(equip.WearChest(core,body,loaded),"Wear chest");
                auto r=core.ValidateRig(body);
                std::cout<<"Equipped "<<r.total_shell_voxels<<" orphans "<<r.orphan_voxel_count<<"\n";
                check(r.IsRigValid() && r.total_shell_voxels>kHeroBudget && body.bodyCells()==base->bodyCells(),"Separate budgets");
                check(core.SaveProjectJson(body,target) && core.LoadProjectJson(target,loaded) &&
                      loaded.equipmentCells()==body.equipmentCells(),"Combined save");
                auto reuse=fresh;
                check(core.AttachChest(reuse,piece) && core.Equip(reuse,Slot::Chest,0) &&
                      reuse.material_lut==fresh.material_lut,"Reuse on another Hero and release piece palette");
                auto anchor=std::ranges::find(reuse.sockets,"socket_chest",&NamedSocket::socket_id);
                ++anchor->local_voxel_offset.z;
                auto rebased=piece;
                check(core.MoveChest(rebased,0,&reuse) && rebased.sockets.front().local_voxel_offset==anchor->local_voxel_offset &&
                      core.FitChest(reuse,rebased,preview,true,clips),"Align reused piece to shifted chest socket");
                check(!clips && core.AttachChest(reuse,rebased),"Clearance tolerates a one-cell depth shift");
                check(core.MoveChest(rebased,-1) && rebased.layers[0].bricks==piece.layers[0].bricks &&
                      core.AttachChest(reuse,rebased),"Compensate for socket offset before attaching");
                auto shifted=piece;
                auto resized=core.CreateChest(body,3,-2);
                check(resized.layers.front().bricks!=piece.layers.front().bricks &&
                      core.FitChest(body,resized,preview,true,clips) && !clips,"Adjustable dimensions");
                check(core.MoveChest(shifted,6) && core.FitChest(body,shifted,preview,false,clips) && clips>0 &&
                      !equip.WearChest(core,body,shifted) && equip.UndoCount()==1,"Reject clipped fit atomically");
                auto blank=core.CreateChest(body,2,0,true);
                auto seed=BuildLodPreview(blank,LodTier::Lod0_2_5cm).cells.begin()->first;
                CellHit seedHit{seed,{seed.x,seed.y,seed.z+1}};
                CommandHistory draft;
                SculptBrushState paint{SculptTool::PaintColor,1,BrushShape::Cube,true};
                paint.active_material_id=2;
                check(draft.Apply(blank,seedHit,paint) &&
                      draft.Apply(blank,seedHit,{SculptTool::AddBrush,1,BrushShape::Cube,true}) &&
                      blank.bodyCells()==4 && draft.Undo(blank) && draft.Redo(blank) &&
                      draft.Apply(blank,seedHit,{SculptTool::SubtractChisel,1,BrushShape::Cube,true}) &&
                      blank.bodyCells()==2,"Isolated mirrored chest editing");
                check(draft.Undo(blank) && core.SaveProjectJson(blank,target) && core.LoadProjectJson(target,loaded) &&
                      loaded.layers[1].bricks==blank.layers[1].bricks && loaded.layers[0].bricks==blank.layers[0].bricks,
                      "Independent sculpt and paint round trip");
                check(equip.Undo(body) && !body.equipmentCells() && equip.Redo(body) &&
                      equip.Equip(core,body,Slot::Chest,0) && !body.equipmentCells(),"Remove and reuse");
            }
        }
        auto invalid=nlohmann::json::parse(std::ifstream(target));
        invalid["meters_per_voxel"]=.025;
        std::ofstream(target)<<invalid;
        check(!core.LoadProjectJson(target,reopened) && reopened.grid==GridProfile::Hero,"Reject mixed scales");
        fs::remove(target);
        auto tip=std::ranges::max_element(edited,{},[](const auto& cell){return cell.first.y;})->first;
        CellHit hit{tip,{tip.x,tip.y+1,tip.z}};
        SculptBrushState hover{SculptTool::AddBrush,1,BrushShape::Cube,false};
        check(CommandHistory::Preview(reopened,hit,hover)==std::vector<Vec3i>{hit.adjacent},
              "Hero add highlights the adjacent cell");
        hover.active_tool=SculptTool::PaintColor;
        hover.active_material_id=6;
        check(CommandHistory::Preview(reopened,hit,hover)==std::vector<Vec3i>{tip},
              "Hero paint highlights the surface cell");
        reopened.integrity.total_shell_voxels=kHeroBudget-1;
        CommandHistory boundary;
        check(boundary.Apply(reopened,hit,SculptTool::AddBrush) &&
              !boundary.Apply(reopened,{hit.adjacent,{tip.x,tip.y+2,tip.z}},SculptTool::AddBrush) &&
              boundary.UndoCount()==1,"Hero final cell and rejected overflow");
        check(p.grid==GridProfile::Classic && p.height_voxels==70 && p.voxelMeters()==.025f &&
              p.shellBudget()==20000,"Classic defaults");
        std::cout<<"Edited Hero JSON, history, rig, budget and export guards passed at "<<edited.size()<<" cells.\n";
    }
    auto json = (temp/"test.json").string(), vox = (temp/"test.vox").string();
    StudioProject loaded;
    {
        check(core.SaveProjectJson(p,json),core.LastError());
        auto old=json+".tmp",stage=json+".save-0.tmp";
        fs::create_directory(stage);
        auto recovery=fs::path(stage)/"project.json";
        std::ofstream(old)<<"legacy";
        std::ofstream(recovery)<<"interrupted";
        auto changed=p;
        changed.asset_name="Recovered";
        check(core.SaveProjectJson(changed,json) && core.LoadProjectJson(json,loaded) &&
              loaded.asset_name=="Recovered","save past interrupted files");
        std::string a,b;
        std::ifstream(old)>>a;
        std::ifstream(recovery)>>b;
        check(a=="legacy" && b=="interrupted" && !fs::exists(json+".save-1.tmp"),"preserve recovery data");
        fs::remove(old);
        fs::remove(recovery);
        fs::remove(stage);
        changed.material_lut.clear();
        check(!core.SaveProjectJson(changed,json) && core.LoadProjectJson(json,loaded) &&
              loaded.asset_name=="Recovered","failed save preserves prior file");
        using Json=nlohmann::json;
        auto doc=Json::parse(std::ifstream(json));
        auto reject=[&](Json bad) {
            std::ofstream(json)<<bad;
            check(!core.LoadProjectJson(json,loaded) && loaded.asset_name=="Recovered","invalid inline data");
        };
        auto bad=doc;
        bad["materials"][0]["albedo"].push_back(0);
        reject(bad);
        bad=doc;
        bad["sockets"][0]["offset"][0]=1.5;
        reject(bad);
        bad=doc;
        bad["layers"][0]["bricks"][0]["cells"][0].push_back(0);
        reject(bad);
        bad=doc;
        bad["rig_integrity"]={{"valid_joints",25}};
        reject(bad);
        doc["rig_integrity"]={{"valid_joints",0}};
        std::ofstream(json)<<doc;
        check(core.LoadProjectJson(json,loaded) && core.ValidateRig(loaded).valid_joints==24,"advisory rig summary");
        std::cout<<"Interrupted saves and inline validation passed.\n";
    }
    {
        // Two rigid front segments meet at x=0. A parallel back sheet must stay clean.
        auto model=p;
        auto& base=model.layers.front().bricks;
        base.clear();
        model.integrity.total_shell_voxels=0;
        auto tile=[&](int x,int y) {
            auto& b=base.emplace_back();
            b.brick_coord={x,y,0};
            for (int i=0;i<64;++i) for (int z:{0,2}) {
                b.voxels[i+64*z]={1,128,uint8_t(x<0 ? 15 : 16)};
                ++b.occupied_count;
                ++model.integrity.total_shell_voxels;
            }
        };
        tile(-1,1);
        tile(0,1);
        auto ray=[](double x,double)->std::optional<CellHit>{
            int i=int(std::floor(x));
            return CellHit{{i,11,2},{i,11,3}};
        };
        auto seed=*ray(-7.5,0);
        BrushPath path(-7.5,0,seed);
        path.extend(7.5,0,.4,false,ray);
        path.extend(-7.5,0,.4,false,ray);
        check(!path.stopped && path.hits.size()==16,"fast seam drag and retrace");
        BrushPath line(-7.5,0,seed);
        line.extend(7.5,0,.4,true,ray);
        line.extend(-3.5,0,.4,true,ray);
        check(line.hits.size()==5,"line replaces previous endpoint");
        for (bool gap:{true,false}) {
            BrushPath broken(-7.5,0,seed);
            broken.extend(7.5,0,.4,false,[&](double x,double y){
                auto h=ray(x,y);
                if (x>=0) {
                    if (gap) h.reset();
                    else h->position.z=0;
                }
                return h;
            });
            check(broken.stopped && broken.hits.size()==8,"stop at gap or far surface");
        }
        CommandHistory history;
        SculptBrushState brush{SculptTool::PaintColor,5,BrushShape::Cube,false};
        brush.active_material_id=2;
        check(history.ApplyStroke(model,path.hits,brush) && history.UndoCount()==1,"one drag command");
        auto grid=BuildLodPreview(model,LodTier::Lod0_2_5cm).cells;
        for (int x=-8;x<8;++x) for (int y=9;y<=13;++y)
            check(grid.at({x,y,2}).material_id==2 && grid.at({x,y,0}).material_id==1 &&
                  grid.at({x,y,2}).bone_id==(x<0 ? 15 : 16),"wide paint preserves back and binding");
        check(history.Undo(model) && model.layers.back().bricks.empty() && history.Redo(model) &&
              core.SaveProjectJson(model,json) && core.LoadProjectJson(json,loaded) &&
              BuildLodPreview(loaded,LodTier::Lod0_2_5cm).cells==grid,"gesture undo redo reload");
        check(history.Undo(model) && history.Fill(model,seed,brush,[](CellHit h){return h.position.x!=-1;}),
              "bounded visible fill");
        grid=BuildLodPreview(model,LodTier::Lod0_2_5cm).cells;
        check(grid.at({-2,15,2}).material_id==2 && grid.at({0,11,2}).material_id==1 &&
              grid.at({-2,15,0}).material_id==1 && history.Undo(model),"fill stops at occlusion");
        check(history.Apply(model,seed,brush),"asymmetric paint before mirrored fill");
        brush.symmetry_x=true;
        check(!history.Fill(model,seed,brush) && history.Undo(model),"matching seed cannot fill opposite side");
        brush={SculptTool::AddBrush,1,BrushShape::Cube,false};
        model.integrity.total_shell_voxels=kMaxCharacterShellVoxels-15;
        StrokeFeedback denied;
        check(history.PreviewStroke(model,path.hits,brush,{},&denied).empty() &&
              denied.reason.starts_with("Cell limit") && denied.rejected.size()==16 &&
              std::ranges::all_of(path.hits,[&](CellHit hit){return denied.rejected.contains(hit.adjacent);}),
              "Budget blocks the full destination preview");
        check(!history.ApplyStroke(model,path.hits,brush) && model.layers[4].bricks.empty() &&
              history.RedoCount()==1,"aggregate overflow preserves redo");
        model.integrity.total_shell_voxels=256;
        check(history.ApplyStroke(model,path.hits,brush) && model.bodyCells()==272 && history.Undo(model),
              "one add per center");
        brush.active_tool=SculptTool::SubtractChisel;
        check(history.ApplyStroke(model,path.hits,brush) && model.layers[4].cuts.size()==16 &&
              history.Undo(model) && model.layers[4].cuts.empty(),"one mask gesture");
        brush={SculptTool::PaintColor,7,BrushShape::Cube,false};
        brush.active_material_id=2;
        for (int x=-1;x<8;++x) for (int y=1;y<=8;++y) if (x>0 || y>1) tile(x,y);
        auto limited=history.PreviewStroke(model,{&seed,1},brush,[](CellHit h){return h.position.x!=-7;});
        check(!limited.empty() && std::ranges::all_of(limited,[](Vec3i c){return c.x<=-8;}),
              "wide paint stops before a hidden column");
        check(history.PreviewFill(model,seed,brush,{},denied).empty() &&
              denied.rejected==std::set<Vec3i>{seed.position} && denied.reason.starts_with("Over 4096") &&
              !history.Fill(model,seed,brush) && model.layers.back().bricks.empty(),"oversize fill warns before commit");
        brush.active_material_id=255;
        check(history.PreviewStroke(model,{&seed,1},brush,{},&denied).empty() &&
              denied.reason.starts_with("Select an available"),"Missing paint material feedback");
        std::cout<<"Seam gestures, bounded fill, budget and reload passed.\n";
    }
    {
        auto shared=p;
        auto& bricks=shared.layers[0].bricks;
        bricks.clear();
        for (int i=0;i<2;++i) {
            auto& brick=bricks.emplace_back();
            brick.brick_coord={-1,1,0};
            brick.occupied_count=1;
            brick.voxels[6+i]={uint8_t(i+1),128,uint8_t(15+i)};
        }
        shared.integrity.total_shell_voxels=2;
        check(core.SaveProjectJson(shared,json) && core.LoadProjectJson(json,loaded),core.LastError());
        auto grid=BuildLodPreview(loaded,LodTier::Lod0_2_5cm).cells;
        check(grid.size()==2 && grid.at({-2,8,0}).bone_id==15 && grid.at({-1,8,0}).bone_id==16 &&
              core.MaterialAt(loaded,{-1,8,0},false)==1 && core.ValidateRig(loaded).visible_voxels==2,
              "shared brick coordinate preserves distinct bones");
        CommandHistory history;
        check(history.Apply(loaded,{{-1,8,0},{0,8,0}},SculptTool::SubtractChisel) &&
              core.MaterialAt(loaded,{-2,8,0},false)==0 && core.MaterialAt(loaded,{-1,8,0},false)<0 &&
              history.Undo(loaded) && BuildLodPreview(loaded,LodTier::Lod0_2_5cm).cells==grid,
              "edit second bone and undo");
        // Keep full rig coverage and add two deliberately floating samples
        // to a separate brick coordinate shared by both rigid bindings.
        auto full=p;
        for (auto brick:bricks) {
            brick.brick_coord={-10,1,0};
            for (auto& v:brick.voxels) if (v.material_id) v.flags|=4;
            full.layers.front().bricks.push_back(brick);
            ++full.integrity.total_shell_voxels;
        }
        auto package=temp/"shared.WOLCHAR";
        check(!core.ExportPair(full,(temp/".wolchar").string()),"extension without filename");
        check(core.ExportPair(full,package.string()) && core.LoadRuntime(package.string(),loaded),core.LastError());
        auto restored=BuildLodPreview(loaded,LodTier::Lod0_2_5cm).cells;
        check(restored.at({-74,8,0}).bone_id==15 && restored.at({-73,8,0}).bone_id==16,
              "runtime keeps both bones at one brick coordinate");
        fs::remove(package);
        fs::remove(temp/"shared.json");
        std::cout<<"Shared brick coordinate passed.\n";
    }
    {
        auto model=p;
        CommandHistory history;
        auto [pos,source]=*cells.begin();
        Vec3i next{pos.x-1,pos.y,pos.z};
        CellHit hit{pos,next};
        auto& sculpt=model.layers.at(4);
        sculpt.locked=true;
        check(!history.Apply(model,hit,SculptTool::AddBrush),"locked sculpt");
        sculpt.locked=false;
        check(history.Apply(model,hit,SculptTool::AddBrush),"add at negative X");
        auto added=sculpt.bricks.at(0).voxels[(next.x&7)+8*(next.y&7)+64*(next.z&7)];
        check(added.bone_id==source.bone_id && added.material_id==source.material_id,"inherit bone and material");
        check(!history.Apply(model,hit,SculptTool::AddBrush),"occupied cell");
        check(history.Undo(model) && sculpt.bricks.empty() && history.Redo(model),"add history");
        check(history.Apply(model,{next,pos},SculptTool::SubtractChisel) && sculpt.bricks.empty(),"remove addition");
        check(history.Undo(model) && history.Apply(model,hit,SculptTool::SubtractChisel) &&
              !history.Redo(model),"replace redo branch");
        check(history.Undo(model) && core.MaterialAt(model,pos,false)>=0 && history.Redo(model),"cut history");
        check(core.SaveProjectJson(model,json) && core.LoadProjectJson(json,loaded),core.LastError());
        check(loaded.layers[0].bricks==p.layers[0].bricks && core.MaterialAt(loaded,pos,false)<0 &&
              core.MaterialAt(loaded,next,false)>=0 && loaded.layers[4].bricks==sculpt.bricks,"sculpt reload");
        loaded.layers[4].visible=false;
        check(core.MaterialAt(loaded,pos,false)>=0 && core.MaterialAt(loaded,next,false)<0,"reveal original body");
        std::cout << "Sculpt edits, history, layer visibility and reload passed.\n";
    }
    {
        auto model=p;
        CommandHistory history;
        auto a=cells.begin()->first; // outermost -X face
        CellHit hit{a,{a.x-1,a.y,a.z}};
        SculptBrushState brush{SculptTool::AddBrush,3,BrushShape::Cube,true};
        auto preview=[&]{ return history.Preview(model,hit,brush); };
        check(preview().size()==54,"two full cubes");
        brush.shape=BrushShape::Cylinder;
        check(preview().size()==30,"face-aligned cylinders");
        brush.shape=BrushShape::Sphere;
        auto targets=preview();
        check(targets.size()==38,"mirrored spheres");
        auto originalCount=model.integrity.total_shell_voxels;
        model.integrity.total_shell_voxels=kMaxCharacterShellVoxels-37;
        check(preview().empty() && !history.Apply(model,hit,brush),"atomic brush budget");
        model.integrity.total_shell_voxels=originalCount;
        check(history.Apply(model,hit,brush),"apply spheres");
        for (auto pos:targets) {
            check(core.MaterialAt(model,pos,false)>=0,"preview matches stroke");
            check(std::ranges::find(targets,Vec3i{-pos.x-1,pos.y,pos.z})!=targets.end(),"mirror cell");
        }
        check(history.Undo(model) && model.layers[4].bricks.empty() && history.Redo(model),"one stroke history");
        brush.active_tool=SculptTool::SubtractChisel;
        CellHit tip{{a.x-3,a.y,a.z},{a.x-4,a.y,a.z}};
        check(history.Apply(model,tip,brush) && model.layers[4].bricks.empty(),"subtract both spheres");
        check(history.Undo(model) && model.integrity.total_shell_voxels==originalCount+38,"undo mirrored cut");
        check(history.Undo(model),"undo mirrored add");
        brush={SculptTool::AddBrush,2,BrushShape::Cube,false};
        check(preview().size()==8,"two-cell width");
        auto center=std::ranges::find_if(cells,[&](auto& entry) {
            auto pos=entry.first;
            return pos.x==0 && pos.y==69;
        });
        check(center!=cells.end(),"center of head");
        auto topCell=center->first;
        hit={topCell,{0,70,topCell.z}};
        brush={SculptTool::AddBrush,3,BrushShape::Cube,true};
        check(preview().size()==36 && history.Apply(model,hit,brush) &&
              model.integrity.total_shell_voxels==originalCount+36,"deduplicate center overlap");
        std::cout << "Brush shapes, symmetry, budget and grouped undo passed.\n";
    }
    {
        auto model=p;
        auto a=cells.begin()->first;
        Vec3i opposite{-a.x-1,a.y,a.z};
        CellHit hit{a,{a.x-1,a.y,a.z}};
        CommandHistory history;
        SculptBrushState brush{SculptTool::PaintColor,1,BrushShape::Cube,true};
        auto& paint=model.layers.at(5);
        auto base=core.MaterialAt(model,a,false);
        int next=(base+1)%3;
        brush.active_material_id=model.material_lut[next].id;
        paint.locked=true;
        check(!history.Apply(model,hit,brush),"paint layer lock");
        paint.locked=false;
        check(history.Apply(model,hit,brush) && !history.Apply(model,hit,brush),"paint once");
        check(core.MaterialAt(model,a,false)==next && core.MaterialAt(model,opposite,false)==next &&
              model.layers.front().bricks==p.layers.front().bricks,"mirrored paint preserves body");
        paint.visible=false;
        check(core.MaterialAt(model,a,false)==base,"hide paint");
        paint.visible=true;
        brush.active_material_id=model.material_lut[(next+1)%3].id;
        check(history.Preview(model,hit,brush).size()==2 && history.Apply(model,hit,brush) &&
              history.Undo(model) && core.MaterialAt(model,a,false)==next,"undo repaint");
        check(core.SaveProjectJson(model,json) && core.LoadProjectJson(json,loaded),core.LastError());
        check(core.MaterialAt(loaded,a,false)==next && loaded.integrity.total_shell_voxels==cells.size(),
              "paint reload without geometry cost");
        brush.active_tool=SculptTool::Erase;
        check(history.Apply(model,hit,brush) && paint.bricks.empty() && core.MaterialAt(model,a,false)==base &&
              history.Undo(model),"erase only paint");
        brush.active_tool=SculptTool::SubtractChisel;
        check(history.Apply(model,hit,brush) && paint.bricks.empty() && core.MaterialAt(model,a,false)<0 &&
              history.Undo(model) && core.MaterialAt(model,a,false)==next,"restore painted cut");
        std::cout << "Mirrored paint, erase, sampling, history and reload passed.\n";
    }
    {
        auto model=p;
        CommandHistory history;
        auto a=cells.begin()->first;
        auto face=[&](int n) { return CellHit{{a.x-n,a.y,a.z},{a.x-n-1,a.y,a.z}}; };
        SculptBrushState brush{SculptTool::AddBrush,3,BrushShape::Cube,true};
        check(history.Apply(model,face(0),brush),"build paired test blocks");
        auto before=model.integrity.total_shell_voxels;
        auto center=face(3).position;
        int original=core.MaterialAt(model,center,false);
        int color=(original+1)%3;
        SculptBrushState paint{SculptTool::PaintColor,1,BrushShape::Cube,true};
        paint.active_material_id=model.material_lut[color].id;
        check(history.Apply(model,face(3),paint),"paint block centers");
        brush.active_tool=SculptTool::Extrude;
        check(history.Preview(model,face(3),brush).size()==18 && history.Apply(model,face(3),brush) &&
              model.integrity.total_shell_voxels==before+18,"extrude one plane on both sides");
        auto tip=face(4).position;
        check(core.MaterialAt(model,tip,false)==color &&
              core.MaterialAt(model,{tip.x,tip.y+1,tip.z},false)==original,"per-face paint inheritance");
        check(!history.Apply(model,face(3),brush),"blocked extrusion");
        brush.active_tool=SculptTool::SmoothErode;
        check(history.Preview(model,face(4),brush).size()==8 && history.Apply(model,face(4),brush) &&
              model.integrity.total_shell_voxels==before+10,"trim only four corners per side");
        check(core.MaterialAt(model,tip,false)==color && core.MaterialAt(model,{tip.x,tip.y+1,tip.z+1},false)<0,
              "preserve center and remove corners");
        check(history.Undo(model) && model.integrity.total_shell_voxels==before+18 && history.Redo(model),
              "group mirrored erosion");
        check(core.SaveProjectJson(model,json) && core.LoadProjectJson(json,loaded) &&
              loaded.layers[4].bricks==model.layers[4].bricks,"extrusion and erosion reload");
        brush.active_tool=SculptTool::Extrude;
        check(history.Preview(model,face(4),brush).size()==10,"skip unsupported extrusion cells");
        std::cout << "Face extrusion, paint inheritance and mirrored erosion passed.\n";
    }
    {
        auto model=p;
        CommandHistory history;
        auto a=cells.begin()->first;
        CellHit hit{a,{a.x-1,a.y,a.z}};
        check(!history.EditLayer(model,0,LayerAction::Clear),"keep last geometry");
        check(history.Apply(model,hit,SculptTool::AddBrush),"layer test stroke");
        check(history.EditLayer(model,4,LayerAction::Visibility) &&
              core.MaterialAt(model,hit.adjacent,false)<0,"hidden sculpt");
        check(history.EditLayer(model,4,LayerAction::Lock) &&
              !history.EditLayer(model,4,LayerAction::Clear),"locked layer");
        check(core.SaveProjectJson(model,json) && core.LoadProjectJson(json,loaded) &&
              !loaded.layers[4].visible && loaded.layers[4].locked,"visibility and lock reload");
        check(history.Undo(model) && history.Undo(model) && history.EditLayer(model,4,LayerAction::Clear) &&
              model.layers[4].bricks.empty() && history.Undo(model) && history.Undo(model) &&
              history.Redo(model) && history.Redo(model) && model.integrity.total_shell_voxels==cells.size(),
              "layer and stroke history");
        check(core.Equip(model,Slot::Arms,1),core.LastError());
        auto idx=model.layers.size()-1;
        check(core.ExportLayerJson(model,idx,3,json) && core.LoadProjectJson(json,loaded) &&
              loaded.asset_category=="modular_part" && loaded.sockets.size()==1 &&
              loaded.sockets[0].socket_id==model.sockets[3].socket_id &&
              loaded.layers[0].bricks==model.layers[idx].bricks,"standalone socketed part");
        check(history.EditLayer(model,idx,LayerAction::Clear) && core.Equipped(model,Slot::Arms)==0 &&
              history.Undo(model) && core.Equipped(model,Slot::Arms)==1 && history.Redo(model) &&
              core.Equip(model,Slot::Arms,2),"clear paired sockets, undo and re-equip");
        std::cout << "Layer controls, history, socketed part export and reload passed.\n";
    }
    {
        auto model=p;
        CommandHistory history;
        auto a=cells.begin()->first;
        auto serialize=[&] {
            check(core.SaveProjectJson(model,json),core.LastError());
            std::ifstream in(json,std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(in),{});
        };
        auto initial=serialize();
        for (int step=0;step<10;++step) {
            Vec3i next{a.x-1,a.y,a.z};
            check(history.Apply(model,{a,next},SculptTool::AddBrush),"mixed stroke");
            int index=history.MakeUnique(core,model,next);
            check(index>=0,"mixed material assignment");
            check(history.MakeUnique(core,model,next)==index,"repeat assignment");
            auto material=model.material_lut.at(index);
            material.roughness=.02f*(step+1);
            check(history.EditMaterial(model,material),"mixed slider");
            check(history.Equip(core,model,Slot::Head,1+step%2,true),"mixed set");
            check(history.EditLayer(model,model.layers.size()-1,LayerAction::Visibility),"mixed visibility");
            check(history.Equip(core,model,Slot::Head,0,true),"mixed removal");
            a=next;
        }
        auto finalState=serialize();
        check(history.UndoCount()==60,"six commands per iteration");
        for (int i=0;i<60;++i) check(history.Undo(model),"mixed undo");
        check(!history.Undo(model) && serialize()==initial && model.integrity.total_shell_voxels==cells.size(),
              "restore initial project");
        for (int i=0;i<60;++i) check(history.Redo(model),"mixed redo");
        check(!history.Redo(model) && serialize()==finalState,"restore final project");
        check(history.Undo(model) && history.EditLayer(model,model.layers.size()-1,LayerAction::Lock),
              "branch from equipped state");
        check(!history.Redo(model),"discard redo branch");
        auto locked=serialize();
        check(!history.Equip(core,model,Slot::Head,0,true) && history.UndoCount()==60 &&
              serialize()==locked,"failed set preserves project and history");
        std::cout << "60 mixed edits, full undo/redo and failed set rollback passed.\n";
    }
    {
        auto model=p;
        CommandHistory history;
        auto base=core.ValidateRig(model);
        check(base.IsValidForExport() && base.visible_voxels==cells.size(),"clean mannequin rig");
        for (auto& [pos,v]:cells) if (v.bone_id==10) model.layers[4].cuts.insert(pos);
        check(core.ValidateRig(model).valid_joints==23,"masked hand loses joint coverage");
        model.layers[4].cuts.clear();
        Vec3i elbow{};
        for (auto& [pos,v]:cells)
            if (v.bone_id==8 && pos.y==43 && pos.z>elbow.z) elbow=pos;
        check(elbow.y==43,"find left elbow");
        CellHit hit{elbow,{elbow.x,43,elbow.z+1}};
        SculptBrushState brush{SculptTool::AddBrush,3,BrushShape::Cube,false};
        check(history.Apply(model,hit,brush),"build elbow bridge");
        auto warning=core.ValidateRig(model);
        check(warning.has_joint_bridge_warning && warning.first_bridge &&
              warning.bridge_zone=="Left elbow" && !warning.IsValidForExport(),"elbow pivot warning");
        check(history.Undo(model) && core.ValidateRig(model).IsValidForExport(),"undo bridge");
        auto a=cells.begin()->first;
        Vec3i support{a.x-1,a.y,a.z}, tip{a.x-2,a.y,a.z};
        check(history.Apply(model,{a,support},SculptTool::AddBrush) &&
              history.Apply(model,{support,tip},SculptTool::AddBrush) &&
              history.Apply(model,{support,tip},SculptTool::SubtractChisel),"detach tip");
        auto orphan=core.ValidateRig(model);
        check(orphan.orphan_voxel_count==1 && orphan.first_orphan==tip && !orphan.IsValidForExport(),"isolated tip");
        model.allow_floating_voxels=true;
        check(core.ValidateRig(model).IsValidForExport(),"intentional floating geometry");
        model.allow_floating_voxels=false;
        check(history.Undo(model) && core.ValidateRig(model).IsValidForExport(),"undo detachment");
        check(history.EditLayer(model,0,LayerAction::Visibility) &&
              core.ValidateRig(model).valid_joints<24,"hidden body loses coverage");
        std::cout << "Rig coverage, elbow warning, disconnected cells and undo passed.\n";
    }
    {
        auto model=p;
        CommandHistory history;
        auto base=cells.begin()->first;
        Vec3i tip{base.x-1,base.y,base.z};
        CellHit hit{tip,base};
        check(history.Apply(model,{base,tip},SculptTool::AddBrush),"paint support");
        SculptBrushState brush{SculptTool::PaintColor,1,BrushShape::Cube,false};
        brush.active_material_id=model.material_lut[(core.MaterialAt(model,tip,false)+1)%3].id;
        check(history.Apply(model,hit,brush),"paint addition");
        auto paint=model.layers[5].bricks;
        for (auto op:{LayerAction::Visibility,LayerAction::Lock}) {
            check(history.EditLayer(model,5,op) && !history.EditLayer(model,4,LayerAction::Clear) &&
                  !history.Apply(model,hit,SculptTool::SubtractChisel) && model.layers[5].bricks==paint &&
                  history.Undo(model),"protect hidden or locked paint");
        }
        check(history.EditLayer(model,4,LayerAction::Clear) && model.layers[5].bricks.empty() &&
              history.Undo(model) && model.layers[5].bricks==paint && history.Redo(model) &&
              model.layers[5].bricks.empty(),"clear and restore supported paint");
        check(core.SaveProjectJson(model,json) && core.LoadProjectJson(json,loaded) &&
              loaded.layers[5].bricks.empty(),"no stale paint on reload");
        check(history.Apply(model,{base,tip},SculptTool::AddBrush) &&
              core.MaterialAt(model,tip,false)==core.MaterialAt(model,base,false),"no paint resurrection");
        brush.symmetry_x=true;
        check(!history.Apply(model,hit,brush),"missing mirror rejects whole stroke");
        std::cout << "Protected paint and reversible orphan cleanup passed.\n";
    }
    auto dressed = p;
    check(core.SetHeadItem(dressed,HeadItem::Crown), core.LastError());
    check(dressed.attached_modular_parts.at("socket_head") == "solar_crown", "head assignment");
    check(!dressed.layers.back().bricks.empty(), "empty crown");
    for (auto& b : dressed.layers.back().bricks) for (auto v : b.voxels)
        check(!v.material_id || v.bone_id == 6, "rigid head bone");
    check(core.SaveProjectJson(dressed,json) && core.LoadProjectJson(json,loaded), core.LastError());
    check(core.GetHeadItem(loaded) == HeadItem::Crown && loaded.layers.back().bricks == dressed.layers.back().bricks,
          "crown reload");
    check(core.SetHeadItem(loaded,HeadItem::Circlet) && loaded.layers.size() == 7, "replace crown");
    check(core.SetHeadItem(loaded,HeadItem::None) && loaded.attached_modular_parts.empty() &&
          loaded.layers.size() == 6 && loaded.material_lut.size() == 3 && unpack(loaded) == cells, "remove circlet");
    auto edited=p;
    auto point=cells.begin()->first;
    int shared=core.MaterialAt(edited,point,false);
    int single=core.MaterialAt(edited,point,true);
    check(shared>=0 && single==3 && core.MaterialAt(edited,point,true)==single,"isolate voxel");
    auto& paint=edited.material_lut.at(single);
    paint.albedo_rgb={.17f,.64f,.85f};
    paint.roughness=.23f;
    paint.metallic=.86f;
    paint.translucency=.41f;
    paint.color_jitter=.13f;
    paint.emissive=2.4f;
    check(core.SaveProjectJson(edited,json) && core.LoadProjectJson(json,loaded),core.LastError());
    check(loaded.material_lut.at(core.MaterialAt(loaded,point,false))==paint &&
          loaded.material_lut.at(shared)==p.material_lut.at(shared),"voxel material reload");
    auto painted=unpack(loaded);
    painted.at(point).material_id=cells.at(point).material_id;
    check(painted==cells,"other voxels preserved");
    edited.layers.front().locked=true;
    check(core.MaterialAt(edited,point,true)<0,"locked layer");
    check(core.Equip(edited,Slot::Head,1),"equip for material test");
    edited.material_lut.back().emissive=2.f;
    auto custom=edited.material_lut.back();
    check(core.Equip(edited,Slot::Head,2) &&
          std::find(edited.material_lut.begin(),edited.material_lut.end(),custom)!=edited.material_lut.end(),
          "retain edited headwear material");
    // An isolated outfit cell survives reload but must not consume an ID
    // forever once its owning part has been replaced.
    for (Slot slot : {Slot::Head,Slot::Back}) {
        auto kit=p;
        check(core.Equip(kit,slot,1),"equip for isolation");
        auto& b=kit.layers.back().bricks.front();
        auto c=b.brick_coord;
        int i=0;
        while (i<512 && !b.voxels[i].material_id) ++i;
        check(i<512,"empty kit brick");
        Vec3i pos{8*c.x+i%8,8*c.y+i/8%8,8*c.z+i/64};
        int entry=core.MaterialAt(kit,pos,true);
        check(entry>=0,"isolate outfit cell");
        kit.material_lut.at(entry).emissive=1.5f;
        check(core.SaveProjectJson(kit,json) && core.LoadProjectJson(json,loaded),core.LastError());
        check(loaded.material_lut.at(core.MaterialAt(loaded,pos,false)).emissive==1.5f,"outfit edit reload");
        check(core.Equip(loaded,slot,2) && core.Equip(loaded,slot,0),"replace and remove edited part");
        check(loaded.material_lut==p.material_lut,"orphaned single-voxel material after swap");
    }
    auto shield=p;
    check(core.Equip(shield,Slot::Offhand,1),"equip shield");
    int gem=core.MaterialAt(shield,{16,31,6},false);
    check(gem>=0 && shield.material_lut.at(gem).emissive>0,"enclosed shield crystal");
    shield.layers.back().locked=true;
    check(!core.Equip(shield,Slot::Offhand,2) && core.Equipped(shield,Slot::Offhand)==1,"locked swap");
    auto invalid=p;
    invalid.material_lut.front().translucency=-2.f;
    check(!core.SaveProjectJson(invalid,json),"reject negative translucency");
    std::ifstream saved(json,std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(saved)),{});
    saved.close();
    std::string field="\"emissive\": ";
    auto start=bytes.find(field);
    check(start!=std::string::npos,"material field");
    start+=field.size();
    bytes.replace(start,bytes.find(',',start)-start,"50.0");
    std::ofstream(json,std::ios::binary)<<bytes;
    check(!core.LoadProjectJson(json,loaded) && loaded.material_lut==p.material_lut,"reject invalid emission atomically");
    auto shifted=p;
    for (auto& socket:shifted.sockets)
        if (socket.socket_id=="socket_back") socket.local_voxel_offset.z-=8;
    auto standard=p;
    check(core.Equip(standard,Slot::Back,1) && core.Equip(shifted,Slot::Back,1),"back socket");
    auto expected=standard.layers.back().bricks;
    for (auto& b:expected) {
        --b.brick_coord.z;
        for (auto& v:b.voxels) v.color_jitter=0;
    }
    for (auto& b:shifted.layers.back().bricks) for (auto& v:b.voxels) v.color_jitter=0;
    check(expected==shifted.layers.back().bricks,"back socket translation");
    auto outfit=p;
    for (int variant : {1,2}) {
        for (int i=0;i<int(Slot::Count);++i) {
            check(core.Equip(outfit,Slot(i),variant),core.LastError());
            for (int j=0;j<int(Slot::Count);++j)
                check(core.Equipped(outfit,Slot(j))==(j<=i ? variant : variant-1),"independent slot");
        }
        check(outfit.attached_modular_parts.size()==9 && outfit.layers.size()==14,"combined outfit");
        check(core.SaveProjectJson(outfit,json) && core.LoadProjectJson(json,loaded),core.LastError());
        check(loaded.attached_modular_parts==outfit.attached_modular_parts &&
              loaded.integrity.total_shell_voxels==outfit.integrity.total_shell_voxels,"loadout reload");
        for (size_t i=6;i<14;++i) {
            auto& layer=loaded.layers.at(i);
            check(!layer.bricks.empty() && layer.bricks==outfit.layers[i].bricks,"outfit bricks");
            for (auto& b:layer.bricks) {
                int bone=-1;
                for (auto v:b.voxels) if (v.material_id) {
                    if (bone<0) bone=v.bone_id;
                    check(bone==v.bone_id && bone>0 && bone<24,"rigid segment");
                }
            }
        }
        auto package=temp/"paired.wolchar", editable=temp/"paired.json";
        check(core.ExportPair(outfit,package.string()),core.LastError());
        StudioProject runtime,authoring;
        check(core.LoadRuntime(package.string(),runtime),core.LastError());
        check(core.LoadProjectJson(editable.string(),authoring),core.LastError());
        check(authoring.layers.size()==14 && authoring.attached_modular_parts==outfit.attached_modular_parts,
              "paired JSON assembly");
        check(runtime.integrity.IsValidForExport() && runtime.material_lut==outfit.material_lut &&
              runtime.sockets.size()==outfit.sockets.size(),"runtime rig and materials");
        for (size_t i=0;i<runtime.sockets.size();++i) {
            auto& a=runtime.sockets[i];
            auto& b=outfit.sockets[i];
            check(a.socket_id==b.socket_id && a.parent_bone_id==b.parent_bone_id &&
                  a.local_voxel_offset==b.local_voxel_offset && a.local_euler_deg.x==b.local_euler_deg.x &&
                  a.local_euler_deg.y==b.local_euler_deg.y && a.local_euler_deg.z==b.local_euler_deg.z,"runtime socket");
        }
        for (int level=0;level<4;++level) {
            auto expected=BuildLodPreview(outfit,LodTier(level));
            auto actual=BuildLodPreview(runtime,LodTier(level));
            check(actual.cells==expected.cells && actual.meters_per_voxel==expected.meters_per_voxel,"runtime grid");
            check(actual.cells==BuildLodPreview(authoring,LodTier(level)).cells,"paired JSON grid");
        }
        check(!core.ExportPair(outfit,package.string()),"pair collision");
        {
            std::ifstream file(editable);
            std::string content{std::istreambuf_iterator<char>(file),{}};
            file.close();
            auto at=content.find("\"meters_per_voxel\": 0.025");
            check(at!=std::string::npos,"explicit JSON scale");
            content.replace(content.find("0.025",at),5,"0.005678");
            std::ofstream(editable)<<content;
            check(!core.LoadProjectJson(editable.string(),authoring),"reject incompatible JSON scale");
        }
        {
            std::fstream binary(package,std::ios::in|std::ios::out|std::ios::binary);
            binary.seekp(20);
            float wrong=.005678f;
            binary.write(reinterpret_cast<const char*>(&wrong),sizeof(wrong));
            binary.flush();
            check(!core.LoadRuntime(package.string(),runtime),"reject incompatible WOLC scale");
            binary.seekp(20);
            binary.write(reinterpret_cast<const char*>(&kBaseVoxelSizeMeters),sizeof(float));
        }
        check(core.LoadRuntime(package.string(),runtime),"restored WOLC header");
        fs::resize_file(package,fs::file_size(package)-1);
        check(!core.LoadRuntime(package.string(),runtime) && runtime.integrity.IsValidForExport(),"truncated WOLC");
        fs::remove(package);
        check(!core.ExportPair(outfit,package.string()) && !fs::exists(package),"protect existing JSON");
        fs::remove(editable);
        auto invalid=outfit;
        for (auto& layer:invalid.layers) layer.visible=false;
        check(!core.ExportPair(invalid,package.string()) && !fs::exists(editable) &&
              !fs::exists(package) && !fs::exists(package.string()+".staging"),"failed pair leaves no files");
        std::cout<<"Paired JSON and WOLC round trip, scale guards and collision handling passed.\n";
        std::cout << "Outfit " << variant << " reloaded, " << loaded.integrity.total_shell_voxels << " cells\n";
        outfit=loaded;
    }
    for (int i=0;i<int(Slot::Count);++i)
        check(core.Equip(outfit,Slot(i),0) && outfit.layers.size()==13-i,"independent removal");
    check(outfit.attached_modular_parts.empty() && outfit.material_lut.size()==3 &&
          unpack(outfit)==cells,"outfit removal");
    check(core.SaveProjectJson(p,json), core.LastError());
    check(core.LoadProjectJson(json,loaded), core.LastError());
    check(p.layers[0].bricks == loaded.layers[0].bricks && loaded.sockets.size() == 10, "JSON roundtrip");
    for (int height:{31,32,96,97}) {
        auto model=p;
        model.height_voxels=uint16_t(height);
        check(core.SaveProjectJson(model,json)==(height==32 || height==96),"saved height limits");
    }
    std::ofstream(vox,std::ios::binary)<<fixture(77,17);
    check(core.ImportVoxIntoProject(vox,{},loaded),core.LastError());
    auto rotated=unpack(loaded);
    check(rotated.at({1,0,1}).material_id==1 && rotated.at({-2,39,-1}).material_id==2,
          "nonzero root and quarter turn");
    std::ofstream(vox,std::ios::binary)<<fixture(77,128);
    check(!core.ImportVoxIntoProject(vox,{},loaded),"invalid VOX rotation");
    std::ofstream(vox,std::ios::binary) << fixture();
    check(core.ImportVoxIntoProject(vox,{},p), core.LastError());
    auto g = unpack(p);
    check(p.height_voxels == 40 && g.at({-1,0,1}).material_id == 1 &&
          g.at({1,39,-2}).material_id == 2, "VOX axes and centering");
    check(p.material_lut[1].roughness == .2f && p.material_lut[1].albedo_rgb[1] == 1.f, "palette");
    check(core.SaveProjectJson(p,json), core.LastError());
    VoxImportOptions options;
    options.normalize_height_to_default = true;
    check(core.ImportVoxIntoProject(vox,options,loaded), core.LastError());
    check(loaded.height_voxels == 70 && unpack(loaded).rbegin()->first.y == 69, "normalized VOX");
    std::ofstream(vox,std::ios::binary) << fixture().substr(0,67);
    check(!core.ImportVoxIntoProject(vox,{},loaded) && loaded.height_voxels == 70, "truncated import");
    fs::remove(vox);
    check(core.LoadProjectJson(json,loaded), core.LastError());
    check(p.layers[0].bricks == loaded.layers[0].bricks && loaded.material_lut[1].roughness == .2f,
          "standalone imported data");
    fs::remove(json);
    fs::remove(temp);
    std::cout << "Scene transforms, palette, normalization, errors and reload passed.\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
