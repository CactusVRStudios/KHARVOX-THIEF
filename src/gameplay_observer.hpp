#pragma once
#include <cstdint>
#include "native_identity.hpp"
#include "gameplay_context.hpp"
namespace thief {
// Same validated locator snapshot as root; distinguishes actor motion on a
// carrier from the carrier's own translation/rotation (boats, platforms).
struct NativeParentSample {
 uint64_t binding{};float position[3]{},rotation[4]{},local[3]{};bool valid{};
};
// Observation only. Offsets are specific to project.json's executable hash.
struct NativePlayerSample {
 uintptr_t player{}, aim{}, weapon{}, fire{}, hands{}, climbing{}, boat{}, drive{}, anim{}, joints{};
 uintptr_t cover{}, crouch{}, melee{},handle{};
 uint32_t generation{}; float root[3]{},rootRotation[4]{}; bool rootValid{},rootRotationValid{};
 NativeParentSample parent;
 BodyContext body{BodyContext::Unknown};
 char state[80]{}, moveMode[80]{};
};
NativePlayerSample observeNativePlayer();
NativePlayerSample observeNativePlayer(uintptr_t manager,bool detailed=true);
// Native ledge contact cache, not the animation-driven actor origin. It can
// switch to the destination during an Edge-internal transfer; callers must
// validate actual hand contact before using it as an idle anchor. Read-only.
struct ClimbContactSample {float position[3]{},rotation[4]{};uint64_t attachment{};float halfSpan{};};
bool readClimbContact(const NativePlayerSample&,ClimbContactSample&);
bool flatGameplayProbeEnabled();
void installGameplayProbe();
void pollGameplayProbe();
}
