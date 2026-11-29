#pragma once
#include <Windows.h>
#include <limits>

namespace thief {
// Native descriptor-table reader (15a1ef0 / 15a2158): low bits count
// readers, bit 63 is an exclusive writer. Render jobs must never wait for
// a writer that may be running on another game worker.
class ParticleTableReadLock {
public:
 explicit ParticleTableReadLock(volatile LONG64* word) noexcept {
  LONG64 expected = 0;
  for (unsigned attempt = 0; attempt < 16; ++attempt) {
   const LONG64 previous = InterlockedCompareExchange64(word, expected + 1, expected);
   if (previous == expected) {
    held_ = word;
    return;
   }
   if (previous < 0 || previous == (std::numeric_limits<LONG64>::max)()) return;
   expected = previous;
  }
 }
 ~ParticleTableReadLock() { if (held_) InterlockedDecrement64(held_); }
 explicit operator bool() const noexcept { return held_ != nullptr; }
 ParticleTableReadLock(const ParticleTableReadLock&) = delete;
 ParticleTableReadLock& operator=(const ParticleTableReadLock&) = delete;
private:
 volatile LONG64* held_{};
};
}
