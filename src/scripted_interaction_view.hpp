#pragma once
#include "native_hand_ray.hpp"
#include "scene_state.hpp"

namespace thief {
inline bool scriptedInteractionScene(const SceneSample& scene,const NativePlayerSample& player){
 return scene.kind==NativeScene::GameplayCandidate&&!scene.document&&!scene.nativeMovieOverlay&&
  !scene.loading&&!scene.filmImage&&!strcmp(scene.name,"CameraControlStrafe")&&
  player.rootValid&&!strcmp(player.state,".?AVScript@Player@@");
}

// NdInteractControl and ConversationPiece fetch the eye and forward vector
// separately. Both inputs of their angle calculation must use the same pose.
inline bool scriptedInteractionRay(float* origin,float (&direction)[4],const circlevr::Pose& view){
 const auto p=view.position;
 if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)||!nativeHandRayDirection(direction,view))return false;
 memcpy(origin,&p,3*sizeof(float));
 return true;
}

// The searcher's preliminary facing test works on XZ only. Feed it the
// horizontal heading; pitching the horizontal cone would narrow its width.
inline void scriptedInteractionFacing(float* localPose,const circlevr::Pose& view){
 const auto direction=circlevr::rotate(view.orientation,{0,0,1});
 if(!(std::hypot(direction.x,direction.z)>=.001f))return;
 const auto yaw=circlevr::Quat::fromAxisAngle({0,1,0},std::atan2(direction.x,direction.z));
 memcpy(localPose,&view.position,3*sizeof(float));
 memcpy(localPose+4,&yaw,sizeof(yaw));
}
}
