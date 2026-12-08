#pragma once
#include <array>
#include <cmath>
#include <cstdint>

namespace thief {
class GroundArmJump {
 struct Arm {float y{},low{},speed{};uint64_t fast{};};
 std::array<Arm,2> arms{};
 uint64_t previous{},until{},cooldown{};
 bool armed{};
public:
 void clear(){*this={};}
 bool update(uint64_t tick,const std::array<float,2>& height,bool pimax=false,bool moving=false) {
    if(!std::isfinite(height[0])||!std::isfinite(height[1])){clear();return false;}
    if(tick==previous)return tick<until;
    if(!previous||tick<previous||tick-previous>90){
        clear();previous=tick;
        for(unsigned i=0;i<2;++i)arms[i].y=arms[i].low=height[i];
        return false;
    }
    const float minSpeed=pimax?(moving?1.45f:1.65f):.95f;
    const float minAcceleration=pimax?7.f:4.f;
    const float minRise=pimax?(moving?.18f:.22f):.12f;
    const float dt=float(tick-previous)*.001f;
    if(dt<.006f)return tick<until;
    previous=tick;
    for(unsigned i=0;i<2;++i){
        auto& arm=arms[i];
        const float delta=height[i]-arm.y;
        if(std::abs(delta)>.20f){clear();return false;}
        const float speed=delta/dt*.60f+arm.speed*.40f;
        const float acceleration=(speed-arm.speed)/dt;
        arm.y=height[i];arm.speed=speed;
        if(armed&&arm.y<arm.low)arm.low=arm.y;
        if(armed&&speed>minSpeed&&acceleration>minAcceleration)arm.fast=tick;
    }
    if(tick<until)return true;
    const bool settled=std::abs(arms[0].speed)<.24f&&std::abs(arms[1].speed)<.24f;
    if(!armed&&tick>=cooldown&&(moving||settled)){
        armed=true;
        for(auto& arm:arms){arm.low=arm.y;arm.fast=0;}
    }
    if(armed&&arms[0].fast&&arms[1].fast&&tick-arms[0].fast<=145&&tick-arms[1].fast<=145&&
       (!moving||(arms[0].speed>.35f&&arms[1].speed>.35f))&&
       arms[0].y-arms[0].low>=minRise&&arms[1].y-arms[1].low>=minRise){
        armed=false;until=tick+85;cooldown=tick+440;return true;
    }
    return false;
 }
};
}
