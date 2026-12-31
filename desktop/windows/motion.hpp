// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace tn::visual {
// Absolute values let a second click reverse a transition at its current
// position. Time is supplied by the window so all controls share one frame.
class Motion {
    struct Track {
        int id;
        float from,to;
        uint64_t start,duration;
        float value(uint64_t now)const{
            float t=std::min(1.f,float(now-start)/duration);
            return to+(from-to)*(1-t)*(1-t)*(1-t);
        }
    };
    std::vector<Track> tracks;
public:
    bool active(int id)const{
        return std::any_of(tracks.begin(),tracks.end(),[=](auto& t){return t.id==id;});
    }
    bool empty()const{return tracks.empty();}
    void clear(){tracks.clear();}
    void discardFrom(int id){std::erase_if(tracks,[=](auto& t){return t.id>=id;});}
    float sample(int id,bool target,uint64_t now)const{
        for(auto& t:tracks)if(t.id==id)return t.value(now);
        return target?1.f:0.f;
    }
    void change(int id,bool target,uint64_t now,uint64_t duration=150){
        float end=target?1.f:0.f;
        for(auto& t:tracks)if(t.id==id){
            if(t.to!=end)t={id,t.value(now),end,now,duration};
            return;
        }
        tracks.push_back({id,1-end,end,now,duration});
    }
    void advance(uint64_t now){
        std::erase_if(tracks,[=](auto& t){return now-t.start>=t.duration;});
    }
};
inline unsigned blend(unsigned a,unsigned b,float amount){
    unsigned color=0;
    for(int shift:{0,8,16}){
        float x=(a>>shift)&255,y=(b>>shift)&255;
        color|=unsigned(x+(y-x)*amount+0.5f)<<shift;
    }
    return color;
}
}
