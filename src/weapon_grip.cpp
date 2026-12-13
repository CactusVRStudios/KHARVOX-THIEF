#include "weapon_grip.hpp"
#include "camera_hook.hpp"
#include "native_reload_part.hpp"
#include "manual_reload.hpp"
#include "manual_cocking.hpp"
#include "combat_control.hpp"
#include "first_person.hpp"
#include "finger_gesture.hpp"
#include "finger_pose_policy.hpp"
#include "pistol_grip_reference.hpp"
#include "legacy_gun_models.hpp"
#include "deferred_pose_replay.hpp"
#include <safetyhook.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <functional>
#include <vector>
#include <string_view>

namespace thief {namespace {
using circlevr::Vec3;using circlevr::Quat;
struct alignas(16) Local {float scale[4];Quat rotation;Vec3 position;float padding;};
struct alignas(16) World {Vec3 position;float w;Quat rotation;};
struct Matrix {float m[3][4]{};};
// Opt-in readback of the native output command and its eventual mesh binding.
// Key by the output buffer, never by a worker thread: native fibers migrate.
bool fingerUploadAuditEnabled{};
struct FingerUploadAudit {
 uintptr_t anim{},cpu{},upload{};unsigned count{},total{};
 std::array<unsigned,80> indices{};std::array<Matrix,80> expected{};
};
std::mutex fingerPreparationMutex;
std::array<FingerUploadAudit,64> fingerPreparations{};
unsigned nextFingerPreparation{};uint64_t fingerAuditSequence{};
FingerUploadAudit* findFingerPreparation(uintptr_t upload,uintptr_t anim){
 for(auto& a:fingerPreparations)if(a.count&&a.upload==upload&&a.anim==anim)return &a;
 return nullptr;
}
float fingerUploadDifference(uintptr_t buffer,const FingerUploadAudit& audit){
 if(!buffer)return -1;
 float error{};
 for(unsigned i=0;i<audit.count;++i){Matrix got{};
  if(!readMemory(buffer+audit.indices[i]*sizeof(Matrix),&got,sizeof(got)))return -2;
  for(unsigned r=0;r<3;++r)for(unsigned c=0;c<4;++c)
   error=std::max(error,std::abs(got.m[r][c]-audit.expected[i].m[r][c]));
 }
 return error;
}
void auditFingerBinding(safetyhook::Context& c){
 if(!fingerUploadAuditEnabled)return;
 uintptr_t current{},cpu{},previous{},remap{};uint32_t count{};
 readField(c.rdi+0x78,current);readField(c.rdi+0x80,cpu);readField(c.rdi+0x88,previous);
 readField(c.rdi+0x260,remap);readField(c.rdi+0x30,count);
 std::lock_guard lock(fingerPreparationMutex);auto* record=findFingerPreparation(current,c.r14);
 if(!record||fingerAuditSequence++%256)return;auto& a=*record;
 const bool full=!remap&&count==a.total;
 logf("ALPHA finger audit binding instance=%p current=%p cpu=%p previous=%p bones=%u remap=%p full=%d errors=(%.6f %.6f)",
  (void*)c.rdi,(void*)current,(void*)cpu,(void*)previous,count,(void*)remap,full,
  full?fingerUploadDifference(current,a):-3.f,full?fingerUploadDifference(cpu,a):-3.f);
}
struct Tree {int tag,parent,child,sibling;};
static_assert(sizeof(Local)==48&&sizeof(Matrix)==48);
uintptr_t base{};bool installed{},fingerOutputInstalled{};
bool valid(const Local& p){
 const float n=p.rotation.x*p.rotation.x+p.rotation.y*p.rotation.y+p.rotation.z*p.rotation.z+p.rotation.w*p.rotation.w;
 // This also validates the reference hierarchy, whose native root is1.088m
 // above the origin. Prop calibration has its own much narrower bounds.
 return std::isfinite(n)&&std::abs(n-1)<.01f&&std::isfinite(circlevr::length(p.position))&&circlevr::length(p.position)<4&&
  std::abs(p.scale[0]-1)<.001f&&std::abs(p.scale[1]-1)<.001f&&std::abs(p.scale[2]-1)<.001f;
}
bool valid(const Matrix& a){
 for(auto& row:a.m)for(float v:row)if(!std::isfinite(v)||std::abs(v)>10000)return false;
 for(unsigned i=0;i<3;++i){float n{};for(unsigned j=0;j<3;++j)n+=a.m[i][j]*a.m[i][j];if(n<.5f||n>1.5f)return false;}
 return true;
}
Matrix multiply(const Matrix& a,const Matrix& b){
 Matrix r;for(unsigned i=0;i<3;++i)for(unsigned j=0;j<4;++j){
  r.m[i][j]=j==3?a.m[i][3]:0;for(unsigned k=0;k<3;++k)r.m[i][j]+=a.m[i][k]*b.m[k][j];
 }return r;
}
bool inverse(const Matrix& a,Matrix& out){
 if(!valid(a))return false;
 const auto& m=a.m;
 const float det=m[0][0]*(m[1][1]*m[2][2]-m[1][2]*m[2][1])-m[0][1]*(m[1][0]*m[2][2]-m[1][2]*m[2][0])+m[0][2]*(m[1][0]*m[2][1]-m[1][1]*m[2][0]);
 if(!std::isfinite(det)||std::abs(det)<.5f||std::abs(det)>1.5f)return false;
 for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j){
  const unsigned r1=(j+1)%3,r2=(j+2)%3,c1=(i+1)%3,c2=(i+2)%3;
  out.m[i][j]=(m[r1][c1]*m[r2][c2]-m[r1][c2]*m[r2][c1])/det;
 }
 for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j)out.m[i][3]-=out.m[i][j]*m[j][3];
 return valid(out);
}
Matrix transform(const Local& p){
 Matrix m;const auto x=circlevr::rotate(p.rotation,{1,0,0}),y=circlevr::rotate(p.rotation,{0,1,0}),z=circlevr::rotate(p.rotation,{0,0,1});
 m.m[0][0]=x.x;m.m[1][0]=x.y;m.m[2][0]=x.z;m.m[0][1]=y.x;m.m[1][1]=y.y;m.m[2][1]=y.z;m.m[0][2]=z.x;m.m[1][2]=z.y;m.m[2][2]=z.z;
 m.m[0][3]=p.position.x;m.m[1][3]=p.position.y;m.m[2][3]=p.position.z;return m;
}
struct Finger {
 unsigned index,hand,partner{};Matrix bind{},inverseBind{};
 Local reference{};int parent{-1};float curl{-1};bool middle{},gestureBone{};
 uint32_t nameHash{};
};
struct Profile {
 uintptr_t weapon{},handle{};uint32_t generation{};Local prop{};
 std::vector<Matrix> fingers;bool ready{},mirroredSource{};uint64_t stableSince{};
 Local palms[2]{};circlevr::Pose supportCandidate{},support{},primaryToWeapon{};
 uint64_t supportSince{},supportLast{};bool supportReady{};
 Local propCandidate{};bool candidateMirrored{};uint64_t propSince{},propLast{};
 Local supportProp{};circlevr::Pose aimedCandidate{};uint64_t aimedSince{},aimedLast{};bool aimedSupport{};
 std::vector<Matrix> supportFingers;bool aimedMirroredSource{},keepLeftGrip{};
 Local primaryPalm{},primaryProp{};bool primaryReady{};
 bool referenceSupport{},referencePrimary{},primaryAuthored{};
};
struct FingerJob {
 uintptr_t record{},command{},cpu{},upload{};
 FingerGestureSample gesture{};
};
struct State {
 uintptr_t player{},handle{},anim{},skeleton{},asset{},names{};uint32_t generation{};unsigned total{},primary{};
 unsigned palm[2]{},prop[2]{},wrist[2]{};std::vector<Finger> fingers;std::vector<Profile> profiles;
 Matrix palmBind[2]{},palmInverseBind[2]{};bool mirrorQualified{};
 bool gestureQualified{},gestureFrame{};std::array<bool,2> gestureHands{};
 uintptr_t currentWeapon{},weaponHandle{};uint32_t weaponGeneration{};uint64_t updated{},lastCover{},captureAfter{};
 bool capture{},apply{},armsApplied{},supportHeld{},captureSupport{};
 unsigned primarySide{1};
 bool primaryHeld{};std::array<bool,2> gripHands{};
 unsigned loadStep{};int rejectedJoint{-1};
 unsigned fingerSegment{32},fingerFirst{};
 std::array<FingerJob,4> fingerJobs{};
 unsigned nextFingerJob{};
 Local referencePalms[2]{},referenceWrists[2]{};
 bool matches(const NativePlayerSample& p,uintptr_t a,uintptr_t s,uintptr_t assetPointer)const{
  return handle==p.handle&&generation==p.generation&&skeleton==s&&asset==assetPointer;
 }
 bool load(const NativePlayerSample& p,uintptr_t a,uintptr_t s,uintptr_t ap){
  *this={};loadStep=1;uint16_t assetTotal{},nativePrimary{};uint32_t section{},treeOffset{},definition{};
  if(!readField(s+0x34,total)||total<64||total>2048||!readField(ap+0x10,assetTotal)||assetTotal!=total||
     !readField(s+0x58,names)||!names||!readField(ap+0x2c,definition)||definition>0x1000000||!definition||
     !readField(ap+definition+0x12,nativePrimary)||nativePrimary<32||nativePrimary>total||
     !readField(ap+0x3c,section)||!section||section>0x1000000||!readField(ap+section+0x14,treeOffset)||!treeOffset||treeOffset>0x1000000)return false;
  primary=nativePrimary;
  loadStep=2;
  std::vector<std::array<uint32_t,4>> labels(total);std::vector<Tree> tree(total);
  if(!readMemory(names,labels.data(),total*16)||!readMemory(ap+section+treeOffset,tree.data(),total*sizeof(Tree)))return false;
  auto find=[&](uint32_t hash){for(unsigned i=0;i<total;++i)if(labels[i][0]==hash)return i;return total;};
  palm[0]=find(0x81dc7b7e);palm[1]=find(0xb42df599);prop[0]=find(0xa7479ec2);prop[1]=find(0x05fc3888);
  if(palm[0]>=primary||palm[1]>=primary||prop[0]>=primary||prop[1]>=primary||
     tree[prop[0]].parent!=int(palm[0])||tree[prop[1]].parent!=int(palm[1]))return false;
  if(tree[palm[0]].parent!=int(find(0x57f325c7))||tree[palm[1]].parent!=int(find(0x658ac43c)))return false;
  wrist[0]=unsigned(tree[palm[0]].parent);wrist[1]=unsigned(tree[palm[1]].parent);
  // Full rig names include the later finger segment. The regular CPU joint
  // cache only holds primary joints; never pass a finger index to159ce30.
  for(unsigned i=0;i<total;++i){if(i==prop[0]||i==prop[1])continue;int parent=tree[i].parent;
   for(unsigned depth=0;depth<total&&parent>=0&&parent<int(total);++depth){
    if(parent==int(palm[0])||parent==int(palm[1])){fingers.push_back({i,unsigned(parent==int(palm[1]))});break;}
    const auto next=tree[parent].parent;if(next==parent)return false;parent=next;
   }
  }
  unsigned counts[2]{};for(const auto& f:fingers)++counts[f.hand];
  if(counts[0]<14||counts[1]<14||counts[0]>40||counts[1]>40)return false;
  loadStep=3;
  // Reference locals omit procedural joints (tree flag0x40000000). The
  // full name index cannot be used as a reference-pose offset: fingers are
  // in segment2, after two procedural segments. Validate this compact map.
  uint16_t stored{};uint32_t poseOffset{};
  if(!readField(ap+0x12,stored)||!stored||stored>total||!readField(ap+0x20,poseOffset)||!poseOffset||poseOffset>0x1000000)return false;
  std::vector<Local> pose(stored);std::vector<int> compact(total,-1);unsigned next{};
  if(!readMemory(ap+poseOffset,pose.data(),pose.size()*sizeof(Local)))return false;
  for(unsigned i=0;i<total;++i)if(!(uint32_t(tree[i].tag)&0x40000000))compact[i]=int(next++);
  if(next!=stored)return false;
  loadStep=4;
  std::vector<Matrix> reference(total);std::vector<unsigned char> visited(total);
  std::function<bool(unsigned)> build=[&](unsigned i){
   if(i>=total||compact[i]<0||unsigned(compact[i])>=stored||visited[i]==1)return false;
   if(visited[i]==2)return true;visited[i]=1;
   const auto& local=pose[compact[i]];if(!valid(local)){rejectedJoint=int(i);return false;}
   auto m=transform(local);const int parent=tree[i].parent;
   if(parent>=0){if(!build(unsigned(parent)))return false;m=multiply(reference[parent],m);}
   if(!valid(m))return false;reference[i]=m;visited[i]=2;return true;
  };
  for(unsigned h=0;h<2;++h){if(!build(palm[h]))return false;palmBind[h]=reference[palm[h]];if(!inverse(palmBind[h],palmInverseBind[h]))return false;}
  std::vector<std::array<char,64>> fingerNames(fingers.size());
  for(size_t i=0;i<fingers.size();++i){auto& f=fingers[i];uintptr_t text{};
   if(!build(f.index)||!readField(names+f.index*16+8,text)||!readMemory(text,fingerNames[i].data(),64)||!memchr(fingerNames[i].data(),0,64))return false;
   f.bind=reference[f.index];if(!inverse(f.bind,f.inverseBind))return false;
  }
  mirrorQualified=true;
  // The aimed-wrist conversion uses the same anatomical mirror contract,
  // so validate wrists and palms as well as the finger descendants below.
  for(const auto pair:{std::array<unsigned,2>{wrist[0],wrist[1]},std::array<unsigned,2>{palm[0],palm[1]}}){
   if(compact[pair[0]]<0||compact[pair[1]]<0){mirrorQualified=false;continue;}
   const auto& a=pose[compact[pair[0]]];const auto& b=pose[compact[pair[1]]];
   const float dot=std::abs(a.rotation.x*b.rotation.x+a.rotation.y*b.rotation.y+a.rotation.z*b.rotation.z+a.rotation.w*b.rotation.w);
   if(dot<.995f||circlevr::length(a.position+b.position)>.001f)mirrorQualified=false;
  }
  for(unsigned h=0;h<2;++h){
   if(compact[palm[h]]<0||compact[wrist[h]]<0)return false;
   referencePalms[h]=pose[compact[palm[h]]];referenceWrists[h]=pose[compact[wrist[h]]];
  }
  gestureQualified=true;
  loadStep=5;
  for(size_t i=0;i<fingers.size();++i){auto& f=fingers[i];bool matched=false;
   for(size_t j=0;j<fingers.size();++j)if(fingers[j].hand!=f.hand&&!strcmp(fingerNames[i].data()+1,fingerNames[j].data()+1)){
    f.partner=unsigned(j);matched=true;
    const auto& a=pose[compact[f.index]];const auto& b=pose[compact[fingers[j].index]];
    const float dot=std::abs(a.rotation.x*b.rotation.x+a.rotation.y*b.rotation.y+a.rotation.z*b.rotation.z+a.rotation.w*b.rotation.w);
    if(dot<.995f||circlevr::length(a.position+b.position)>.001f)mirrorQualified=false;
    break;
   }
   if(!matched)return false;
   f.reference=pose[compact[f.index]];
   f.nameHash=labels[f.index][0];
   const int parent=tree[f.index].parent;
   if(parent!=int(palm[f.hand])){
    for(size_t j=0;j<i;++j)if(fingers[j].index==unsigned(parent))f.parent=int(j);
    if(f.parent<0)gestureQualified=false;
   }
   // Retain this character's own finger lengths and metacarpal basis.
   // Circle's trigger-driven curl policy uses a different rig: Uncharted
   // closes its fingers around positive local X (verified native grip).
   const std::string_view name(fingerNames[i].data()+2);
   f.middle=name.starts_with("middle");
   if(name=="pinkya"||name=="thumba"||name=="ring_metacarpal"||name=="middle_metacarpal"||name=="index_metacarpal")f.gestureBone=true;
   else if(name=="thumbb"||name=="thumbc"){f.curl=name=="thumbb"?.70f:.65f;f.gestureBone=true;}
   else for(auto prefix:{std::string_view("pinky"),std::string_view("ring"),std::string_view("middle"),std::string_view("index")}){
    if(name.size()!=prefix.size()+1||!name.starts_with(prefix))continue;
    const int joint=int(name.back())-(prefix=="pinky"?'b':'a');
    if(joint>=0&&joint<3){constexpr float curl[]{1.25f,1.65f,1.10f};f.curl=curl[joint];f.gestureBone=true;}
   }
   gestureQualified=gestureQualified&&f.gestureBone;
  }
  player=p.player;handle=p.handle;generation=p.generation;anim=a;skeleton=s;asset=ap;
  // Cassie's render LOD can omit the complete secondary finger segment.
  // Match her rig and the actual contiguous range of named palm descendants.
  constexpr char cassie[]="skel.cassie-base";
  char rigName[sizeof(cassie)]{};uintptr_t name{},rigAsset{};uint8_t segments{};
  if(gestureQualified&&!fingers.empty()&&readField(s,name)&&readMemory(name,rigName,sizeof(rigName))&&
     !memcmp(rigName,cassie,sizeof(cassie))&&readField(s+0x40,rigAsset)&&rigAsset==ap&&
     readField(ap+0x16,segments)&&segments<=32){
   for(unsigned i=0;i<segments;++i){
    const auto desc=ap+definition+i*32;uint16_t first{},count{};
    if(!readField(desc,first)||!readField(desc+16,count)||count!=fingers.size()||
       first!=fingers.front().index||first+count-1!=fingers.back().index)continue;
    fingerSegment=i;fingerFirst=first;break;
   }
  }
  logf("ALPHA weapon grip layout owner=%p total=%u primary=%u fingers=%u/%u mirror=%d; compact reference mapped by native procedural flags",(void*)player,total,primary,counts[0],counts[1],mirrorQualified);
  return true;
 }
 Profile* profile(){for(auto& p:profiles)if(p.handle==weaponHandle&&p.generation==weaponGeneration){
  if(p.weapon!=currentWeapon){static unsigned reports{};if(reports++<24)
   logf("ALPHA grip relocation retained handle=%p generation=%u old=%p new=%p aimed=%d",(void*)p.handle,p.generation,(void*)p.weapon,(void*)currentWeapon,p.aimedSupport);
   p.weapon=currentWeapon;
  }return &p;
 }return nullptr;}
};
std::mutex mutex;State state;
std::atomic<uintptr_t> scheduledFingerAnim{};
void syncReferencePrimary(Profile& p,unsigned side=1){
 // A reference support is fitted around the primary contact, not an
 // independent aimed calibration. Never keep a stale copy after recapture.
 if(!p.referenceSupport||!p.primaryReady)return;
 p.palms[side]=p.primaryPalm;p.supportProp=p.primaryProp;
 p.primaryToWeapon=circlevr::compose(circlevr::Pose{p.palms[side].rotation,p.palms[side].position},circlevr::Pose{p.supportProp.rotation,p.supportProp.position});
}
// The F90's grip locator is 20.6 cm from Chloe's palm in native aim. A
// generic short-prop calibration can only succeed in some animation poses.
// Seed the model binding from the actual aimed prop rotations. Translation
// comes from the two mesh contacts and the current avatar's wrist-to-palm rig.
bool bindLegacyGrip(const LegacyGripFit& fit,const State& rig,Profile& p,unsigned main){
 if(main>1||!rig.mirrorQualified||!valid(rig.referencePalms[0])||!valid(rig.referencePalms[1]))return false;
 const unsigned off=1-main;
 Quat rear=circlevr::normalize({.787505f,.579746f,-.190889f,-.085389f});
 Quat front=circlevr::normalize({-.238738f,.299782f,.703381f,.598657f});
 if(main==0){const Quat mirror{-1,0,0,0};rear=rear*mirror;front=front*mirror;}
 p.palms[0]=rig.referencePalms[0];p.palms[1]=rig.referencePalms[1];
 const auto gun=fit.palmToGun({rear,{}},main);
 const auto& rearPalm=p.palms[main];const auto& frontPalm=p.palms[off];
 p.primaryToWeapon=circlevr::compose({rearPalm.rotation,rearPalm.position},gun);
 const auto frontToGun=circlevr::normalize(frontPalm.rotation*front);
 const auto wrists=circlevr::normalize(p.primaryToWeapon.orientation*circlevr::conjugate(frontToGun));
 p.support=fit.supportWrists({wrists,{}},p.primaryToWeapon,frontPalm.position,off);
 p.primaryPalm=rearPalm;p.primaryProp={{1,1,1,0},rear,gun.position,0};
 p.supportProp=p.primaryProp;p.primaryReady=p.supportReady=true;
 return true;
}
bool bootstrapPistolSupport(State& s,Profile& p,unsigned side=1){
 // Crouch lacks an aimed wrist pair; standing also needs time to enter the
 // native aim graph. The verified reference gives the first grab immediate
 // contact in either state, without learning from our own tracked IK.
 // Fit a confirmed native pistol grip to this rig until this weapon can
 // provide a real aimed pair. Other weapon classes keep their own locators.
 if(!s.mirrorQualified||!s.gestureQualified||p.aimedSupport||p.referenceSupport||
    s.fingers.size()!=pistolreference::fingers.size())return false;
 auto sameBasis=[](Quat a,Quat b){return std::abs(a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w)>.999f;};
 for(unsigned h=0;h<2;++h)if(!valid(s.referencePalms[h])||!valid(s.referenceWrists[h])||
    !sameBasis(s.referencePalms[h].rotation,pistolreference::palmReference[h])||
    !sameBasis(s.referenceWrists[h].rotation,pistolreference::wristReference[h]))return false;
 const float handSize=circlevr::length(s.referencePalms[side].position);
 if(handSize<.035f||handSize>.10f)return false;
 std::vector<Matrix> relative(s.fingers.size()),skinned(s.fingers.size());
 for(size_t i=0;i<s.fingers.size();++i){const auto& f=s.fingers[i];
  const auto& referenceFinger=side?f:s.fingers[f.partner];
  const auto seed=std::find_if(pistolreference::fingers.begin(),pistolreference::fingers.end(),
   [&](const auto& v){return v.hash==referenceFinger.nameHash&&v.hand==referenceFinger.hand;});
  if(seed==pistolreference::fingers.end()||!sameBasis(f.reference.rotation,seed->reference)||
     f.parent>=int(i)||f.parent< -1||f.hand>1||!valid(f.reference))return false;
  auto local=f.reference;local.rotation=seed->pose;relative[i]=transform(local);
  if(f.parent>=0)relative[i]=multiply(relative[f.parent],relative[i]);
  skinned[i]=multiply(multiply(s.palmBind[f.hand],relative[i]),f.inverseBind);
  if(!valid(skinned[i]))return false;
 }
 for(unsigned h=0;h<2;++h){p.palms[h]=s.referencePalms[h];p.palms[h].rotation=pistolreference::palm[side?h:1-h];}
 p.support={pistolreference::wrist,pistolreference::wristInPalmLengths*(side?handSize:-handSize)};
 // Native Crouch supplies an idle/draw prop even in mode4. Two independent
 // successful native pistol captures agree on this contact. Bootstrap the
 // whole grip, not correct fingers around an idle prop. A settled native
 // per-weapon calibration always takes precedence over this reference.
 if(!p.primaryAuthored){
  p.primaryPalm=p.palms[side];p.primaryProp=p.primaryPalm;
  p.primaryProp.rotation=pistolreference::primaryProp;
  p.primaryProp.position=pistolreference::primaryPropInPalmLengths*handSize;
  if(!side){p.primaryProp.position=p.primaryProp.position*-1.f;p.primaryProp.rotation=circlevr::normalize(p.primaryProp.rotation*Quat{1,0,0,0});}
  p.primaryProp.padding=0;p.primaryReady=p.referencePrimary=true;
  p.prop=p.primaryProp;p.mirroredSource=false;p.fingers=skinned;p.ready=true;
 }
 p.supportProp=p.primaryProp;
 p.primaryToWeapon=circlevr::compose(circlevr::Pose{p.palms[side].rotation,p.palms[side].position},circlevr::Pose{p.supportProp.rotation,p.supportProp.position});
 p.supportFingers=std::move(skinned);p.supportReady=p.referenceSupport=true;
 logf("ALPHA cold pistol support fitted weapon=%p handSize=%.4f; rig-scaled native reference primary=%d, awaiting independent authored calibration",(void*)p.weapon,handSize,p.referencePrimary);
 return true;
}
bool ensureLayout(const NativePlayerSample& p,uintptr_t anim,uintptr_t skeleton,uintptr_t asset){
 if(state.matches(p,anim,skeleton,asset)){
  state.player=p.player;
  if(state.anim!=anim){
   state.fingerJobs={};state.anim=anim;
   scheduledFingerAnim.store(state.fingerSegment<32?anim:0,std::memory_order_release);
  }
  return true;
 }
 static std::array<uintptr_t,5> failed{};static uint64_t retry{},report{};
 const std::array<uintptr_t,5> key{p.handle,p.generation,anim,skeleton,asset};
 const auto now=GetTickCount64();if(key==failed&&now<retry)return false;
 scheduledFingerAnim.store(0,std::memory_order_release);
 if(state.load(p,anim,skeleton,asset)){
  if(state.fingerSegment<32)scheduledFingerAnim.store(anim,std::memory_order_release);
  failed={};return true;
 }
 if(key!=failed||now>=report){report=now+10000;logf("ALPHA weapon grip layout rejected step=%u joint=%d owner=%p; retry bounded",state.loadStep,state.rejectedJoint,(void*)p.player);}
 failed=key;retry=now+1000;return false;
}
bool allowed(){return installed&&!alphaFlatTestEnabled()&&alphaSettings().controllers&&alphaSettings().armIK&&(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive());}
bool captureFingers(const State& s,uintptr_t matrices,const Matrix (&palms)[2],bool mirrored,std::vector<Matrix>& result){
 if(mirrored&&!s.mirrorQualified)return false;
 Matrix inv[2]{};if(!inverse(palms[0],inv[0])||!inverse(palms[1],inv[1]))return false;
 std::vector<Matrix> captured;captured.reserve(s.fingers.size());
 for(const auto& f:s.fingers){const auto& source=mirrored?s.fingers[f.partner]:f;Matrix value{};
  if(!readMemory(matrices+source.index*sizeof(Matrix),&value,sizeof(value))||!valid(value))return false;
  auto local=multiply(inv[source.hand],value);if(!valid(local))return false;
  if(mirrored){
   auto handSpace=multiply(multiply(s.palmInverseBind[source.hand],local),source.bind);
   for(unsigned i=0;i<3;++i)handSpace.m[i][3]=-handSpace.m[i][3];
   local=multiply(multiply(s.palmBind[f.hand],handSpace),f.inverseBind);
   if(!valid(local))return false;
  }
  captured.push_back(local);
 }
 result=std::move(captured);return true;
}
bool skinningGesture(State& s,uintptr_t matrices,unsigned first,unsigned count,uintptr_t upload,
 const FingerGestureSample* sampled=nullptr){
 if(!s.gestureQualified||first>=s.total||!count||count>s.total-first)return false;
 bool includesFingers=false;for(const auto& f:s.fingers)includesFingers|=f.index>=first&&f.index<first+count;
 if(!includesFingers)return false;
 const auto live=observeNativePlayer();
 if(!playerIdentity(live).matches(s.handle,s.generation)||live.player!=s.player)return false;
 auto gesture=fingerGesture(live);
 if(sampled){
  const auto now=GetTickCount64();
  if(!unarmedFingerGesture(live)||sampled->owner!=gesture.owner||sampled->session!=gesture.session||
     sampled->bindingsEpoch!=gesture.bindingsEpoch||!sampled->tick||now<sampled->tick||now-sampled->tick>100)return false;
  for(unsigned h=0;h<2;++h)gesture.active[h]=gesture.active[h]&&sampled->active[h];
  gesture.curl=sampled->curl;gesture.extension=sampled->extension;
 }
 // The current animation job may acquire support before its input snapshot
 // is published. Native weapon contact wins even over a fresh old gesture.
 if(s.supportHeld)gesture.active[1-s.primarySide]=false;
 if(!gesture.active[0]&&!gesture.active[1])return false;
 if(!matrices)return false;
 Matrix palm[2]{};
 for(unsigned h=0;h<2;++h)if(gesture.active[h]&&
  (!readMemory(matrices+s.palm[h]*sizeof(Matrix),&palm[h],sizeof(Matrix))||!valid(palm[h])))return false;
 std::array<Matrix,80> relative{},corrected{};if(s.fingers.size()>relative.size())return false;
 for(size_t i=0;i<s.fingers.size();++i){const auto& f=s.fingers[i];if(!gesture.active[f.hand])continue;
  auto local=f.reference;
  local.rotation=proceduralFingerRotation(f.reference.rotation,f.curl,gesture.curl[f.hand],gesture.extension[f.hand],f.middle);
  relative[i]=transform(local);
  if(f.parent>=0)relative[i]=multiply(relative[f.parent],relative[i]);
  corrected[i]=multiply(multiply(multiply(palm[f.hand],s.palmBind[f.hand]),relative[i]),f.inverseBind);
  if(!valid(corrected[i]))return false;
 }
 for(size_t i=0;i<s.fingers.size();++i)if(gesture.active[s.fingers[i].hand]&&s.fingers[i].index>=first&&s.fingers[i].index<first+count)
  memcpy(reinterpret_cast<void*>(matrices+s.fingers[i].index*sizeof(Matrix)),&corrected[i],sizeof(Matrix));
 if(fingerUploadAuditEnabled&&upload){std::lock_guard lock(fingerPreparationMutex);
  auto* record=findFingerPreparation(upload,s.anim);
  if(!record)record=&fingerPreparations[nextFingerPreparation++%fingerPreparations.size()];
  auto& a=*record;a={};a.anim=s.anim;a.cpu=matrices;a.upload=upload;a.total=s.total;
  for(size_t i=0;i<s.fingers.size();++i)if(gesture.active[s.fingers[i].hand]&&s.fingers[i].index>=first&&s.fingers[i].index<first+count){
   a.indices[a.count]=s.fingers[i].index;a.expected[a.count++]=corrected[i];}
 }
 static uint64_t next{},applied{},independent{};++applied;
 if(!s.gestureFrame||(gesture.active[0]&&!s.gestureHands[0])||(gesture.active[1]&&!s.gestureHands[1]))++independent;
 const auto now=GetTickCount64();if(now>=next){next=now+2000;
  logf("ALPHA free-hand fingers applied L=%d curl=%.2f middle=%.2f R=%d curl=%.2f middle=%.2f state=%s uploads=%llu independentOfArmSolve=%llu range=%u+%u; locked native output, current palms",gesture.active[0],gesture.curl[0],gesture.extension[0],gesture.active[1],gesture.curl[1],gesture.extension[1],live.state,applied,independent,first,count);}
 return true;
}
// Register only a freshly constructed, owned native command before the engine
// publishes the record to its workers. A later visibility pass ORs additional
// requests into this mask. Completed bits and historical buffers stay native.
void requestCassieFingers(safetyhook::Context& c){
 if(!c.rbp||c.rbp!=scheduledFingerAnim.load(std::memory_order_acquire)||!allowed())return;
 std::lock_guard lock(mutex);auto& s=state;
 if(s.anim!=c.rbp||s.fingerSegment>=32||!c.rsi)return;
 DeferredPoseRecord rec{};
 if(!readField(c.rsi,rec)||rec.owner!=s.anim)return;
 for(auto& job:s.fingerJobs)if(job.record==c.rsi||(job.cpu==rec.working&&job.upload==rec.upload))job={};
 if(rec.nativeLock!=s.anim+0x220||rec.rig!=s.skeleton||!rec.commands||!rec.working||!rec.upload)return;
 const auto bit=uint32_t(1)<<s.fingerSegment;
 if(rec.completed&bit)return;
 const auto live=observeNativePlayer();
 if(!playerIdentity(live).matches(s.handle,s.generation)||!unarmedFingerGesture(live))return;
 uintptr_t ownedAnim{},cpu{},upload{};
 if(!readField(live.player+0x1a8,ownedAnim)||ownedAnim!=s.anim||
    !readField(s.anim+0x230,cpu)||cpu!=rec.working||!readField(s.anim+0x240,upload)||upload!=rec.upload)return;
 const auto gesture=fingerGesture(live);
 if(!gesture.active[0]&&!gesture.active[1])return;
 // The segment's last two opcodes publish the matrices and end the job.
 // Validate their actual operands before opting this segment into rendering.
 const auto stream=rec.commands+s.fingerSegment*32;uintptr_t list{};uint32_t words{};
 if(!readField(stream,list)||!list||!readField(stream+12,words)||words<12||words>0x100000)return;
 const auto command=list+size_t(words-12)*4;
 struct OutputTail {uint32_t opcode,pad;uintptr_t source,destination,lock;uint32_t first,count,end;};
 OutputTail tail{};
 if(!readMemory(command,&tail,offsetof(OutputTail,end)+sizeof(tail.end))||
    tail.opcode!=0xa001a||tail.end!=0x20005||tail.first!=s.fingerFirst||tail.count!=s.fingers.size()||
    tail.source!=cpu+tail.first*sizeof(Matrix)||tail.destination!=upload+tail.first*sizeof(Matrix)||
    tail.lock!=rec.nativeLock)return;
 s.fingerJobs[s.nextFingerJob++%s.fingerJobs.size()]={c.rsi,command,cpu,upload,gesture};
 *reinterpret_cast<uint32_t*>(c.rsi+offsetof(DeferredPoseRecord,requested))|=bit;
 static unsigned reports{};if(reports++<3)logf("ALPHA Cassie finger segment requested=%u range=%u+%u",s.fingerSegment,tail.first,tail.count);
}
// Native command 0x1a holds the animation lock and already offsets both
// copy operands by firstJoint. Rebuild fingers against the whole working palm.
struct FingerOutputCommand {uintptr_t cpu{},upload{};unsigned first{},count{};const FingerGestureSample* sampled{};};
bool fingerOutputCommand(const safetyhook::Context& c,const State& s,FingerOutputCommand& out){
 if(c.rdi!=s.anim+0x220||c.rbx>0x100000)return false;
 const uintptr_t command=c.r12+c.rbx*4;uint32_t opcode{};uintptr_t source{},destination{},lock{},held{};
 if(!readField(command,opcode)||opcode!=0xa001a||!readField(command+8,source)||!readField(command+16,destination)||
    !readField(command+24,lock)||lock!=c.rdi||!readField(lock,held)||held!=~uintptr_t{}||
    !readField(command+32,out.first)||!readField(command+36,out.count)||
    out.first>=s.total||!out.count||out.count>s.total-out.first||
    !readField(s.anim+0x230,out.cpu)||!out.cpu||!readField(s.anim+0x240,out.upload)||!out.upload)return false;
 const auto offset=out.first*sizeof(Matrix);
 const bool current=source==out.cpu+offset&&destination==out.upload+offset;
 for(const auto& job:s.fingerJobs){
  if(!job.command||job.command!=command||out.first!=s.fingerFirst||out.count!=s.fingers.size()||
     source!=job.cpu+offset||destination!=job.upload+offset)continue;
  // Simulation can rotate the pair before its render command executes.
  // Use only the captured input and the source that this exact native copy
  // owns under its lock. Never apply today's grip to an arbitrary old upload.
  if(!current){
   uintptr_t previousCpu{},previousUpload{};
   if(!readField(s.anim+0x238,previousCpu)||previousCpu!=job.cpu||
      !readField(s.anim+0x248,previousUpload)||previousUpload!=job.upload)continue;
  }
  out.cpu=job.cpu;out.upload=job.upload;out.sampled=&job.gesture;return true;
 }
 return current;
}
void outputSkinningGesture(safetyhook::Context& c){
 if(c.rbx<=0x100000)reloadPartDeferred(c.r12+c.rbx*4,c.rdi);
 if(!allowed())return;
 std::lock_guard lock(mutex);auto& s=state;
 if(!s.anim||!s.gestureQualified)return;
 FingerOutputCommand command{};if(!fingerOutputCommand(c,s,command))return;
 uintptr_t anim{};
 const auto owner=resolveNativeIdentity({s.handle,s.generation},[](uintptr_t a,auto& v){return readField(a,v);});
 if(!owner||!readField(owner+0x1a8,anim)||anim!=s.anim)return;
 s.player=owner;
 if(skinningGesture(s,command.cpu,command.first,command.count,command.upload,command.sampled)){
  static uint64_t next{};const auto now=GetTickCount64();if(now>=next){next=now+2000;
   logf("ALPHA finger deferred output corrected anim=%p range=%u+%u cpu=%p upload=%p; native lock retained",
    (void*)s.anim,command.first,command.count,(void*)command.cpu,(void*)command.upload);}
 }
}
void auditFingerOutput(safetyhook::Context& c){
 if(!fingerUploadAuditEnabled)return;
 std::lock_guard lock(mutex);FingerOutputCommand command{};
 if(!fingerOutputCommand(c,state,command))return;
 std::lock_guard auditLock(fingerPreparationMutex);const auto* a=findFingerPreparation(command.upload,state.anim);
 if(!a||fingerAuditSequence++%128)return;
 logf("ALPHA finger audit deferred copy range=%u+%u errors=(%.6f %.6f)",command.first,command.count,
  fingerUploadDifference(command.cpu,*a),fingerUploadDifference(command.upload,*a));
}
void skinningWeaponGrip(State& s){
 uint32_t gen{};
 if(s.gestureFrame||!s.gripHands[s.primarySide]||GetTickCount64()-s.updated>200)return;
 if(!alphaSettings().independentAim)return;
 NativePlayerSample live{};live.player=s.player;
 uint32_t mode{},side{};
 if(!readField(s.player+gameRva(0x1b28,0x1d88),live.weapon))return;
 const auto weapon=activeControllerWeapon(live);
 if(!weapon||controllerWeaponIdentity(live,weapon)!=s.weaponHandle||
    !readField(weapon+0xbc,gen)||gen!=s.weaponGeneration||
    !readField(live.weapon+0x134,mode)||(mode!=2&&mode!=3&&mode!=4)||
    !readField(live.weapon+gameRva(0x384,0x444),side)||side!=s.primarySide)return;
 s.currentWeapon=weapon;auto* p=s.profile();if(!p)return;
 uintptr_t matrices{};if(!readField(s.anim+0x230,matrices)||!matrices)return;
 Matrix palms[2]{};
 for(unsigned h=0;h<2;++h)if(!readMemory(matrices+s.palm[h]*sizeof(Matrix),&palms[h],sizeof(Matrix))||!valid(palms[h]))return;
 if(!p->ready&&s.capture&&mode!=3){
  Matrix inv[2]{};if(!inverse(palms[0],inv[0])||!inverse(palms[1],inv[1]))return;
  std::vector<Matrix> relative;relative.reserve(s.fingers.size());
  for(const auto& f:s.fingers){Matrix value{};const auto& source=p->mirroredSource?s.fingers[f.partner]:f;
   if(!readMemory(matrices+source.index*sizeof(Matrix),&value,sizeof(value))||!valid(value))return;
   auto local=multiply(inv[source.hand],value);if(!valid(local))return;
   // Verify the native matrix convention before retaining a calibration.
   const auto rebuilt=multiply(palms[source.hand],local);
   for(unsigned i=0;i<3;++i)for(unsigned j=0;j<4;++j)if(std::abs(rebuilt.m[i][j]-value.m[i][j])>.0005f)return;
   if(p->mirroredSource){
    if(!s.mirrorQualified)return;
    // Remove skin bind offsets before mirroring anatomical hand-space.
    // Native L/R finger locals have equal rotations and opposite positions.
    auto handSpace=multiply(multiply(s.palmInverseBind[source.hand],local),source.bind);
    for(unsigned i=0;i<3;++i)handSpace.m[i][3]=-handSpace.m[i][3];
    local=multiply(multiply(s.palmBind[f.hand],handSpace),f.inverseBind);
    if(!valid(local))return;
   }
   relative.push_back(local);
  }
  p->fingers=std::move(relative);p->ready=true;
  logf("ALPHA weapon grip calibrated weapon=%p generation=%u fingerMatrices=%zu prop=(%.4f %.4f %.4f) source=%s; current weapon only",(void*)p->weapon,p->generation,p->fingers.size(),p->prop.position.x,p->prop.position.y,p->prop.position.z,p->mirroredSource?"mirrored-opposite":"primary");
 }
 if(s.captureSupport&&mode==4){
  if(captureFingers(s,matrices,palms,p->aimedMirroredSource,p->supportFingers)){s.captureSupport=false;
   if(p->keepLeftGrip&&p->ready&&p->fingers.size()==s.fingers.size()&&p->supportFingers.size()==s.fingers.size())
    for(size_t i=0;i<s.fingers.size();++i)if(s.fingers[i].hand==0)p->supportFingers[i]=p->fingers[i];
   if(!p->ready){p->fingers=p->supportFingers;p->prop=p->supportProp;p->ready=true;p->mirroredSource=false;}
   logf("ALPHA two-hand native AIM fingers captured weapon=%p count=%zu mirrored=%d",(void*)p->weapon,p->supportFingers.size(),p->aimedMirroredSource);}
 }
 if(!s.apply)return;
 const auto& fingers=(s.supportHeld||(s.primaryHeld&&p->supportReady))&&p->supportFingers.size()==s.fingers.size()?p->supportFingers:p->fingers;
 if(fingers.size()!=s.fingers.size())return;
 std::array<Matrix,80> corrected{};if(s.fingers.size()>corrected.size())return;
 for(size_t i=0;i<s.fingers.size();++i){corrected[i]=multiply(palms[s.fingers[i].hand],fingers[i]);if(!valid(corrected[i]))return;}
 // 1727b16 is inside PrepareSkinningMtxUploadBuffer's existing lock, before
 // the CPU->upload copy. Both eyes and velocity history get one common pose.
 // Only finger descendants change. Current tracked palms/arms, root, legs,
 // collision, attachment, and animation actions keep their native ownership.
 for(size_t i=0;i<s.fingers.size();++i){const auto h=s.fingers[i].hand;
  if(s.gripHands[h]&&(h==s.primarySide||s.supportHeld))memcpy(reinterpret_cast<void*>(matrices+s.fingers[i].index*sizeof(Matrix)),&corrected[i],sizeof(Matrix));
 }
 static uint64_t next{};auto now=GetTickCount64();if(now>=next){next=now+2000;logf("ALPHA weapon cover grip applied weapon=%p fingers=%zu; current tracked palms, no cover-side remap",(void*)p->weapon,s.fingers.size());}
}
void skinningGrip(safetyhook::Context& c){
 reloadPartSkinning(c.r14);
 if(!allowed())return;
 std::lock_guard lock(mutex);auto& s=state;
 if(c.r14!=s.anim)return;
 uintptr_t anim{};
 const auto owner=resolveNativeIdentity({s.handle,s.generation},[](uintptr_t a,auto& v){return readField(a,v);});
 if(!owner||!readField(owner+0x1a8,anim)||anim!=s.anim)return;
 s.player=owner;
 // Capture native fingers BEFORE cosmetic edits. The free offhand must not
 // contaminate a new weapon calibration or skip the primary-hand correction.
 skinningWeaponGrip(s);
 // Both the full copy and later deferred segments hold the native skinning
 // lock. Apply only currently free hands, without changing upload ownership.
 uintptr_t cpu{},upload{};
 if(fingerOutputInstalled&&s.gestureQualified&&readField(s.anim+0x230,cpu)&&cpu&&readField(s.anim+0x240,upload)){
  const FingerGestureSample* sampled=nullptr;
  if(s.fingerSegment<32)for(const auto& job:s.fingerJobs){
   if(job.cpu==cpu&&job.upload==upload){sampled=&job.gesture;break;}
  }
  skinningGesture(s,cpu,0,s.total,upload,sampled);
 }
}
}

void clearWeaponGripFrame(const NativePlayerSample& p){
 std::lock_guard lock(mutex);
 if(state.handle==p.handle&&state.generation==p.generation){
  state.armsApplied=state.gestureFrame=false;state.gestureHands={};state.gripHands={};
  if((!armedLedgeState(p.state)&&!trackedFirstPersonArms(p.body,p.state))||!controllerWeaponState(p.body,p.state)){
   // Native traversal owns the arms. Keep weapon-relative contacts, but
   // discard calibration windows and wait for the return blend to settle.
   state.captureAfter=GetTickCount64()+350;
   state.supportHeld=state.primaryHeld=state.capture=state.captureSupport=false;
   for(auto& profile:state.profiles)profile.propSince=profile.supportSince=profile.aimedSince=0;
  }
 }
}
WeaponGripScope::WeaponGripScope(const NativePlayerSample& p,uintptr_t anim,uintptr_t skeleton,std::array<bool,2> armsReady,bool continuingSupport,unsigned main){
 if(!allowed())return;
 std::lock_guard lock(mutex);auto& s=state;const bool wasSupported=s.supportHeld||continuingSupport;s.supportHeld=s.primaryHeld=false;s.gripHands={};s.armsApplied=s.apply=s.capture=s.gestureFrame=s.captureSupport=false;
 s.gestureHands={};if(!armsReady[0]&&!armsReady[1])return;
 const auto gesture=fingerGesture(p);
 if(gesture.active[0]||gesture.active[1]){
  uintptr_t asset{};if(!readField(anim+0xf8,asset)||!asset||!ensureLayout(p,anim,skeleton,asset))return;
  if(unarmedFingerGesture(p)){
   if(!s.gestureQualified)return;
   s.currentWeapon=s.weaponHandle=0;s.weaponGeneration=0;s.updated=GetTickCount64();s.gestureFrame=true;anim_=anim;return;
  }
 }
 if(main>1)return;
 const unsigned off=1-main;
 if(!armsReady[main])return; // The primary attachment does not require a free support controller.
 if(!alphaSettings().independentAim)return;
 const auto weapon=activeControllerWeapon(p);uint32_t weaponState{},side{},generation{};uintptr_t asset{},locals{};
 if(!weapon||!readField(weapon+0xbc,generation)||!generation||!readField(p.weapon+0x134,weaponState)||
    (weaponState!=2&&weaponState!=3&&weaponState!=4)||!readField(p.weapon+gameRva(0x384,0x444),side)||side!=main||
    !readField(anim+0xf8,asset)||!asset||!readField(anim+0x100,locals)||!locals)return;
 // Side1 alone is insufficient during pickup/restore: the native prop can
 // still be at a holster or the opposite hand. Do not learn that transition.
 if(!controllerWeaponPrimaryAttached(p,weapon))return;
 uint32_t type{};if(lostLegacy()&&readField(weapon+0x860,type))modelGrip_=legacyGripFit(equippedLegacyAttachmentType(weapon,type));
 if(!(alphaSettings().gestureTraversal&&ledgeWeaponContext(p.state))&&
    !trackedFirstPersonArms(p.body,p.state))return;
 if(!ensureLayout(p,anim,skeleton,asset))return;
 if(s.primarySide!=main){s.profiles.clear();s.primarySide=main;}
 Local primaryLocal{},oppositeLocal{};
 if(!readMemory(locals+s.prop[main]*sizeof(Local),&primaryLocal,sizeof(primaryLocal))||!valid(primaryLocal)||
    !readMemory(locals+s.prop[off]*sizeof(Local),&oppositeLocal,sizeof(oppositeLocal))||!valid(oppositeLocal))return;
 const auto weaponHandle=controllerWeaponIdentity(p,weapon);if(!weaponHandle)return;
 s.currentWeapon=weapon;s.weaponHandle=weaponHandle;s.weaponGeneration=generation;s.updated=GetTickCount64();
 // Crouching can select an unarmed/low-ready finger animation even while
 // the firearm stays attached. Reuse its own qualified grip just as in cover.
 const bool constrainedGrip=p.body==BodyContext::Cover||!strcmp(p.state,".?AVCrouch@Player@@");
 if(constrainedGrip)s.lastCover=s.updated;
 const float r=circlevr::length(primaryLocal.position),l=circlevr::length(oppositeLocal.position);
 // Observed rifle: dominant prop 7.3cm from palm; the opposite-cover support
 // prop is27.6cm away. Do not learn that support pose as a primary-hand grip.
 // Unqualified weapons remain native; no pistol pose is reused for a rifle.
 auto* profile=s.profile();
 const auto close=[](const Local& a,const Local& b){return std::abs(a.rotation.x*b.rotation.x+a.rotation.y*b.rotation.y+a.rotation.z*b.rotation.z+a.rotation.w*b.rotation.w)>.999f&&circlevr::length(a.position-b.position)<.003f;};
 // A pistol can have BOTH locators within5cm. Distance alone cannot reject
 // its dominant hand. An already qualified exact prop is stronger evidence;
 // compare the anatomical opposite mirror too, before any local override.
 Local mirroredOpposite=oppositeLocal;mirroredOpposite.position=oppositeLocal.position*-1.f;
 mirroredOpposite.rotation=circlevr::normalize(oppositeLocal.rotation*Quat{-1,0,0,0});
 const bool knownPrimary=profile&&profile->ready&&close(primaryLocal,profile->prop);
 const bool knownOpposite=profile&&profile->ready&&s.mirrorQualified&&close(mirroredOpposite,profile->prop);
 const bool oppositeDominant=l>.005f&&l<.10f&&r>l+.08f;
 bool source=knownPrimary||(!knownOpposite&&!oppositeDominant&&r>.005f&&r<.15f&&(r+.05f<l||p.body!=BodyContext::Cover));
 const bool oppositeSource=!source&&s.mirrorQualified&&(knownOpposite||oppositeDominant);
 Local wanted=primaryLocal;
 if(oppositeSource){wanted=oppositeLocal;wanted.position=oppositeLocal.position*-1.f;
  // Measured native prop mirror contract: the unchanged weapon model
  // needs the longitudinal180-degree basis flip; anatomical fingers do not.
  // This maps the rifle's native L prop exactly onto its observed R prop.
  wanted.rotation=circlevr::normalize(oppositeLocal.rotation*Quat{-1,0,0,0});
 }
 // Mode3 is the native reload/action animation. Its prop can travel over
 // 40cm while still attached to the primary hand. Never calibrate from it,
 // including frames where it happens to pass close to the known grip.
 source=(source||oppositeSource)&&weaponState!=3&&s.updated>=s.captureAfter;
 const bool authoredSource=source;
 // Warm the normal pistol-hand reference while an owned, settled TLL
 // sidearm is still transitioning to its native aim pose on first equip.
 const bool fitSidearm=lostLegacy()&&p.body!=BodyContext::Cover&&weaponState!=3&&s.updated>=s.captureAfter&&controllerWeaponSlot(p,weapon)==0;
 const bool fitModel=modelGrip_&&weaponState!=3&&s.updated>=s.captureAfter;
 if(!profile&&(source||fitModel||fitSidearm)){if(s.profiles.size()==8)s.profiles.erase(s.profiles.begin());s.profiles.push_back({weapon,weaponHandle,generation,wanted});profile=&s.profiles.back();profile->mirroredSource=oppositeSource;profile->stableSince=s.updated;}
 if(!profile)return;
 if(fitModel&&!profile->supportReady&&bindLegacyGrip(*modelGrip_,s,*profile,main))
  logf("TLL fitted both grips on equip type=%08x weapon=%p generation=%u side=%u",type,(void*)weapon,generation,main);
 // Equip/aim transitions can hold an intermediate pistol pose longer than
 // the initial capture window. Requalify a later stable native grip instead
 // of permanently rejecting its support. Never learn our own held pose.
 // Existing native contacts can requalify in aim. The cold pistol reference
 // must wait for an independent base graph: Crouch mode4 still emits idle
 // props. A mere grab intent is NOT applied support (the caller passes IK).
 if(profile->ready&&source&&(!profile->supportReady||profile->referenceSupport)&&!profile->aimedSupport&&(profile->referencePrimary||!close(wanted,profile->prop))&&!wasSupported&&
    (!constrainedGrip||(!profile->referencePrimary&&weaponState==4))&&weaponState!=3){
  if(!profile->propSince||s.updated-profile->propLast>150||!close(wanted,profile->propCandidate)||oppositeSource!=profile->candidateMirrored){
   profile->propCandidate=wanted;profile->candidateMirrored=oppositeSource;profile->propSince=s.updated;
  }
  profile->propLast=s.updated;
  if(s.updated-profile->propSince>=300){profile->prop=wanted;profile->mirroredSource=oppositeSource;profile->ready=false;
   // A settled aimed grip is independent of the later hip/equip prop pose.
   // Retain it; otherwise supportReady=false with aimedSupport=true would
   // permanently prevent both capture paths from restoring the attachment.
   profile->supportReady=profile->aimedSupport||profile->referenceSupport;profile->supportSince=0;profile->stableSince=s.updated-150;profile->propSince=0;
   // holdPrimary uses primaryProp, not prop. Updating only prop silently
   // kept the first equip/intermediate pose pinned forever when one-handed.
   profile->primaryReady=false;
   logf("ALPHA native grip requalified after equip transition weapon=%p; recapturing paired support and fingers",(void*)weapon);
  }
 }else profile->propSince=0;
 const bool stable=close(wanted,profile->prop)&&(profile->ready||oppositeSource==profile->mirroredSource);
 if(!profile->ready&&(!source||!stable)){profile->stableSince=s.updated;if(source){profile->prop=wanted;profile->mirroredSource=oppositeSource;}}
 source=source&&stable&&s.updated-profile->stableSince>=150;
 // Learn a primary-hand binding without requiring a valid offhand contact
 // or a previous two-hand aim. Retain it through reload and equip changes.
 if(source&&!wasSupported&&!profile->primaryReady){
  Local palm{};
  if(readMemory(locals+s.palm[oppositeSource?off:main]*sizeof(Local),&palm,sizeof(palm))&&valid(palm)){
   if(oppositeSource)palm.position=palm.position*-1.f;
   profile->primaryPalm=palm;profile->primaryProp=wanted;profile->primaryReady=true;
   profile->primaryAuthored=!constrainedGrip;profile->referencePrimary=false;
   syncReferencePrimary(*profile,main);
  }
 }
 // The authored palm->prop transforms are weapon-relative constraints and
 // survive torso stabilization. Unlike tracked world wrists they still carry
 // the original support contact. Retain a settled pair, per weapon instance.
 const auto slot=controllerWeaponSlot(p,weapon);
 const bool leftPistol=lostLegacy()&&main==0&&slot==0;
 const auto validSpan=[&](float span){return qualifiedSupportSpan(slot,span)&&(!leftPistol||span>=.06f);};
 Local palms[2]{},supportProp=oppositeLocal;
 bool supportSource=source&&armsReady[off]&&!wasSupported&&weaponState!=3&&!profile->supportReady;
 for(unsigned h=0;h<2;++h)supportSource=supportSource&&readMemory(locals+s.palm[h]*sizeof(Local),&palms[h],sizeof(Local))&&valid(palms[h]);
 if(supportSource&&oppositeSource){
  std::swap(palms[0],palms[1]);for(auto& palm:palms)palm.position=palm.position*-1.f;
  supportProp=primaryLocal;supportProp.position=primaryLocal.position*-1.f;
  supportProp.rotation=circlevr::normalize(primaryLocal.rotation*Quat{-1,0,0,0});
 }
 if(supportSource){
  const auto pose=[](const Local& a){return circlevr::Pose{a.rotation,a.position};};
  const auto primaryToWeapon=circlevr::compose(pose(palms[main]),pose(profile->prop));
  const auto supportToWeapon=circlevr::compose(pose(palms[off]),pose(supportProp));
  const auto relative=circlevr::compose(primaryToWeapon,circlevr::inverse(supportToWeapon));
  const float separation=circlevr::length(relative.position);
  const auto a=relative.orientation,b=profile->supportCandidate.orientation;
  if(validSpan(separation)){
   const bool same=std::abs(a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w)>.999f&&circlevr::length(relative.position-profile->supportCandidate.position)<.004f;
   if(!profile->supportSince||s.updated-profile->supportLast>150||!same){profile->supportCandidate=relative;profile->supportSince=s.updated;}
   profile->supportLast=s.updated;
   const auto old=profile->support.orientation;
   const bool unchanged=profile->supportReady&&circlevr::length(relative.position-profile->support.position)<.003f&&std::abs(a.x*old.x+a.y*old.y+a.z*old.z+a.w*old.w)>.999f;
   if(s.updated-profile->supportSince>=(profile->supportReady?400u:200u)&&!unchanged){
    profile->support=relative;profile->primaryToWeapon=primaryToWeapon;profile->supportProp=profile->prop;profile->palms[0]=palms[0];profile->palms[1]=palms[1];profile->supportReady=true;
    logf("ALPHA two-hand native binding weapon=%p generation=%u separation=%.4f support=(%.4f %.4f %.4f) source=%s; authored palm/prop chain, no weapon allowlist",(void*)weapon,generation,separation,relative.position.x,relative.position.y,relative.position.z,oppositeSource?"mirrored-opposite":"primary");
   }
  }else profile->supportSince=0;
 }else profile->supportSince=0;
 // Run BEFORE upper-body stabilization and tracked IK: these are the native
 // authored wrist transforms, not the prior tracked frame or a prop locator
 // which the pistol animation does not use as a support contact.
 if(!modelGrip_&&authoredSource&&armsReady[off]&&weaponState==4&&!profile->aimedSupport&&!wasSupported&&
    (!profile->referenceSupport||strcmp(p.state,".?AVCrouch@Player@@"))){
  World wrists[2]{};bool validPose=true;
  using Joint=const World*(*)(uintptr_t,unsigned);
  for(unsigned h=0;h<2;++h){
   const auto at=reinterpret_cast<Joint>(base+gameRva(0x159c550,0x1687c90))(anim+0x30,s.wrist[h]);
   validPose=validPose&&readMemory(reinterpret_cast<uintptr_t>(at),&wrists[h],sizeof(World))&&
    readMemory(locals+s.palm[h]*sizeof(Local),&palms[h],sizeof(Local))&&valid(palms[h]);
  }
  if(validPose){
   const unsigned dominant=oppositeSource?off:main,offhand=1-dominant;
   auto relative=circlevr::compose(circlevr::inverse(circlevr::Pose{wrists[dominant].rotation,wrists[dominant].position}),circlevr::Pose{wrists[offhand].rotation,wrists[offhand].position});
   // Qualified native rig: paired anatomical locals have equal rotations
   // and opposite translations. Swap the wrists and mirror in hand space,
   // exactly as the established opposite-cover finger/prop conversion does.
   if(oppositeSource){relative.position=relative.position*-1.f;
    std::swap(palms[0],palms[1]);for(auto& palm:palms)palm.position=palm.position*-1.f;
   }
   const float separation=circlevr::length(relative.position);const auto a=relative.orientation,b=profile->aimedCandidate.orientation;
   const float norm=a.x*a.x+a.y*a.y+a.z*a.z+a.w*a.w;
   if(validSpan(separation)&&std::abs(norm-1)<.01f){
    const bool same=circlevr::length(relative.position-profile->aimedCandidate.position)<.008f&&std::abs(a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w)>.995f;
    if(!profile->aimedSince||s.updated-profile->aimedLast>150||!same||profile->aimedMirroredSource!=oppositeSource){profile->aimedSince=s.updated;profile->aimedCandidate=relative;profile->aimedMirroredSource=oppositeSource;}
    profile->aimedLast=s.updated;
    if(s.updated-profile->aimedSince>=180){
     if(profile->referenceSupport){profile->supportFingers.clear();profile->referenceSupport=false;}
     // Chloe's aimed animation can replace a calibrated left-hand pose
     // with overlapping wrists. Only learn the support hand in that case.
     profile->keepLeftGrip=leftPistol&&profile->ready&&profile->primaryReady&&!profile->referencePrimary;
     if(profile->keepLeftGrip)palms[main]=profile->primaryPalm;
     const auto& prop=profile->keepLeftGrip?profile->primaryProp:wanted;
     profile->support=relative;profile->palms[0]=palms[0];profile->palms[1]=palms[1];profile->supportProp=prop;
     profile->primaryToWeapon=circlevr::compose(circlevr::Pose{palms[main].rotation,palms[main].position},circlevr::Pose{prop.rotation,prop.position});
     profile->supportReady=profile->aimedSupport=true;s.captureSupport=true;
     profile->primaryPalm=palms[main];profile->primaryProp=prop;profile->primaryReady=profile->primaryAuthored=true;profile->referencePrimary=false;
     logf("ALPHA two-hand native AIM wrists captured weapon=%p slot=%d separation=%.4f mirrored=%d; before upper/arm overrides",(void*)weapon,controllerWeaponSlot(p,weapon),separation,oppositeSource);
    }
   }else {
    profile->aimedSince=0;
    static uint64_t next{};if(s.updated>=next){next=s.updated+2000;
     logf("ALPHA native support pending weapon=%p slot=%d state=%s separation=%.4f primary=%d propReady=%d sourceLeft=%d; unqualified native wrist pair retained for retry",
      (void*)weapon,controllerWeaponSlot(p,weapon),p.state,separation,profile->primaryReady,profile->ready,oppositeSource);}
   }
  }else profile->aimedSince=0;
 }else if(!profile->aimedSupport)profile->aimedSince=0;
 if(fitSidearm||(authoredSource&&controllerWeaponSlot(p,weapon)==0))
  bootstrapPistolSupport(s,*profile,main);
 s.captureSupport=profile->aimedSupport&&profile->supportFingers.empty()&&authoredSource&&profile->aimedMirroredSource==oppositeSource&&weaponState==4;
 s.capture=source&&!profile->referencePrimary;anim_=anim;locals_=locals;prop_=s.prop[main];weapon_=weapon;weaponMode_=weaponState;primarySide_=main;palms_[0]=s.palm[0];palms_[1]=s.palm[1];
 if(profile->ready&&s.updated-s.lastCover<300){
  memcpy(original_.data(),&primaryLocal,sizeof(primaryLocal));memcpy(reinterpret_cast<void*>(locals+prop_*sizeof(Local)),&profile->prop,sizeof(Local));
  edited_=true;s.apply=true;refresh();
 }
 holdPrimary();
}
bool WeaponGripScope::primaryBinding(circlevr::Pose& primaryToWeapon)const{
 if(!anim_||!weapon_||!primaryEdited_)return false;std::lock_guard lock(mutex);
 const auto* p=state.profile();if(state.anim!=anim_||state.currentWeapon!=weapon_||!p)return false;
 if(!modelGrip_&&p->supportReady){primaryToWeapon=p->primaryToWeapon;return true;}
 const auto& palm=p->supportReady?p->palms[primarySide_]:p->primaryPalm;
 const auto& nativeProp=p->supportReady?p->supportProp:p->primaryProp;
 circlevr::Pose prop{nativeProp.rotation,nativeProp.position};
 if(modelGrip_)prop=modelGrip_->palmToGun(prop,primarySide_);
 primaryToWeapon=circlevr::compose(circlevr::Pose{palm.rotation,palm.position},prop);return true;
}
bool WeaponGripScope::holdPrimary(){
 // Constructor already holds the state mutex: calibration and its applied
 // attachment must remain one transaction, without another hot-path lock.
 if(!anim_||!weapon_||primaryEdited_)return false;
 auto* p=state.profile();if(state.anim!=anim_||state.currentWeapon!=weapon_||!p||(!p->supportReady&&!p->primaryReady))return false;
 if(!readMemory(locals_+palms_[primarySide_]*sizeof(Local),originalPalms_[primarySide_].data(),sizeof(Local)))return false;
 if(!edited_){if(!readMemory(locals_+prop_*sizeof(Local),original_.data(),sizeof(Local)))return false;edited_=true;}
 const auto& palm=p->supportReady?p->palms[primarySide_]:p->primaryPalm;
 auto prop=p->supportReady?p->supportProp:p->primaryProp;
 if(modelGrip_)prop.position=modelGrip_->palmToGun({prop.rotation,prop.position},primarySide_).position;
 memcpy(reinterpret_cast<void*>(locals_+palms_[primarySide_]*sizeof(Local)),&palm,sizeof(Local));
 memcpy(reinterpret_cast<void*>(locals_+prop_*sizeof(Local)),&prop,sizeof(Local));
 primaryEdited_=true;state.apply=state.primaryHeld=true;if(p->ready)state.capture=false;refresh();return true;
}
bool WeaponGripScope::supportBinding(circlevr::Pose& primaryToSupport,circlevr::Pose& primaryToWeapon,bool* nativeAim)const{
 if(!anim_||!weapon_)return false;std::lock_guard lock(mutex);
 const auto* p=state.profile();if(state.anim!=anim_||state.currentWeapon!=weapon_||!p||!p->supportReady)return false;
 primaryToSupport=p->support;primaryToWeapon=p->primaryToWeapon;
 if(modelGrip_){
  const auto& palm=p->palms[primarySide_];
  primaryToWeapon=circlevr::compose(circlevr::Pose{palm.rotation,palm.position},modelGrip_->palmToGun({p->supportProp.rotation,p->supportProp.position},primarySide_));
  primaryToSupport=modelGrip_->supportWrists(primaryToSupport,primaryToWeapon,p->palms[1-primarySide_].position,1-primarySide_);
 }
 if(nativeAim)*nativeAim=p->aimedSupport||p->referenceSupport||modelGrip_;return true;
}
bool WeaponGripScope::holdSupport(){
 if(!anim_||!weapon_||supportEdited_)return false;std::lock_guard lock(mutex);
 auto* p=state.profile();if(state.anim!=anim_||state.currentWeapon!=weapon_||!p||!p->supportReady)return false;
 for(unsigned h=0;h<2;++h)if(!(h==primarySide_&&primaryEdited_)&&!readMemory(locals_+palms_[h]*sizeof(Local),originalPalms_[h].data(),sizeof(Local)))return false;
 if(!edited_){if(!readMemory(locals_+prop_*sizeof(Local),original_.data(),sizeof(Local)))return false;edited_=true;}
 for(unsigned h=0;h<2;++h)memcpy(reinterpret_cast<void*>(locals_+palms_[h]*sizeof(Local)),&p->palms[h],sizeof(Local));
 auto prop=p->supportProp;
 if(modelGrip_)prop.position=modelGrip_->palmToGun({prop.rotation,prop.position},primarySide_).position;
 memcpy(reinterpret_cast<void*>(locals_+prop_*sizeof(Local)),&prop,sizeof(Local));supportEdited_=true;state.apply=state.supportHeld=true;state.capture=false;refresh();return true;
}
void WeaponGripScope::refresh(){
 World carrier{};carrier.w=1;carrier.rotation.w=1;
 using Refresh=void(*)(uintptr_t,const World*,unsigned);
 const auto update=reinterpret_cast<Refresh>(base+gameRva(0x159ce30,0x1688550));
 if(supportEdited_)for(auto palm:palms_)update(anim_+0x30,&carrier,palm);
 else if(primaryEdited_)update(anim_+0x30,&carrier,palms_[primarySide_]);
 else update(anim_+0x30,&carrier,prop_);
}
void WeaponGripScope::finish(std::array<bool,2> applied){
 if(finished_)return;finished_=true;
 if(!anim_)return;
 std::lock_guard lock(mutex);
 const bool armsApplied=applied[0]&&applied[1];
 const bool rejected=supportEdited_?!armsApplied:!applied[primarySide_];
 if(rejected&&edited_){
  if(supportEdited_)for(unsigned h=0;h<2;++h)memcpy(reinterpret_cast<void*>(locals_+palms_[h]*sizeof(Local)),originalPalms_[h].data(),sizeof(Local));
  else if(primaryEdited_)memcpy(reinterpret_cast<void*>(locals_+palms_[primarySide_]*sizeof(Local)),originalPalms_[primarySide_].data(),sizeof(Local));
  memcpy(reinterpret_cast<void*>(locals_+prop_*sizeof(Local)),original_.data(),original_.size());refresh();
 }
 // Preserve the held intent across a rejected solve so native aim's state3
 // can retry next frame. Skinning requires the corresponding solved arm; no rejected
 // scratch pose or fingers are rendered.
 if(state.anim==anim_){state.armsApplied=armsApplied;state.gestureHands=applied;state.gripHands=rejected?std::array<bool,2>{}:applied;if(rejected)state.apply=state.capture=false;}
 if(primaryEdited_&&!rejected&&weaponMode_==3){
  static uint64_t next{};const auto now=GetTickCount64();if(now>=next){next=now+1500;
   logf("ALPHA reload primary grip held weapon=%p handle=%p generation=%u support=%d solved=%d/%d; native reload retained, primary palm/prop fixed",
    (void*)weapon_,(void*)state.weaponHandle,state.weaponGeneration,supportEdited_,applied[0],applied[1]);}
 }
}
WeaponGripScope::~WeaponGripScope(){finish({});}
void installWeaponGrip(){
 static std::once_flag once;std::call_once(once,[]{
  base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  const unsigned char expected[]{0x49,0x8b,0x8e,0x40,0x02,0x00,0x00,0x48,0x3b,0x0d};
  unsigned char actual[sizeof(expected)]{};
  if(!readMemory(base+gameRva(0x1727b16,0x181aac1),actual,sizeof(actual))||memcmp(actual,expected,sizeof(actual))){logf("ALPHA weapon grip rejected: skinning upload signature");return;}
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x1727b16,0x181aac1)),skinningGrip));installed=bool(*hook);
  logf("ALPHA native weapon grip installed=%d; primary prop before tracked IK, per-weapon finger pose before locked upload",installed);
  const unsigned char outputSig[]{0x49,0x8b,0x54,0x9c,0x08,0x49,0x8b,0x4c,0x9c,0x10,0xe8,0x41,0xee,0x9e,0x00};
  const unsigned char legacyOutputSig[]{0x49,0x8b,0x54,0x9c,0x08,0x49,0x8b,0x4c,0x9c,0x10,0xe8,0x81,0x20,0xa3,0x00};
  unsigned char output[sizeof(outputSig)]{};
  if(installed&&readMemory(base+gameRva(0x19be05c,0x1abaefc),output,sizeof(output))&&!memcmp(output,lostLegacy()?legacyOutputSig:outputSig,sizeof(output))){
   auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x19be05c,0x1abaefc)),outputSkinningGesture));
   fingerOutputInstalled=bool(*hook);
  }
  logf("ALPHA unarmed deferred finger output installed=%d; segment range, native skinning lock, no direct upload/history writes",fingerOutputInstalled);
  constexpr std::array<unsigned char,12> publish{0x48,0x8b,0xd5,0x48,0x8b,0x5c,0x24,0x30,0x48,0x8b,0x6c,0x24};
  std::array<unsigned char,publish.size()> actualPublish{};
  if(!lostLegacy()&&fingerOutputInstalled&&readField(base+0x1690475,actualPublish)&&actualPublish==publish){
   auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x1690475),requestCassieFingers));
   logf("ALPHA Cassie deferred finger request installed=%d",bool(*hook));
  }
  bool partPostInstalled=false;
  if(installed&&fingerOutputInstalled){
   const unsigned char fullEnd[]{0x49,0x8b,0xcf,0x48,0x8b,0x84,0x24,0xb0,0,0,0};
   const unsigned char segmentEnd[]{0x49,0x8b,0xc6,0x48,0x87,0x07};
   unsigned char a[sizeof(fullEnd)]{},b[sizeof(segmentEnd)]{};
   bool ready=false;
   if(readMemory(base+gameRva(0x1727b8e,0x181ab39),a,sizeof(a))&&!memcmp(a,fullEnd,sizeof(a))&&readMemory(base+gameRva(0x19be06b,0x1abaf0b),b,sizeof(b))&&!memcmp(b,segmentEnd,sizeof(b))){
    auto* restore=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x1727b8e,0x181ab39)),+[](safetyhook::Context& c){restoreReloadPartSkinning(c.r14);}));
    auto* deferred=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x19be06b,0x1abaf0b)),+[](safetyhook::Context& c){restoreReloadPartDeferred(c.rdi);auditFingerOutput(c);}));
    ready=bool(*restore)&&bool(*deferred);
    if(!ready){restore->reset();deferred->reset();}else partPostInstalled=true;
   }
   manualReloadNativeRendererReady(ready);
   manualCockingRendererReady(ready);
   logf("ALPHA original reload part renderer installed=%d; locked native skinning copy and CPU restore",ready);
  }
  if(!lostLegacy()&&fingerOutputInstalled&&GetEnvironmentVariableW(L"THIEF_FINGER_UPLOAD_AUDIT",nullptr,0)){
   const unsigned char copySig[]{0x49,0x8b,0xc6,0x48,0x87,0x07};
   const unsigned char bindSig[]{0xc6,0x47,0x42,0x00,0x48,0x8d,0x94,0x24,0xc0,0x02,0x00,0x00};
   unsigned char copy[sizeof(copySig)]{},bind[sizeof(bindSig)]{};
   if((partPostInstalled||(readMemory(base+gameRva(0x19be06b,0x1abaf0b),copy,sizeof(copy))&&!memcmp(copy,copySig,sizeof(copy))))&&
      readMemory(base+0x1728432,bind,sizeof(bind))&&!memcmp(bind,bindSig,sizeof(bind))){
    auto* post=partPostInstalled?nullptr:new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x19be06b,0x1abaf0b)),auditFingerOutput));
    auto* bound=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x1728432),auditFingerBinding));
    fingerUploadAuditEnabled=(partPostInstalled||(post&&bool(*post)))&&bool(*bound);
   }
   logf("ALPHA finger upload audit installed=%d; read-only deferred copy and instance binding",fingerUploadAuditEnabled);
  }
 });
}
}
