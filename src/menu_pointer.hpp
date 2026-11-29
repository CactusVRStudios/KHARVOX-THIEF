#pragma once
#include "controller_tracking.hpp"
#include "scene_state.hpp"
#include "features/menu/panel_pointer.hpp"
#include <openxr/openxr.h>

namespace thief {
struct MenuPointerVisual {
 bool visible{},hit{};
 circlevr::Vec3 from{},to{},eye{};
 circlevr::Pose dot{};
};
void menuInputReady(bool ready);
void menuGameWindow(HWND window);
// Called with the actual displayed cinema quad in LOCAL, after anchoring.
MenuPointerVisual updateMenuPointer(const XrCompositionLayerQuad* panel,const XrPosef& head,
 const hands::Snapshot& sample,const SceneSample& scene,uint64_t anchorSerial,uint32_t imageWidth,uint32_t imageHeight);
void clearMenuPointer();
// Native import adapters. No SendInput and no desktop cursor movement.
void menuKeyboardState(BYTE* keys);
bool menuCursorPosition(POINT* screen);
bool menuPointerOwnsCursor();
}
