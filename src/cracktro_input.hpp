#pragma once
#include <openxr/openxr.h>
#include <array>
#include "cinema_gamepad.hpp"
#include <string>
#include <vector>

namespace thief {
std::vector<const char*> cracktroExtensions(PFN_xrGetInstanceProcAddr get);
class CracktroInput {
 struct Button {std::string path;XrAction action{};bool down{},sampled{};};
 std::vector<Button> buttons;
 std::array<bool,256> keys{};
 std::array<unsigned,4> pads{};
 bool desktopSampled{};
 XrPath frameProfile{},frameHands[2]{};
 std::array<XrAction,4> frameAxes{};
 PFN_xrGetCurrentInteractionProfile currentProfile{};
 PFN_xrGetActionStateVector2f readStick{};
 PFN_xrGetActionStateFloat readFloat{};
 CinemaPadState frameInput;
 XrSession session{};
 XrActionSet set{};
 PFN_xrSyncActions sync{};
 PFN_xrGetActionStateBoolean read{};
 PFN_xrDestroyActionSet destroy{};
public:
 void attach(PFN_xrGetInstanceProcAddr,XrInstance,XrSession);
 bool pressed(bool focused);
 bool frameGamepad(bool focused,XINPUT_STATE& out);
 ~CracktroInput();
};
}
