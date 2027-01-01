#pragma once
#include "voxel_character_studio.hpp"
#include <algorithm>
#include <cmath>

namespace wol::studio {
// Sample the original view, including all intermediate misses. Never join a
// new island after crossing empty space or a discontinuity in depth.
struct BrushPath {
    double x,y;
    std::vector<CellHit> hits;
    bool stopped=false;
    std::set<Vec3i> seen;
    Vec3i previous;

    BrushPath(double x,double y,CellHit first)
        : x(x),y(y),hits{first},seen{first.position},previous(first.position) {}

    void extend(double endX,double endY,double step,bool line,auto pick) {
        if (line) *this=BrushPath(x,y,hits.front());
        if (stopped) return;
        int count=std::max(1,int(std::ceil(std::hypot(endX-x,endY-y)/step)));
        for (int i=1;i<=count;++i) {
            double t=double(i)/count;
            auto hit=pick(std::lerp(x,endX,t),std::lerp(y,endY,t));
            if (!hit || std::abs(hit->position.x-previous.x)>1 ||
                        std::abs(hit->position.y-previous.y)>1 ||
                        std::abs(hit->position.z-previous.z)>1) {
                stopped=true;
                break;
            }
            previous=hit->position;
            if (seen.insert(previous).second) hits.push_back(*hit);
        }
        if (!line) { x=endX; y=endY; }
    }
};
} // namespace wol::studio
