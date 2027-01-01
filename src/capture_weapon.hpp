#pragma once
#include <string>
#include <algorithm>

namespace fixtures {
inline std::string weaponVox() {
    auto word=[](int n){return std::string{char(n),char(n>>8),char(n>>16),char(n>>24)};};
    std::string cells;
    for (int z=0;z<120;++z) {
        bool guard=z>=24 && z<=28;
        int radius=guard ? 16 : z<5 ? 5 : z<24 ? 2 : std::min(5,(119-z)/3);
        for (int x=-radius;x<=radius;++x) for (int y=-1;y<=1;++y) {
            int color=guard || z<5 ? 36 : z<24 ? 205 : x==0 ? 26 : 2;
            cells+=std::string{char(16+x),char(y+1),char(z),char(color)};
        }
    }
    auto chunks="SIZE"+word(12)+word(0)+word(33)+word(3)+word(120)+
        "XYZI"+word(int(cells.size())+4)+word(0)+word(int(cells.size()/4))+cells;
    return "VOX "+word(150)+"MAIN"+word(0)+word(int(chunks.size()))+chunks;
}
}
