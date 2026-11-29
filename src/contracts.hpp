#pragma once
#include <cstdint>
#include <array>
#include <d3d12.h>
#include <openxr/openxr.h>
namespace thief {
enum class SceneKind { GameplayStereo, StereoCinema, MonoCinema, Inspection, Menu, Loading };
struct EyeHistory { uint64_t epoch{}, frame{}; std::array<float,16> previousViewProjection{}; ID3D12Resource* upscalerHistory{}; };
struct EyeInputs {
 ID3D12Resource *color{}, *depth{}, *motionVectors{};
 XrPosef pose{}; XrFovf fov{}; EyeHistory* history{};
 float jitter[2]{}, motionVectorScale[2]{}; bool reversedDepth{}, hudSeparated{};
};
struct FramePair {
 uint64_t simulationToken{}, pairId{}, sceneEpoch{}; XrTime displayTime{};
 std::array<EyeInputs,2> eyes{}; SceneKind scene{SceneKind::MonoCinema};
 ID3D12Fence* readyFence{}; uint64_t readyValue{};
 bool sameStateVerified{}, distinctViewsVerified{};
 bool stereoReady() const { return sameStateVerified && distinctViewsVerified && eyes[0].color && eyes[1].color && eyes[0].history && eyes[1].history && eyes[0].history != eyes[1].history; }
};
struct TrackedHand { XrPosef grip{}, aim{}; XrVector3f linearVelocity{}; bool valid{}, gripping{}; };
struct InteractionContext { TrackedHand hands[2]; XrPosef weapon{}, muzzle{}; bool independentAimSupported{}; };
// Adapter must render twice WITHOUT advancing simulation, retaining per-eye temporal state.
struct EngineAdapter {
 virtual ~EngineAdapter() = default;
 virtual bool renderSameState(const XrView (&views)[2], FramePair& out) = 0;
 virtual bool applyWeaponAndShot(const InteractionContext&) = 0;
};
// FG retains both the generated image and its real endpoint until XR acceptance.
struct FrameGenerationAdapter {
 virtual ~FrameGenerationAdapter() = default;
 virtual bool supported(const FramePair&) const = 0;
 virtual void reset(uint64_t sceneEpoch) = 0;
 virtual void acknowledge(uint64_t pairId, bool accepted) = 0;
};
}
