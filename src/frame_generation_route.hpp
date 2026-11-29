#pragma once
namespace thief {
// Presentation3 is the verified interactive title menu, not a cinematic or
// 3D Cinema gameplay. Its live UI must not be producer-capped to half refresh.
constexpr bool frameGenerationInteractiveMenu(bool cinema,unsigned presentation){
 return cinema&&presentation==3;
}
constexpr bool frameGenerationCaptureForRoute(bool comparisonBypass,bool interactiveMenu){
 return !comparisonBypass&&!interactiveMenu;
}
}
