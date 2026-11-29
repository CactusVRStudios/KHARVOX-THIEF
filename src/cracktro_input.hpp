#pragma once
#include <openxr/openxr.h>
#include <array>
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
 XrSession session{};
 XrActionSet set{};
 PFN_xrSyncActions sync{};
 PFN_xrGetActionStateBoolean read{};
 PFN_xrDestroyActionSet destroy{};
public:
 void attach(PFN_xrGetInstanceProcAddr,XrInstance,XrSession);
 bool pressed(bool focused);
 ~CracktroInput();
};
}
