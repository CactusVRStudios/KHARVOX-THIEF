#pragma once
#include <array>
#include <cmath>
#include <cstdint>

namespace thief {
class PhysicalRopePull {
    struct Hand {float origin{},last{},speed{};bool held{},spent{};};
    std::array<Hand,2> hands{};
    uint64_t previous{},until{};
public:
    void clear(){*this={};}
    bool update(uint64_t tick,const std::array<float,2>& forward,
                const std::array<bool,2>& gripping){
        if(!gripping[0]&&!gripping[1]){clear();return false;}
        if(previous&&(tick<previous||tick-previous>95))clear();
        if(previous==tick)return tick<until;
        const float dt=previous?float(tick-previous)*.001f:0.f;
        previous=tick;
        for(unsigned i=0;i<2;++i){
            auto& hand=hands[i];
            const auto position=forward[i];
            if(!gripping[i]||!std::isfinite(position)){hand={};continue;}
            if(!hand.held||std::abs(position-hand.last)>.22f){
                hand={position,position,0.f,true,false};
                continue;
            }
            const auto delta=hand.last-position;
            hand.last=position;
            hand.speed=.65f*delta/dt+.35f*hand.speed;
            if(!hand.spent&&position>hand.origin)hand.origin=position;
            if(!hand.spent&&hand.origin-position>=.105f&&hand.speed>.32f){
                hand.spent=true;
                until=tick+320;
            }
        }
        return tick<until;
    }
};
}
