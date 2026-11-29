#pragma once
#include "manual_reload_visual.hpp"
#include "native_identity.hpp"
#include <vector>
namespace thief {
struct ReloadPartDraw {
 uintptr_t submesh{},descriptor{},instance{},drawable{},slot{},records{};
 unsigned indices{};
};
struct ReloadPartProfile {
 NativeObjectIdentity owner,weapon;
 uint64_t revision{}; // Unique to a successfully prepared rig profile.
 uintptr_t anim{},asset{},skeleton{},mesh{};
 unsigned joint{},total{};circlevr::Pose bind;
 circlevr::Vec3 low{},high{},grasp{};float gripDepth{},curl{.8f};
 bool rigid{true}; // No vertices blend this subtree with the receiver.
 bool topFeed{},sideChargingTabs{};
 std::vector<unsigned> joints;
 std::vector<unsigned> hiddenOnlyJoints;
 std::vector<circlevr::Vec3> contactPoints;
 // Some weapons also submit an identical rigid copy outside the magazine rig.
 std::vector<ReloadPartDraw> duplicateDraws;
 // Derived from the actual skinned magazine vertices, not a proxy model.
 circlevr::Pose handToPart(float handLength)const;
};
bool loadReloadPart(uintptr_t weapon,NativeObjectIdentity owner,ReloadPartProfile&);
bool loadWeaponMovingPart(uintptr_t weapon,NativeObjectIdentity owner,uint32_t jointHash,ReloadPartProfile&,bool inventory=false);
bool loadRifleMagazine(uintptr_t weapon,NativeObjectIdentity owner,ReloadPartProfile&,bool inventory=false);
bool loadRifleRoundSeat(uintptr_t weapon,NativeObjectIdentity owner,ReloadPartProfile&,bool inventory=false);
bool loadRocketReloadPart(uintptr_t weapon,NativeObjectIdentity owner,ReloadPartProfile&,bool inventory=false);
bool loadInventoryReloadPart(uintptr_t weapon,NativeObjectIdentity owner,ReloadPartProfile&);
bool currentReloadPart(const ReloadPartProfile&,uintptr_t& weapon);
enum class ReloadPartChannel {Magazine,Cocking,Shell1,Shell2,Shell3,Shell4,Count};
void publishReloadPart(const ReloadPartProfile&,const circlevr::Pose& handWorld,uint64_t serial,uint64_t tick,ReloadPartChannel channel=ReloadPartChannel::Magazine);
void publishCarriedRigidPart(const ReloadPartProfile&,const circlevr::Pose& handWorld,uint64_t serial,uint64_t tick,ReloadPartChannel);
// A cocking part stays on its weapon. Publish its model-space pose rather
// than reconstructing it through the animated/predicted weapon world frame.
void publishCockingPart(const ReloadPartProfile&,const circlevr::Pose& modelPose,uint64_t serial,uint64_t tick);
void publishRigidCockingPart(const ReloadPartProfile&,const circlevr::Pose& modelPose,uint64_t serial,uint64_t tick);
void publishHiddenReloadPart(const ReloadPartProfile&,uint64_t serial,uint64_t tick);
void publishIdleRocket(const ReloadPartProfile&,uint64_t serial,uint64_t tick);
void clearReloadPart(ReloadPartChannel channel=ReloadPartChannel::Magazine);
void reloadPartSkinning(uintptr_t anim);
void restoreReloadPartSkinning(uintptr_t anim);
void reloadPartDeferred(uintptr_t command,uintptr_t lock);
void restoreReloadPartDeferred(uintptr_t lock);
bool suppressReloadPartDraw(uintptr_t submesh,uint64_t indices);
}
