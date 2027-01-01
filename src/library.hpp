#pragma once
#include "windows.hpp"
#include "voxel_character_studio.hpp"
#include <algorithm>
#include <format>
#include <cmath>

namespace wol::studio {
struct LibraryCard {
    std::string name,filename,metadata,image;
};
struct EquipmentLibrary {
    struct Item {
        std::filesystem::path file;
        std::string name;
        Slot slot;
    };
    std::vector<Item> items;
    std::vector<LibraryCard> cards;
    std::vector<std::filesystem::path> paths;
    std::string query,filterLabel,summary,notice,title,dimensions,mount,orientation,fit,depthLabel;
    int filter=-1,page=0,skipped=0,turns=0;
    bool open=false,selected=false,importing=false;
    static constexpr int size=160;
    std::array<std::vector<uint8_t>,4> pixels;

    static StudioProject read(StudioCore& core,const std::filesystem::path& file) {
        StudioProject piece;
        if (!core.LoadProjectJson(desktop::utf8(file),piece)) throw std::runtime_error(core.LastError());
        if (!piece.isPiece()) throw std::runtime_error("Choose a saved Hero piece.");
        StudioCore::PieceSlot(piece);
        return piece;
    }

    void scan(StudioCore& core,const std::filesystem::path& folder) {
        items.clear();
        skipped=0;
        std::error_code ec;
        for (std::filesystem::directory_iterator it(folder,ec),end; !ec && it!=end; it.increment(ec)) {
            auto file=it->path();
            if (_wcsicmp(file.extension().c_str(),L".json")) continue;
            std::error_code entryError;
            if (!it->is_regular_file(entryError)) {
                if (entryError) ++skipped;
                continue;
            }
            try {
                auto piece=read(core,file);
                items.push_back({file,piece.asset_name,StudioCore::PieceSlot(piece)});
            } catch (const std::exception&) { ++skipped; }
        }
        if (ec && ec!=std::errc::no_such_file_or_directory) notice="Library inaccessible. Browse JSON instead.";
        std::ranges::sort(items,[](auto& a,auto& b){return std::tie(a.name,a.file)<std::tie(b.name,b.file);});
    }

    // Orthographic projection with a depth buffer. Use composed colors after cuts and paint.
    static std::string render(const StudioProject& piece,std::vector<uint8_t>* image=nullptr) {
        auto lod=BuildLodPreview(piece,LodTier{});
        if (lod.cells.empty()) throw std::runtime_error("No visible geometry.");
        auto lo=lod.cells.begin()->first,hi=lo;
        for (auto& [p,v]:lod.cells) {
            lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
            hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
        }
        int w=hi.x-lo.x+1,h=hi.y-lo.y+1,d=hi.z-lo.z+1;
        if (!image) return std::format("{:.1f} x {:.1f} x {:.1f} mm",w*kHeroVoxelMeters*1000,h*kHeroVoxelMeters*1000,d*kHeroVoxelMeters*1000);
        image->assign(size*size*4,0);
        std::vector<float> depth(size*size,-1e9f);
        std::array<std::array<float,3>,256> colors{};
        for (auto& m:piece.material_lut) colors[m.id]=m.albedo_rgb;
        float scale=(size-14)/std::max(.92f*w+.39f*d,h+.12f*w+.28f*d);
        for (auto& [p,v]:lod.cells) {
            float x=p.x-(lo.x+hi.x)*.5f,y=p.y-(lo.y+hi.y)*.5f,z=p.z-(lo.z+hi.z)*.5f;
            float u=size*.5f+scale*(.92f*x-.39f*z), t=size*.5f+scale*(-y+.12f*x+.28f*z);
            float distance=.39f*x+.3f*y+.92f*z;
            float radius=std::max(.6f,scale*.68f);
            for (int j=std::max(0,int(t-radius));j<=std::min(size-1,int(t+radius));++j)
                for (int i=std::max(0,int(u-radius));i<=std::min(size-1,int(u+radius));++i) {
                    int k=j*size+i;
                    if (depth[k]>=distance) continue;
                    depth[k]=distance;
                    float shade=j<t-radius*.55f ? 1.15f : i>u+radius*.45f ? .65f : .94f;
                    for (int c=0;c<3;++c) (*image)[4*k+c]=uint8_t(std::min(255.f,255*shade*std::sqrt(colors[v.material_id][c])));
                    (*image)[4*k+3]=255;
                }
        }
        return std::format("{} cells / {} colors",lod.cells.size(),piece.material_lut.size());
    }

    void showPage(StudioCore& core,int requested) {
        cards.clear();
        paths.clear();
        auto fold=[](std::string s) {
            for (auto& c:s) if (c>='A' && c<='Z') c+='a'-'A';
            return s;
        };
        auto key=fold(query);
        std::vector<const Item*> matches;
        for (auto& item:items) if ((filter<0 || int(item.slot)==filter) &&
            fold(item.name+" "+desktop::utf8(item.file.filename())).find(key)!=std::string::npos) matches.push_back(&item);
        int pages=std::max(1,(int(matches.size())+3)/4);
        page=std::clamp(requested,0,pages-1);
        filterLabel=filter<0 ? "All slots" : kSlots[filter].label;
        summary=std::format("{} found   /   {} skipped   /   {} of {}",matches.size(),skipped,page+1,pages);
        for (int i=4*page;i<std::min(int(matches.size()),4*page+4);++i) {
            auto& item=*matches[i];
            try {
                auto p=read(core,item.file);
                auto meta=render(p,&pixels[cards.size()]);
                cards.push_back({p.asset_name,desktop::utf8(item.file.filename()),
                    std::string(kSlots[size_t(StudioCore::PieceSlot(p))].label)+" / "+meta,
                    "studio-thumb-"+std::to_string(cards.size())});
                paths.push_back(item.file);
            } catch (const std::exception&) { notice="Unreadable or empty piece skipped."; }
        }
    }
};
} // namespace wol::studio
