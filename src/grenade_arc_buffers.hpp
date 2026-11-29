#pragma once
#include <cstdint>

namespace thief::GrenadeArcBuffers {
bool install(uintptr_t gameBase);
// Call only between complete native eye invocations, after the first eye has
// been submitted. Drains an optional deferred fence before reusing vertex data.
bool prepareReplay();
}
