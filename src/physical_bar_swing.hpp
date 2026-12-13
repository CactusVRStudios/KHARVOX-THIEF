#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace thief {
class PhysicalBarSwing {
    uint64_t previous{},backstroke{},readyUntil{},jumpUntil{};
    float position{},speed{},low{},high{},axis{};
    bool pumping{},jumped{};
public:
    struct Output {float axis{};bool jump{},ready{};};
    bool active() const {return pumping;}
    void clear(){*this={};}
    Output update(uint64_t tick,float forward,bool gripsHeld,bool gripsOpen) {
        if(!std::isfinite(forward)||(previous&&(tick<previous||tick-previous>90)))clear();
        if(!std::isfinite(forward))return {};
        if(jumped)return tick<jumpUntil?Output{1.f,true}:Output{};
        if(!gripsHeld){
            if(gripsOpen&&pumping&&readyUntil&&tick<=readyUntil){
                jumped=true;
                jumpUntil=tick+115;
                return {1.f,true};
            }
            if(gripsOpen)clear();
            return {};
        }
        if(!pumping){
            pumping=true;
            previous=tick;
            position=low=high=forward;
            return {};
        }
        if(tick==previous)return {axis,false,readyUntil!=0};
        const float delta=forward-position;
        if(std::abs(delta)>.23f){clear();return {};}
        const float dt=float(tick-previous)*.001f;
        speed=.68f*delta/dt+.32f*speed;
        previous=tick;
        position=forward;
        high=std::max(high,forward);
        low=std::min(low,forward);
        if(high-forward>=.045f&&speed<-.20f){
            backstroke=tick;
            readyUntil=0;
        }
        if(backstroke&&tick-backstroke<=1300&&forward-low>=.075f&&speed>.35f){
            readyUntil=tick+240;
            high=forward;
        }
        if(readyUntil&&tick>readyUntil){readyUntil=0;backstroke=0;low=high=forward;}
        if(speed<-.22f&&readyUntil){readyUntil=0;low=high=forward;}
        // Native backward input reverses Nate on the bar. A physical backswing
        // only prepares the next forward pump and never emits that command.
        axis=readyUntil?1.f:backstroke&&tick-backstroke<=1300&&speed>.20f?
            std::min(speed/.65f,1.f):0.f;
        return {axis,false,readyUntil!=0};
    }
};
}
