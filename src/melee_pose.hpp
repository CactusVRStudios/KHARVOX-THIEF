#pragma once
#include "gameplay_observer.hpp"
#include "controller_tracking.hpp"
namespace thief {
bool equippedDuelSaber(const NativePlayerSample&);
void updatePhysicalMeleePose(const NativePlayerSample&,const hands::Snapshot&,bool eligible,bool fired,uint64_t now);
bool physicalMeleePoseActive(const NativePlayerSample&);
}
