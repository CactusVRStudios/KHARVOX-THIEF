#pragma once
#include <Windows.h>
#include "input/controller_tracking.hpp"
#include <Xinput.h>
#include <atomic>
namespace thief {
namespace presenceState {
inline std::atomic<bool> active{},headKnown{},blocked{};
}
inline bool retainVrPresentation(){return presenceState::active.load()&&presenceState::headKnown.load();}
inline bool vrInputSuspended(){return presenceState::active.load()&&presenceState::blocked.load();}
void beginVrPresence();
void endVrPresence();
void updateVrPresence(bool focused,bool visible,bool headValid,const XrPosef&,const circle::motor::hands::Snapshot&);
void applyVrPresenceInput(XINPUT_GAMEPAD&);
circle::motor::hands::Snapshot visualControllerSnapshot();
}
