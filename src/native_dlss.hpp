#pragma once
#include <cstdint>
// Uses the game's NGX initialization, DLL, quality selection and resource setup.
// Only the stereo history ownership and resolved-color capture are replaced.
void installNativeDlss();
void installNativeFsr();
bool nativeUpscalerSelected(uintptr_t frameParams);
bool nativeDlssSelected(uintptr_t frameParams);
