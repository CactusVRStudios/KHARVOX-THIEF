#pragma once
#include "first_person.hpp"
namespace thief {
void installFreeCover();
// Only the virtual pad is consumed. Native traversal and menu B remain intact.
void freeCoverControls(const NativePlayerSample&,const hands::Snapshot&,XINPUT_GAMEPAD&,bool eligible);
bool freeCoverCrouchOwned(const NativePlayerSample&);
bool freeCoverNativePassage(const NativePlayerSample&);
bool freeCoverButtonCrouch(const NativePlayerSample&);
bool freeCoverCrouchBlocked(const NativePlayerSample&);
bool freeCoverCrouchAction(uintptr_t input,uintptr_t caller);
}
