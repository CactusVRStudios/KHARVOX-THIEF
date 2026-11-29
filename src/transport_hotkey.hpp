#pragma once
namespace thief {
// F10 belongs to external overlays unless Debug Hotkeys is explicitly enabled.
// A diagnostic stop needs a NEW physical F10 press in this game's window.
// Track the key even when unfocused so focusing a held key cannot stop VR.
struct TransportStopHotkey {
 bool f10Down{};
 bool update(bool enabled,bool foreground,bool f10){
  const bool pressed=f10&&!f10Down;f10Down=f10;
  return enabled&&foreground&&pressed;
 }
};
}
