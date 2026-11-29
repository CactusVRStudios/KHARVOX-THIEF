#pragma once
namespace thief::cheats {
// Invoked on the existing Present path; no worker, retained actor pointer or
// native gameplay function calls on a render thread.
void poll();
}
