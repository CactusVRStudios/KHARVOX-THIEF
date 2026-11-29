#pragma once
#include "gameplay_observer.hpp"
#include "controller_tracking.hpp"
#include <windows.h>
#include <Xinput.h>
namespace thief {
void installSwimControl();
void publishSwimButtons(const NativePlayerSample&,const hands::Snapshot&,const XINPUT_GAMEPAD&,bool active);
// True means the owned swimmer's action was handled. Flat retains native keys.
bool swimAction(uintptr_t input,uint32_t action,bool option,bool& pressed);
}
