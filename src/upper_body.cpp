#include "upper_body.hpp"
#include "camera_hook.hpp"
#include "upper_body_policy.hpp"
#include "crouch_pose.hpp"
#include "ground_move_mode.hpp"
#include "free_cover.hpp"
#include "first_person.hpp"
#include "alpha_settings.hpp"
#include "melee_pose.hpp"
#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>

namespace thief {namespace {
using circlevr::Vec3;using circlevr::Quat;
struct alignas(16) NativeLocal {float scale[4];Quat rotation;Vec3 position;float padding;};
struct alignas(16) NativeWorld {Vec3 position;float w;Quat rotation;};
struct Tree {int tag,parent,child,sibling;};
static_assert(sizeof(NativeLocal)==48&&sizeof(NativeWorld)==32&&sizeof(Tree)==16);
bool finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
bool unit(Quat q){auto n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;return std::isfinite(n)&&n>.99f&&n<1.01f;}
bool valid(const NativeLocal& p){return finite(p.position)&&circlevr::length(p.position)<4&&unit(p.rotation)&&
 std::abs(p.scale[0]-1)<.001f&&std::abs(p.scale[1]-1)<.001f&&std::abs(p.scale[2]-1)<.001f;}
struct Layout {
 uintptr_t owner{},skeleton{},asset{},names{};uint32_t generation{},count{};unsigned upper{},lower{};
 NativeLocal root{},upperPose{};unsigned headJoint{};std::vector<unsigned> indices;std::vector<NativeLocal> reference;
 std::array<std::array<unsigned,3>,2> legs{};unsigned legParent{};bool legsReady{};
 bool matches(const NativePlayerSample& p,uintptr_t sk,uintptr_t a,uintptr_t n,unsigned c)const{
  return owner==p.handle&&generation==p.generation&&skeleton==sk&&asset==a&&names==n&&count==c&&!indices.empty();
 }
 bool load(const NativePlayerSample& p,uintptr_t sk,uintptr_t a,uintptr_t n,unsigned c){
  *this={};if(c<32||c>512)return false;
  uint32_t poseOffset{},sectionOffset{},treeOffset{},definitionOffset{};uint16_t primary{},total{};
  if(!readField(a+0x20,poseOffset)||!poseOffset||poseOffset>0x1000000||
     !readField(a+0x3c,sectionOffset)||!sectionOffset||sectionOffset>0x1000000||
     !readField(a+sectionOffset+0x14,treeOffset)||!treeOffset||treeOffset>0x1000000||
     !readField(a+0x2c,definitionOffset)||!definitionOffset||definitionOffset>0x1000000||
     !readField(a+definitionOffset+0x12,primary)||primary<32||primary>c||!readField(a+0x10,total)||total<c||total>4096)return false;
  std::vector<Tree> tree(c);std::vector<NativeLocal> pose(c);std::vector<std::array<uint32_t,4>> labels(c);
  if(!readMemory(a+sectionOffset+treeOffset,tree.data(),tree.size()*sizeof(Tree))||
     !readMemory(a+poseOffset,pose.data(),pose.size()*sizeof(NativeLocal))||
     !readMemory(n,labels.data(),labels.size()*16))return false;
  auto index=[&](uint32_t hash){for(unsigned i=0;i<c;++i)if(labels[i][0]==hash)return int(i);return -1;};
  int r=index(0x19d64d2a),u=index(0x1d55fe12),lower=index(0x6264bf2c);
  if(r!=0||u<=0||lower<=0||tree[r].parent!=-1||tree[u].parent!=r||tree[lower].parent!=r||!valid(pose[r]))return false;
  // Confirm the named spine path, rather than assuming Nathan's joint indices.
  int parent=u;for(uint32_t hash:{0xa26ac005u,0xaf29e6dcu,0xabe8fb6bu,0xb5afab6eu}){
   int j=index(hash);if(j<0||tree[j].parent!=parent)return false;parent=j;
  }
  const int leftWrist=index(0x57f325c7),rightWrist=index(0x658ac43c);
  for(unsigned i=0;i<c;++i){int j=int(i);bool descendant=false,handChild=false;
   for(unsigned depth=0;depth<c&&j>=0&&j<int(c);++depth){
    if(j!=int(i)&&(j==leftWrist||j==rightWrist)){handChild=true;break;}int next=tree[j].parent;if(next==j)return false;j=next;
   }
   // Keep authored finger/grip and prop attachment locals. Stabilize the
   // shoulders/arms, not the pose that actually holds the current weapon.
   if(handChild)continue;
   j=int(i);
   for(unsigned depth=0;depth<c&&j>=0&&j<int(c);++depth){if(j==u){descendant=true;break;}int next=tree[j].parent;if(next==j)return false;j=next;}
   // The native world-cache functions cover the regular animation joints
   // (71 here), whereas the skeleton name table includes procedural skin
   // helpers (168 here). Only the regular upper branch is editable here.
   if(descendant){if(i>=primary||i==unsigned(lower)||!valid(pose[i]))return false;indices.push_back(i);reference.push_back(pose[i]);}
  }
  for(uint32_t hash:{0x756e4e81u,0x43cd3726u,0x56f87b24u,0x64819adfu,0x57f325c7u,0x658ac43cu}){
   int j=index(hash);if(j<0||std::find(indices.begin(),indices.end(),unsigned(j))==indices.end())return false;
  }
  if(indices.size()<13||indices.size()>128)return false;
  // Anatomical names, not Nathan-specific indices. Additional lowering is
  // optional if a different avatar cannot supply both ordinary leg chains.
  constexpr uint32_t legNames[2][3]={{0x6051b77f,0x9ac23022,0xf273a70c},{0x0d9c305d,0xaf33bec5,0xc00a46f7}};
  legsReady=true;int pelvis=-1;
  for(unsigned h=0;h<2;++h)for(unsigned k=0;k<3;++k){
   const int j=index(legNames[h][k]);
   if(j<0||j>=primary){legsReady=false;continue;}
   legs[h][k]=unsigned(j);
   if(k){if(tree[j].parent!=int(legs[h][k-1]))legsReady=false;}
   else{if(pelvis<0)pelvis=tree[j].parent;else if(tree[j].parent!=pelvis)legsReady=false;}
  }
  if(pelvis<0||pelvis>=primary||tree[pelvis].parent!=lower)legsReady=false;
  if(legsReady)legParent=unsigned(pelvis);
  // Identify the same native head used by the camera. Non-standing posture
  // must be sampled from the evaluated skeleton, never this standing asset.
  int headIndex=index(0x12249e7c);if(headIndex<0)headIndex=index(0x1f67b8a5);
  if(headIndex<0||headIndex>=primary)return false;headJoint=unsigned(headIndex);
  owner=p.handle;generation=p.generation;skeleton=sk;asset=a;names=n;count=c;upper=unsigned(u);this->lower=unsigned(lower);root=pose[r];upperPose=pose[u];
  static std::atomic<unsigned> reports{};if(reports.fetch_add(1)<4)logf("ALPHA upper layout primary=%u full=%u selected=%zu; regular upper joints qualified, procedural helpers excluded",primary,c,indices.size());
  return true;
 }
};
bool normalMove(const NativePlayerSample& p,uintptr_t base){
 const bool gun=!strcmp(p.state,".?AVGunMove@Player@@");
 const bool boxing=!strcmp(p.state,".?AVStrafeMelee@Player@@");
 if(!freeGroundPlayerState(p.state))return false;
 uintptr_t state{},vt{},owner{};unsigned char hurt{};
 return readField(p.player+gameRva(0x4740,0x4a70),state)&&readField(state,vt)&&vt==base+(boxing?gameRva(0x28f1bd0,0x2a3f6b0):gun?gameRva(0x28da3f8,0x2a27780):gameRva(0x28e3368,0x2a30780))&&
  readField(state+8,owner)&&owner==p.player&&(gun||boxing||(readField(state+0x1c5,hurt)&&!hurt))&&
  freeGroundMoveMode(groundMoveModeRva(p.player));
}
bool nativeContract(uintptr_t base){
 const unsigned char refresh[]{0x4c,0x8b,0xdc,0x53,0x55,0x41,0x56,0x48,0x83,0xec,0x60};
 const unsigned char getter[]{0x48,0x89,0x5c,0x24,0x08,0x57,0x48,0x83,0xec,0x20};
 unsigned char a[sizeof(refresh)]{},b[sizeof(getter)]{};
 return readMemory(base+gameRva(0x159ce30,0x1688550),a,sizeof(a))&&!memcmp(a,refresh,sizeof(a))&&
  readMemory(base+gameRva(0x159c550,0x1687c90),b,sizeof(b))&&!memcmp(b,getter,sizeof(b));
}
bool world(uintptr_t base,uintptr_t anim,unsigned index,NativeWorld& out){
 using Get=const NativeWorld*(*)(uintptr_t,unsigned);
 auto ptr=reinterpret_cast<Get>(base+gameRva(0x159c550,0x1687c90))(anim+0x30,index);
 return readMemory(reinterpret_cast<uintptr_t>(ptr),&out,sizeof(out))&&finite(out.position)&&unit(out.rotation);
}
struct PosturePose {
 uintptr_t owner{},skeleton{},asset{};uint32_t generation{};uint64_t epoch{};
 BodyContext body{};NativeLocal upper{};NativeWorld root{};Vec3 head{};
 std::vector<NativeLocal> joints;
};
std::shared_ptr<const PosturePose> nativePosture(const NativePlayerSample& p,const Layout& layout,
 uintptr_t base,uintptr_t anim,uintptr_t locals,uint64_t epoch,const NativeWorld& animatedRoot){
 // Animation jobs can migrate between workers. One immutable posture per
 // owner/epoch prevents worker-local captures from alternating while swimming.
 static std::mutex mutex;static std::shared_ptr<const PosturePose> cached;
 std::lock_guard lock(mutex);
 if(epoch&&cached&&cached->owner==p.handle&&cached->generation==p.generation&&cached->epoch==epoch&&
    cached->skeleton==layout.skeleton&&cached->asset==layout.asset&&cached->body==p.body)return cached;
 if(!p.rootRotationValid)return {};
 const Quat body{p.rootRotation[0],p.rootRotation[1],p.rootRotation[2],p.rootRotation[3]};
 if(!unit(body))return {};
 NativeWorld head{};if(!world(base,anim,layout.headJoint,head))return {};
 auto pose=std::make_shared<PosturePose>();const Vec3 actor{p.root[0],p.root[1],p.root[2]};const auto inv=circlevr::conjugate(body);
 pose->root.position=circlevr::rotate(inv,animatedRoot.position-actor);
 pose->root.rotation=circlevr::normalize(inv*animatedRoot.rotation);
 pose->head=circlevr::rotate(inv,head.position-actor);
 if(stealthGroundMove(p)||freeCoverCrouchOwned(p)){
  // A turn-to-run blend can already be active at the initial capture. Remove
  // its yaw relative to the skeleton reference, retaining crouched pitch and
  // roll. The whole visual root/upper branch uses this same low-pose frame.
  auto delta=circlevr::normalize(pose->root.rotation*circlevr::conjugate(layout.root.rotation));
  const float twistLength=std::hypot(delta.y,delta.w);
  if(twistLength>.0001f){
   const Quat undo{0,-delta.y/twistLength,0,delta.w/twistLength};
   pose->root.rotation=circlevr::normalize(undo*pose->root.rotation);
   pose->root.position=circlevr::rotate(undo,pose->root.position);
   pose->head=circlevr::rotate(undo,pose->head);
  }
 }
 if(freeCoverCrouchOwned(p)){
  // Keep only the native low height, not the side/back displacement of the
  // crawl-entry/turn animation. The visual body stays under the centered eye.
  pose->root.position.x=layout.root.position.x;
  pose->root.position.z=layout.root.position.z;
 }
 for(auto index:layout.indices){NativeLocal local{};
  if(!readMemory(locals+index*sizeof(NativeLocal),&local,sizeof(local))||!valid(local))return {};
  pose->joints.push_back(local);if(index==layout.upper)pose->upper=local;
 }
 pose->owner=p.handle;pose->generation=p.generation;pose->epoch=epoch;pose->body=p.body;
 pose->skeleton=layout.skeleton;pose->asset=layout.asset;
 // Epoch0 is the entering crouch. Follow its lowering each frame, already
 // upright; only cache the settled low pose. Never freeze a standing entry.
 if(!epoch)return pose;
 cached=pose;
 logf("ALPHA upper native posture captured state=%s epoch=%llu root=(%.3f %.3f %.3f) head=(%.3f %.3f %.3f); original bone lengths retained",
  p.state,epoch,pose->root.position.x,pose->root.position.y,pose->root.position.z,pose->head.x,pose->head.y,pose->head.z);
 return cached;
}
}
StandingUpperBodyScope::StandingUpperBodyScope(const NativePlayerSample& p,uintptr_t anim,uintptr_t skeleton,uintptr_t names,unsigned count,bool bothArmsReady){
 if(!bothArmsReady||!alphaSettings().stableUpperBody)return;
 base_=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));static const bool contract=nativeContract(base_);
 circlevr::Pose frame{};Vec3 floorOffset{};bool headAnchored{};uint64_t postureEpoch{};
 const bool posture=p.body==BodyContext::Cover||p.body==BodyContext::Swimming||!strcmp(p.state,".?AVCrouch@Player@@");
 // The native attack/action graph continues running. Only its evaluated
 // upper branch is replaced before the existing tracked-arm solve; root,
 // pelvis and legs, attack selection and event dispatch stay native.
 const bool physicalMelee=physicalMeleePoseActive(p);
 if(!contract)return;
 if((!posture&&!physicalMelee&&!normalMove(p,base_))||
          !firstPersonUpperFrame(p,frame,headAnchored,postureEpoch,&floorOffset))return;
 const auto heading=frame.orientation;
 uintptr_t asset{};if(!readField(anim+0xf8,asset)||!asset||!readField(anim+0x100,locals_)||!locals_)return;
 thread_local Layout layout;
 if(!layout.matches(p,skeleton,asset,names,count)&&!layout.load(p,skeleton,asset,names,count)){
  static std::atomic<unsigned> reports{};if(reports.fetch_add(1)<4)logf("ALPHA upper body skipped: reference layout rejected fullCount=%u asset=%p",count,(void*)asset);return;
 }
 NativeLocal currentRoot{};NativeWorld animatedRoot{};
 if(!readMemory(locals_,&currentRoot,sizeof(currentRoot))||!valid(currentRoot)||!world(base_,anim,0,animatedRoot))return;
 const bool freeCrouch=freeCoverCrouchOwned(p);
 const auto originalRotation=circlevr::normalize(animatedRoot.rotation*circlevr::conjugate(currentRoot.rotation));
 originalRootCarrier_={originalRotation,animatedRoot.position-circlevr::rotate(originalRotation,currentRoot.position)};
 // Counter only the animated root's bob/lean for the upper branch. The root,
 // pelvis and legs keep the complete authored result and collision motion.
 auto native=(postureEpoch||freeCrouch)?nativePosture(p,layout,base_,anim,locals_,postureEpoch,animatedRoot):nullptr;
 if((postureEpoch||freeCrouch)&&!native)return;
 // Manual crouch shares the upright stealth torso, not the bent authored
 // head/shoulder pose. Keep its native low pelvis and compensate the lower
 // branch below: leg animation, collision and gameplay remain native.
 const bool uprightGround=native&&(stealthGroundMove(p)||freeCrouch);
 const auto& upper=native&&!uprightGround?native->upper:layout.upperPose;
 const auto& joints=native&&!uprightGround?native->joints:layout.reference;
 const auto rootRotation=native&&!uprightGround?native->root.rotation:layout.root.rotation;
 auto rootPosition=native?native->root.position:layout.root.position;
 float extraDepth{},requestedDepth{};
 std::array<std::array<NativeLocal,3>,2> legOriginal{},legCorrected{};
 circlevr::Pose footTargets[2]{};
 if(freeCrouch&&native&&layout.legsReady){
  requestedDepth=crouchpose::extraDepth(std::max(0.f,layout.root.position.y-rootPosition.y),alphaSettings().scale);
  if(requestedDepth>.00001f){
   const circlevr::Pose nativeRoot{animatedRoot.rotation,animatedRoot.position};
   const circlevr::Pose stableLow{circlevr::normalize(heading*native->root.rotation),frame.position+circlevr::rotate(heading,rootPosition)};
   const auto rotation=circlevr::normalize(stableLow.orientation*circlevr::conjugate(nativeRoot.orientation));
   auto correctedWorld=[&](const NativeWorld& bone){return circlevr::Pose{circlevr::normalize(rotation*bone.rotation),
    stableLow.position+circlevr::rotate(rotation,bone.position-nativeRoot.position)};};
   NativeWorld pelvis{};bool ready=world(base_,anim,layout.legParent,pelvis);
   const auto parent=correctedWorld(pelvis);
   circlevr::Pose legs[2][3]{};
   for(unsigned h=0;h<2&&ready;++h){
    for(unsigned k=0;k<3&&ready;++k){NativeWorld bone{};
     ready=readMemory(locals_+layout.legs[h][k]*sizeof(NativeLocal),&legOriginal[h][k],sizeof(NativeLocal))&&
      valid(legOriginal[h][k])&&world(base_,anim,layout.legs[h][k],bone);
     if(ready)legs[h][k]=correctedWorld(bone);
    }
   }
   const float depth=ready?crouchpose::commonDepth(legs,requestedDepth):0;
   ready=ready&&depth>.00001f;
   for(unsigned h=0;h<2&&ready;++h){
    circlevr::Pose lowered[3]{};
    if(!crouchpose::lowerLeg(legs[h],{0,-depth,0},circlevr::rotate(heading,{0,0,1}),lowered)){ready=false;break;}
    for(unsigned k=0;k<3;++k){
     legCorrected[h][k]=legOriginal[h][k];
     legCorrected[h][k].rotation=circlevr::normalize(circlevr::conjugate(k?lowered[k-1].orientation:parent.orientation)*lowered[k].orientation);
     if(!valid(legCorrected[h][k]))ready=false;
    }
    footTargets[h]=legs[h][2];
   }
   if(ready){extraDepth=depth;rootPosition.y-=depth;}
  }
 }
 const auto fixedRootRotation=circlevr::normalize(heading*rootRotation);
 const Vec3 actor=headAnchored?frame.position-circlevr::rotate(heading,native->head):frame.position;
 const auto fixedRootPosition=actor+circlevr::rotate(heading,rootPosition);
 const float solvedDepth=std::max(0.f,layout.root.position.y-rootPosition.y);
 const float viewDepth=freeCrouch?firstPersonCrouchViewDepth(p,solvedDepth):solvedDepth;
 const auto wantedUpper=crouchUpperPose({fixedRootRotation,fixedRootPosition},{upper.rotation,upper.position},solvedDepth,viewDepth);
 const auto wantedPosition=wantedUpper.position;
 const auto wantedRotation=circlevr::normalize(wantedUpper.orientation);
 const bool stableGroundRoot=uprightGround;
 const bool translateFloor=circlevr::length(floorOffset)>.000001f;
 // Standing also needs persistent locals. A translated carrier passed only
 // to Refresh is lost when later native arm/skin evaluation rebuilds root0.
 // Crouch already encodes its full visual root; standing keeps the native
 // animated root orientation and leg motion, adding ONLY the shared floor Y.
 const bool persistentFloor=translateFloor&&!stableGroundRoot;
 NativeLocal compensated=upper;
 if(freeCrouch){
  // Persist the stabilized chest in the evaluated root's local frame. The
  // pelvis/feet may adapt to each step; shoulders, eye and hands must not.
  compensated.position=circlevr::rotate(circlevr::conjugate(fixedRootRotation),wantedPosition-fixedRootPosition);
 }
 auto inv=circlevr::conjugate(animatedRoot.rotation);
 if(!stableGroundRoot){
  // The floor correction translates the WHOLE visual skeleton. Subtract it
  // here as well, or the upper branch receives it twice and stretches the waist.
  compensated.position=circlevr::rotate(inv,wantedPosition-animatedRoot.position-floorOffset);
  compensated.rotation=circlevr::normalize(inv*wantedRotation);
 }
 NativeLocal originalUpper{};
 if(!readMemory(locals_+layout.upper*sizeof(NativeLocal),&originalUpper,sizeof(originalUpper))||!valid(originalUpper))return;
 const float separation=circlevr::length(compensated.position-originalUpper.position);
 // The previous standing-head alignment displaced a swimmer's waist by1m.
 // Only small native-root bob compensation is admissible in a captured pose.
 if(!valid(compensated)||separation>(native?.15f:.75f)+(freeCrouch?std::abs(solvedDepth-viewDepth):0.f)){
  static std::atomic<uint64_t> next{};const auto now=GetTickCount64();auto due=next.load();
  if(now>=due&&next.compare_exchange_strong(due,now+3000))logf("ALPHA upper body skipped: posture=%d waistDisplacement=%.4f; native body retained",bool(native),separation);
  return;
 }
 saved_.reserve(layout.indices.size()+8);
 NativeLocal visualRoot=currentRoot;
 NativeLocal visualLower{};
 NativeWorld expectedLower{};
 if(persistentFloor){
  Saved rootSaved{};rootSaved.index=0;memcpy(&rootSaved.pose,&currentRoot,sizeof(currentRoot));
  const auto local=encodeVisualRoot(originalRootCarrier_,{animatedRoot.rotation,animatedRoot.position+floorOffset});
  visualRoot.position=local.position;visualRoot.rotation=local.orientation;
  if(!valid(visualRoot))return;
  saved_.push_back(rootSaved);
 }
 if(stableGroundRoot){
  visualRoot.position=rootPosition;visualRoot.rotation=rootRotation;
  if(!valid(visualRoot)||circlevr::length(visualRoot.position-layout.root.position)>.65f+extraDepth)return;
  Saved rootSaved{};rootSaved.index=0;memcpy(&rootSaved.pose,&currentRoot,sizeof(currentRoot));
  saved_.push_back(rootSaved);
  // Compensate the lower branch for the restored upright root orientation.
  // Its low-pose WORLD orientation/height stays the same as the previous
  // stabilized low-pose frame. Preserve every leg/foot joint animation.
  Saved lowerSaved{};lowerSaved.index=layout.lower;
  if(!readMemory(locals_+layout.lower*sizeof(LocalPose),&lowerSaved.pose,sizeof(LocalPose))){saved_.clear();return;}
  memcpy(&visualLower,&lowerSaved.pose,sizeof(visualLower));
  if(!valid(visualLower)){saved_.clear();return;}
  const auto lowRootRotation=circlevr::normalize(heading*native->root.rotation);
  expectedLower.position=fixedRootPosition+circlevr::rotate(lowRootRotation,visualLower.position);
  expectedLower.rotation=circlevr::normalize(lowRootRotation*visualLower.rotation);
  const auto lowerCorrection=circlevr::normalize(circlevr::conjugate(rootRotation)*native->root.rotation);
  visualLower.position=circlevr::rotate(lowerCorrection,visualLower.position);
  visualLower.rotation=circlevr::normalize(lowerCorrection*visualLower.rotation);
  saved_.push_back(lowerSaved);
  if(freeCrouch){
   // Encode yaw/translation in the actual local root, so later native cache
   // invalidation/skin evaluation cannot restore the crawl-animation heading.
   const auto local=encodeVisualRoot(originalRootCarrier_,{fixedRootRotation,fixedRootPosition});
   visualRoot.position=local.position;visualRoot.rotation=local.orientation;
   if(!valid(visualRoot)){saved_.clear();return;}
  }
 }
 for(unsigned index:layout.indices){Saved s{};s.index=index;
  if(!readMemory(locals_+index*sizeof(LocalPose),&s.pose,sizeof(s.pose))||!unit(s.pose.rotation)||!finite(s.pose.position)){saved_.clear();return;}
  saved_.push_back(s);
 }
 if(extraDepth>0)for(unsigned h=0;h<2;++h)for(unsigned k=0;k<3;++k){
  Saved s{};s.index=layout.legs[h][k];memcpy(&s.pose,&legOriginal[h][k],sizeof(s.pose));saved_.push_back(s);
 }
 // Recover the actual native carrier from this evaluated root. This retains
 // parent motion and original leg animation; no actor/collision write occurs.
 anim_=anim;upper_=layout.upper;active_=true;stableRoot_=stableGroundRoot||translateFloor;
 rootCarrier_=stableGroundRoot&&!freeCrouch?circlevr::Pose{heading,actor}:originalRootCarrier_;
 if(stableGroundRoot||persistentFloor)
  memcpy(reinterpret_cast<void*>(locals_),&visualRoot,sizeof(visualRoot));
 if(stableGroundRoot){
  memcpy(reinterpret_cast<void*>(locals_+layout.lower*sizeof(LocalPose)),&visualLower,sizeof(visualLower));
 }
 for(size_t i=0;i<layout.indices.size();++i){auto index=layout.indices[i];
  const auto& pose=index==upper_?compensated:joints[i];
  memcpy(reinterpret_cast<void*>(locals_+index*sizeof(LocalPose)),&pose,sizeof(pose));
 }
 if(extraDepth>0)for(unsigned h=0;h<2;++h)for(unsigned k=0;k<3;++k)
  memcpy(reinterpret_cast<void*>(locals_+layout.legs[h][k]*sizeof(LocalPose)),&legCorrected[h][k],sizeof(NativeLocal));
 refresh();NativeWorld applied{};const bool evaluated=world(base_,anim_,upper_,applied);
 const float error=circlevr::length(applied.position-wantedPosition);
 const float alignment=std::abs(applied.rotation.x*wantedRotation.x+applied.rotation.y*wantedRotation.y+applied.rotation.z*wantedRotation.z+applied.rotation.w*wantedRotation.w);
 NativeWorld rootApplied{},lowerApplied{};
 const auto expectedRootPosition=stableGroundRoot?fixedRootPosition:animatedRoot.position+floorOffset;
 const auto expectedRootRotation=stableGroundRoot?fixedRootRotation:animatedRoot.rotation;
 const bool rootValid=!stableRoot_||(world(base_,anim_,0,rootApplied)&&
  circlevr::length(rootApplied.position-expectedRootPosition)<.001f&&
  std::abs(rootApplied.rotation.x*expectedRootRotation.x+rootApplied.rotation.y*expectedRootRotation.y+
   rootApplied.rotation.z*expectedRootRotation.z+rootApplied.rotation.w*expectedRootRotation.w)>.999f);
 const bool lowerValid=!stableGroundRoot||(world(base_,anim_,layout.lower,lowerApplied)&&
  circlevr::length(lowerApplied.position-expectedLower.position)<.001f&&
  std::abs(lowerApplied.rotation.x*expectedLower.rotation.x+lowerApplied.rotation.y*expectedLower.rotation.y+
   lowerApplied.rotation.z*expectedLower.rotation.z+lowerApplied.rotation.w*expectedLower.rotation.w)>.999f);
 bool feetValid=true;float footError{};
 if(extraDepth>0)for(unsigned h=0;h<2;++h){NativeWorld foot{};
  const bool found=world(base_,anim_,layout.legs[h][2],foot);
  footError=std::max(footError,circlevr::length(foot.position-footTargets[h].position));
  const auto a=foot.rotation,b=footTargets[h].orientation;
  feetValid=feetValid&&found&&crouchpose::footPositionValid(footError,alphaSettings().scale)&&std::abs(a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w)>.999f;
 }
 if(!evaluated||error>.001f||alignment<.999f||!rootValid||!lowerValid||!feetValid){
  static std::atomic<uint64_t> reports{},nextReport{};const auto total=reports.fetch_add(1)+1,now=GetTickCount64();auto due=nextReport.load();
  if(total<=4||(now>=due&&nextReport.compare_exchange_strong(due,now+2000)))logf("ALPHA upper body rolled back total=%llu: evaluated=%d positionError=%.6f rotationDot=%.6f rootValid=%d lowerValid=%d feetValid=%d footError=%.6f",total,evaluated,error,alignment,rootValid,lowerValid,feetValid,footError);rollback();return;
 }
 crouch_=freeCrouch;crouchDepth_=viewDepth;
 static std::atomic<uint64_t> next{};auto n=next.load();auto now=GetTickCount64();
 if(now>=n&&next.compare_exchange_strong(n,now+3000))
  logf("ALPHA stable upper body state=%s nativePosture=%d headAnchored=%d stableVisualRoot=%d uprightGround=%d persistentFloor=%d physicalMelee=%d joints=%zu owner=%p generation=%u upper=%u positionError=%.6f rootCompensation=%.4f floorOffset=(%.4f %.4f %.4f); shared eye/body/hand floor, native leg animation and collision retained",
   p.state,bool(native),headAnchored,stableRoot_,uprightGround,persistentFloor,physicalMelee,saved_.size(),(void*)p.player,p.generation,upper_,circlevr::length(applied.position-wantedPosition),separation,floorOffset.x,floorOffset.y,floorOffset.z);
 if(freeCrouch){
  static std::atomic<uint64_t> nextCarrier{};auto due=nextCarrier.load();
  if(now>=due&&nextCarrier.compare_exchange_strong(due,now+2000)){
   const auto nativeForward=circlevr::rotate(originalRootCarrier_.orientation,{0,0,1});
   const auto rootForward=circlevr::rotate(circlevr::conjugate(layout.root.rotation),{0,0,1});
   const auto requested=circlevr::rotate(fixedRootRotation,rootForward);
   const auto encoded=circlevr::compose(originalRootCarrier_,{visualRoot.rotation,visualRoot.position});
   const auto rebuilt=circlevr::rotate(encoded.orientation,rootForward);
   logf("ALPHA crouch persistent carrier epoch=%llu native=(%.3f %.3f) wanted=(%.3f %.3f) rebuilt=(%.3f %.3f) center=(%.3f %.3f) height=%.3f extraDepth=%.3fm requestedDepth=%.3fm footError=%.6f solvedDepth=%.4f viewDepth=%.4f chestShift=%.4f; stable view/upper, native feet and persistent root",
    postureEpoch,nativeForward.x,nativeForward.z,requested.x,requested.z,rebuilt.x,rebuilt.z,rootPosition.x,rootPosition.z,rootPosition.y,extraDepth/alphaSettings().scale,requestedDepth/alphaSettings().scale,footError,solvedDepth,viewDepth,solvedDepth-viewDepth);
  }
 }
}
void StandingUpperBodyScope::refresh(){
 // Native JointSet::End calls this same subtree cache propagation. For a
 // non-root joint the carrier pose is unused; every descendant keeps its
 // own local pose. Stealth/floor translation refresh root0 with its carrier;
 // this native routine bounds traversal to regular animation joints.
 NativeWorld carrier{};carrier.w=1;carrier.rotation.w=1;
 if(stableRoot_){carrier.position=rootCarrier_.position;carrier.rotation=rootCarrier_.orientation;}
 using Refresh=void(*)(uintptr_t,const NativeWorld*,unsigned);
 reinterpret_cast<Refresh>(base_+gameRva(0x159ce30,0x1688550))(anim_+0x30,&carrier,stableRoot_?0:upper_);
}
void StandingUpperBodyScope::rollback(){if(!active_)return;
 for(const auto& s:saved_)memcpy(reinterpret_cast<void*>(locals_+s.index*sizeof(LocalPose)),&s.pose,sizeof(s.pose));
 if(stableRoot_)rootCarrier_=originalRootCarrier_;
 refresh();active_=false;
}
StandingUpperBodyScope::~StandingUpperBodyScope(){rollback();}
}
