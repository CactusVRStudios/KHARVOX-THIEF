#pragma once
#include <windows.h>
#include <array>
#include "transport.hpp"

namespace thief {
// Check loaded modules only AFTER xrCreateInstance has constructed its layer
// chain. Enumerating advertised/installed layers alone does not show activation.
// Do not load, enable, disable or edit the user's external layer/profile.
inline bool loadedOfxrBridge(){
 constexpr std::array names{L"XR_APILAYER_XRFrameBridge_diagnostic.dll",L"XR_APILAYER_OFXRBridge.dll"};
 for(const auto* name:names)if(auto module=GetModuleHandleW(name)){
  wchar_t path[32768]{};GetModuleFileNameW(module,path,32768);
  logf("XR OFXR bridge module loaded=%ls; balanced Wait/Begin/End and external pacing, built-in FG bypassed",path);
  return true;
 }
 logf("XR OFXR bridge module not loaded; native frame policy retained");
 return false;
}
}
