#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace thief {
class PhysicalSwimming {
public:
    struct Hand {float x{},y{},z{};};
    enum class Motion { None, Forward, ReachForExit };
    void clear(){*this={};}

    Motion update(uint64_t tick,const std::array<Hand,2>& hands,bool exitGrip) {
        for(const auto& h:hands)
            if(!std::isfinite(h.x)||!std::isfinite(h.y)||!std::isfinite(h.z)){
                clear();
                return Motion::None;
            }
        if(!previous||tick<previous||tick-previous>95){
            clear();previous=tick;last=start=hands;return Motion::None;
        }
        if(tick==previous)return motion;
        const float dt=float(tick-previous)*.001f;
        previous=tick;
        if(tick>=until)motion=Motion::None;
        const float dx=hands[1].x-hands[0].x,dz=hands[1].z-hands[0].z;
        const float span=std::hypot(dx,dz);
        if(!heading&&span>.20f&&span<1.6f){
            forwardX=dz/span;forwardZ=-dx/span;heading=true;
        }
        for(unsigned i=0;i<2;++i){
            const float dy=hands[i].y-last[i].y;
            const float pull=(last[i].x-hands[i].x)*forwardX+(last[i].z-hands[i].z)*forwardZ;
            if(std::hypot(hands[i].x-last[i].x,dy,hands[i].z-last[i].z)>.25f){
                clear();return Motion::None;
            }
            vertical[i]=.65f*dy/dt+.35f*vertical[i];
            stroke[i]=.65f*pull/dt+.35f*stroke[i];
        }
        last=hands;
        const bool quiet=std::abs(vertical[0])<.20f&&std::abs(vertical[1])<.20f;
        if(!exitGrip||quiet||(vertical[0]<-.20f&&vertical[1]<-.20f))exitReachUsed=false;
        if(!exitGrip||!phaseAt||quiet||tick-phaseAt>290){start=hands;phaseAt=tick;}
        const float leftRise=hands[0].y-start[0].y,rightRise=hands[1].y-start[1].y;
        const auto planar=[&](unsigned i){return std::hypot(hands[i].x-start[i].x,hands[i].z-start[i].z);};
        if(exitGrip&&!exitReachUsed&&tick>=exitRearm&&vertical[0]>.42f&&vertical[1]>.42f&&
           leftRise>.09f&&rightRise>.09f&&leftRise>1.65f*planar(0)&&rightRise>1.65f*planar(1)){
            motion=Motion::ReachForExit;
            exitReachUsed=true;
            until=tick+190;
            exitRearm=tick+430;
            start=hands;
            phaseAt=tick;
        }
        if(motion==Motion::ReachForExit)return motion;
        for(unsigned i=0;i<2;++i){
            const auto travel=(origin[i].x-hands[i].x)*forwardX+(origin[i].z-hands[i].z)*forwardZ;
            if(stroke[i]<-.08f||!strokeAt[i]||tick-strokeAt[i]>385){
                origin[i]=hands[i];strokeAt[i]=tick;
            }else if(heading&&stroke[i]>.35f&&travel>.095f&&stroke[i]>1.12f*std::abs(vertical[i])){
                motion=Motion::Forward;until=tick+380;
                origin[i]=hands[i];strokeAt[i]=tick;
            }
        }
        return motion;
    }

private:
    std::array<Hand,2> last{},start{},origin{};
    std::array<float,2> vertical{},stroke{};
    std::array<uint64_t,2> strokeAt{};
    uint64_t previous{},until{},phaseAt{},exitRearm{};
    float forwardX{},forwardZ{};
    bool heading{},exitReachUsed{};
    Motion motion{};
};
}
