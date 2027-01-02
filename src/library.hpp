#pragma once
#include "windows.hpp"
#include "voxel_character_studio.hpp"
#include <algorithm>
#include <format>
#include <cmath>
#include <stop_token>

namespace wol::studio {
inline std::string groupedCount(size_t value) {
    auto text=std::to_string(value);
    for (size_t i=text.size();i>3;i-=3) text.insert(i-3,",");
    return text;
}

struct LibraryCard {
    std::string name,filename,slot,metadata,image;
};
struct LibraryPage {
    std::vector<LibraryCard> cards;
    std::vector<std::filesystem::path> paths;
    std::string summary;
    int page=0, pageCount=1;
    static constexpr int size=160;
    std::array<std::vector<uint8_t>,4> pixels;
};
struct EquipmentLibrary : LibraryPage {
    std::string query,filterLabel,notice,title,dimensions,mount,orientation,fit,depthLabel;
    int filter=-1,turns=0,highlight=-1,angle=-1;
    bool loadingPage=false,loadingPick=false;
    bool open=false,selected=false,importing=false;

    static StudioProject read(StudioCore& core,const std::filesystem::path& file) {
        StudioProject piece;
        if (!core.LoadProjectJson(desktop::utf8(file),piece)) throw std::runtime_error(core.LastError());
        if (!piece.isPiece()) throw std::runtime_error("Choose a saved Hero piece.");
        StudioCore::PieceSlot(piece);
        return piece;
    }

    // Orthographic projection with a depth buffer. Use composed colors after cuts and paint.
    static std::string render(const StudioProject& piece,std::vector<uint8_t>* image=nullptr,bool compactPair=false,int portraitCells=0) {
        auto lod=BuildLodPreview(piece,LodTier{});
        if (lod.cells.empty()) throw std::runtime_error("No visible geometry.");
        // Close the empty shoulder span only in the stock guards thumbnail.
        int inset=0;
        if (compactPair) {
            int gap=INT_MAX;
            for (auto& [p,v]:lod.cells) gap=std::min(gap,std::abs(p.x));
            inset=std::max(0,gap-3);
        }
        auto lo=lod.cells.begin()->first,hi=lo;
        for (auto& [p,v]:lod.cells) {
            lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
            hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
        }
        int w=hi.x-lo.x+1-2*inset,h=hi.y-lo.y+1,d=hi.z-lo.z+1;
        if (!image) return std::format("{:.1f} x {:.1f} x {:.1f} mm",w*kHeroVoxelMeters*1000,h*kHeroVoxelMeters*1000,d*kHeroVoxelMeters*1000);
        image->assign(size*size*4,0);
        std::vector<float> depth(size*size,-1e9f);
        std::array<std::array<float,3>,256> colors{};
        for (auto& m:piece.material_lut) colors[m.id]=m.albedo_rgb;
        float scale=(size-14)/std::max(.92f*w+.39f*d,h+.12f*w+.28f*d);
        // Anchor Hero crops just above the head so a wider crop includes the outfit.
        const bool portrait=portraitCells>0;
        if (portrait) scale=float(size)/portraitCells;
        for (auto& [p,v]:lod.cells) {
            float x=p.x+(p.x<0 ? inset : -inset)-(lo.x+hi.x)*.5f,y=p.y-(lo.y+hi.y)*.5f,z=p.z-(lo.z+hi.z)*.5f;
            float u=size*.5f+scale*(.92f*x-.39f*z), t=size*.5f+scale*(-y+.12f*x+.28f*z);
            float distance=.39f*x+.3f*y+.92f*z;
            if (portrait) {
                u=size*.5f+scale*(.98f*p.x-.18f*p.z);
                t=scale*(piece.height_voxels+7-p.y);
                distance=.18f*p.x+.98f*p.z;
            }
            float radius=std::max(.6f,scale*.68f);
            for (int j=std::max(0,int(t-radius));j<=std::min(size-1,int(t+radius));++j)
                for (int i=std::max(0,int(u-radius));i<=std::min(size-1,int(u+radius));++i) {
                    int k=j*size+i;
                    if (depth[k]>=distance) continue;
                    depth[k]=distance;
                    float shade=j<t-radius*.55f ? 1.15f : i>u+radius*.45f ? .65f : .94f;
                    for (int c=0;c<3;++c) (*image)[4*k+c]=uint8_t(std::min(255.f,255*shade*(portrait ? colors[v.material_id][c] : std::sqrt(colors[v.material_id][c]))));
                    (*image)[4*k+3]=255;
                }
        }
        return std::format("{} cells / {} colors",groupedCount(lod.cells.size()),piece.material_lut.size());
    }

};

// Used only by the reader thread.
struct LibraryIndex : LibraryPage {
    struct Item {
        std::filesystem::path file;
        std::string name;
        Slot slot;
    };
    std::vector<Item> items;
    int skipped=0;
    std::string notice;
    void scan(StudioCore& core,const std::filesystem::path& folder,std::stop_token stop) {
        items.clear();
        skipped=0;
        std::error_code ec;
        for (std::filesystem::directory_iterator it(folder,ec),end; !ec && it!=end; it.increment(ec)) {
            if (stop.stop_requested()) return;
            auto file=it->path();
            if (_wcsicmp(file.extension().c_str(),L".json")) continue;
            std::error_code entryError;
            if (!it->is_regular_file(entryError)) {
                if (entryError) ++skipped;
                continue;
            }
            try {
                auto piece=EquipmentLibrary::read(core,file);
                items.push_back({file,piece.asset_name,StudioCore::PieceSlot(piece)});
            } catch (const std::exception&) { ++skipped; }
            if (stop.stop_requested()) return; // Avoid another directory read after cancellation.
        }
        if (folder.empty() || (ec && ec!=std::errc::no_such_file_or_directory)) notice="Library inaccessible. Browse JSON instead.";
        if (stop.stop_requested()) return;
        std::ranges::sort(items,[](auto& a,auto& b){return std::tie(a.name,a.file)<std::tie(b.name,b.file);});
    }

    void showPage(StudioCore& core,int requested,int filter,const std::string& query,std::stop_token stop) {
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
        pageCount=pages;
        page=std::clamp(requested,0,pages-1);
        summary=std::format("{} found   /   {} skipped",matches.size(),skipped);
        for (int i=4*page;i<std::min(int(matches.size()),4*page+4);++i) {
            if (stop.stop_requested()) return;
            auto& item=*matches[i];
            try {
                auto p=EquipmentLibrary::read(core,item.file);
                if (stop.stop_requested()) return;
                auto meta=EquipmentLibrary::render(p,&pixels[cards.size()]);
                cards.push_back({p.asset_name,desktop::utf8(item.file.filename()),
                    std::string(kSlots[size_t(StudioCore::PieceSlot(p))].label),meta,
                    "studio-thumb-"+std::to_string(cards.size())});
                paths.push_back(item.file);
            } catch (const std::exception&) { notice="Unreadable or empty piece skipped."; }
        }
    }
};
} // namespace wol::studio
