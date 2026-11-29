#pragma once
#include <Windows.h>

// Launch-time opt-in. Keep F4 (overlay) and F9 (recenter) outside this gate.
// Logging and renderer diagnostics do not implicitly enable keyboard commands.
inline bool debugHotkeysEnabled(){
 static const bool enabled=[] {wchar_t value[8]{};return GetEnvironmentVariableW(L"THIEF_DEBUG_HOTKEYS",value,8)==1&&value[0]==L'1';}();
 return enabled;
}
inline bool debugHotkeyDown(int key){return debugHotkeysEnabled()&&(GetAsyncKeyState(key)&0x8000)!=0;}

// GetAsyncKeyState is desktop-global. Editing files or refreshing a browser
// must not silently change the renderer's diagnostic mode in the background.
inline bool diagnosticGameFocused(){
 DWORD process{};const auto window=GetForegroundWindow();
 return window&&GetWindowThreadProcessId(window,&process)&&process==GetCurrentProcessId();
}
