#pragma once
namespace thief {
// These are per-call cone angles, not persistent weapon/asset parameters.
// The game's original cone helper copies its normalized input exactly when
// maximumAngle is zero. Leave recoil, ray origins and collision to the game.
inline bool preciseGunCone(bool originalAccuracy,bool ownedVrShot,float& minimumAngle,float& maximumAngle){
 if(originalAccuracy||!ownedVrShot)return false;
 minimumAngle=maximumAngle=0.f;return true;
}
}
