#pragma once
#include <array>
#include <cstdint>

namespace thief {
enum class GradingInputs { ready, substituted, unavailable };

// RenderPost uses the same stock texture for optional grading slots 7 and 8.
// Resolve again for each invocation: a streaming wrapper can survive its texture.
template<class ReadPointer>
GradingInputs resolveGradingInputs(uintptr_t sceneWindow, uintptr_t& slot7, uintptr_t& slot8, ReadPointer read){
 auto backed = [&](uintptr_t wrapper){
  uintptr_t resource{};
  return wrapper && read(wrapper + 8, resource) && resource;
 };
 const bool ready7 = backed(slot7);
 const bool ready8 = slot8 == slot7 ? ready7 : backed(slot8);
 if(ready7 && ready8)return GradingInputs::ready;

 uintptr_t root{}, defaults{}, fallback{};
 if(!sceneWindow || !read(sceneWindow, root) || !root || !read(root, defaults) || !defaults ||
    !read(defaults + 0x28, fallback) || !backed(fallback))return GradingInputs::unavailable;
 if(!ready7)slot7 = fallback;
 if(!ready8)slot8 = fallback;
 return GradingInputs::substituted;
}

enum class EarlyColorPath : uint8_t { unknown, spatial, taa, dlss, fsr };
struct ColorCaptureKey {
 uint64_t epoch{},width{};
 uint32_t height{},format{};
 EarlyColorPath path{};
 bool operator==(const ColorCaptureKey&) const = default;
};
enum class PairColorSource { unavailable, early, graded };
inline PairColorSource choosePairColor(bool earlyLeft,bool earlyRight,bool gradedLeft,bool gradedRight){
 if(gradedLeft&&gradedRight)return PairColorSource::graded;
 if(earlyLeft&&earlyRight)return PairColorSource::early;
 return PairColorSource::unavailable; // Never mix color spaces or publish a partial pair.
}
// A complete graded pair must establish the exact path before omitting early
// color. Resizes, scene/rig changes and DLSS/TAA/spatial switches re-prove it.
// Missing grading invalidates the proof: the next pair restores early copies.
class GradedCapturePolicy {
 std::array<ColorCaptureKey,2> keys_{};
 bool proven_{};
public:
 bool metadataOnly(unsigned eye,const ColorCaptureKey& key,bool enabled,bool diagnostic) const {
  return enabled&&!diagnostic&&eye<2&&proven_&&key.path!=EarlyColorPath::unknown&&keys_[eye]==key;
 }
 void observe(const std::array<ColorCaptureKey,2>& keys,bool verifiedGradedPair){
  keys_=keys;proven_=verifiedGradedPair;
 }
};
}
