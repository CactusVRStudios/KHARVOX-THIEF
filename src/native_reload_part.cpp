#include "native_reload_part.hpp"
#include "legacy_gun_models.hpp"
#include "camera_hook.hpp"
#include "gameplay_observer.hpp"
#include "combat_control.hpp"
#include "first_person.hpp"
#include "manual_reload_gate.hpp"
#include <array>
#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <functional>
#include <cstring>
#include <limits>
#include <iterator>
namespace thief {namespace {
using namespace circlevr;
struct Local {float scale[4];Quat rotation;Vec3 position;float padding;};
struct World {Vec3 position;float w;Quat rotation;};
struct Tree {uint32_t flags;int parent,child,sibling;};
struct Matrix {float m[3][4];};
uintptr_t ptr(uintptr_t p){uintptr_t v{};readField(p,v);return v;}
bool finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
bool valid(Pose p){const auto q=p.orientation;const float n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;return finite(p.position)&&std::isfinite(n)&&std::abs(n-1)<.02f;}
Matrix matrix(Pose p){
 Matrix m{};const auto x=rotate(p.orientation,{1,0,0}),y=rotate(p.orientation,{0,1,0}),z=rotate(p.orientation,{0,0,1});
 m.m[0][0]=x.x;m.m[1][0]=x.y;m.m[2][0]=x.z;m.m[0][1]=y.x;m.m[1][1]=y.y;m.m[2][1]=y.z;m.m[0][2]=z.x;m.m[1][2]=z.y;m.m[2][2]=z.z;
 m.m[0][3]=p.position.x;m.m[1][3]=p.position.y;m.m[2][3]=p.position.z;return m;
}
Matrix multiply(const Matrix& a,const Matrix& b){Matrix r{};for(unsigned i=0;i<3;++i)for(unsigned j=0;j<4;++j){r.m[i][j]=j==3?a.m[i][3]:0;for(unsigned k=0;k<3;++k)r.m[i][j]+=a.m[i][k]*b.m[k][j];}return r;}
bool inverseMatrix(const Matrix& a,Matrix& out){
 for(const auto& row:a.m)for(float v:row)if(!std::isfinite(v)||std::abs(v)>100)return false;
 const auto& m=a.m;
 const float det=m[0][0]*(m[1][1]*m[2][2]-m[1][2]*m[2][1])-m[0][1]*(m[1][0]*m[2][2]-m[1][2]*m[2][0])+m[0][2]*(m[1][0]*m[2][1]-m[1][1]*m[2][0]);
 if(!std::isfinite(det)||std::abs(det)<.5f||std::abs(det)>1.5f)return false;
 out={};
 for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j){
  const unsigned r1=(j+1)%3,r2=(j+2)%3,c1=(i+1)%3,c2=(i+2)%3;
  out.m[i][j]=(m[r1][c1]*m[r2][c2]-m[r1][c2]*m[r2][c1])/det;
 }
 for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j)out.m[i][3]-=out.m[i][j]*m[j][3];
 return true;
}
float half(uint16_t v){
 const unsigned e=(v>>10)&31,m=v&1023;const float sign=v&32768?-1.f:1.f;
 return e==31?std::numeric_limits<float>::quiet_NaN():sign*std::ldexp(e?1.f+float(m)/1024.f:float(m)/1024.f,e?int(e)-15:-14);
}
struct Candidate {ReloadPartDraw draw;std::vector<Vec3> vertices;bool selected{};};
void findCopies(std::vector<Vec3>& model,std::vector<Candidate>& candidates,std::vector<ReloadPartDraw>& out){
 const auto order=[](Vec3 a,Vec3 b){if(a.x!=b.x)return a.x<b.x;if(a.y!=b.y)return a.y<b.y;return a.z<b.z;};
 const auto equal=[](Vec3 a,Vec3 b){return a.x==b.x&&a.y==b.y&&a.z==b.z;};
 auto normalize=[&](auto& v){std::sort(v.begin(),v.end(),order);v.erase(std::unique(v.begin(),v.end(),equal),v.end());};
 normalize(model);if(model.size()<3)return;
 // A complete duplicate may have split seams or several material sections.
 // Never accept an incomplete subset or combine different drawable records.
 for(size_t i=0;i<candidates.size();){
  const auto slot=candidates[i].draw.slot;std::vector<Vec3> combined;std::vector<ReloadPartDraw> split;
  do{
   auto& c=candidates[i++];if(c.selected||!c.draw.indices)continue;
   if(c.vertices.empty()||!std::binary_search(model.begin(),model.end(),c.vertices.front(),order))continue;
   normalize(c.vertices);
   if(c.vertices.size()<3||!std::includes(model.begin(),model.end(),c.vertices.begin(),c.vertices.end(),order))continue;
   if(c.vertices.size()==model.size())out.push_back(c.draw);
   else{combined.insert(combined.end(),c.vertices.begin(),c.vertices.end());split.push_back(c.draw);}
  }while(i<candidates.size()&&candidates[i].draw.slot==slot);
  if(split.size()>1){normalize(combined);if(combined.size()==model.size())out.insert(out.end(),split.begin(),split.end());}
 }
}
bool bounds(ReloadPartProfile& p,bool cocking=false){
 uintptr_t records=ptr(p.mesh+8);uint32_t count{};if(!readField(p.mesh+0x14,count)||!records||!count||count>128)return false;
 bool found=false;Vec3 lo{100,100,100},hi{-100,-100,-100};const auto toPart=inverse(p.bind);std::vector<Vec3> partVertices,selectedModel;
 std::vector<Candidate> candidates;std::array<bool,1024> selectedBone{};for(auto j:p.joints)selectedBone[j]=true;
 for(unsigned g=0;g<count;++g){
  const auto drawable=ptr(records+g*0x250),instance=ptr(drawable+0x1d0),table=ptr(instance+gameRva(0x188,0x190));uint32_t submeshes{};
  if(!table||!readField(instance+gameRva(0x1c0,0x188),submeshes))continue;submeshes&=0x7fffffff;if(submeshes>128)continue;
  for(unsigned s=0;s<submeshes;++s){
   const auto desc=ptr(table+s*0x400+gameRva(0x3e0,0x3d8));uint32_t vertices{},streams{};
   if(!readField(desc+0x24,vertices)||!vertices||vertices>65536||!readField(desc+0x2c,streams)||streams>16)continue;
   const auto st=ptr(desc+0x38),skin=ptr(desc+0x68);uint32_t weightCount{};
   // One span per vertex, one packed entry per influence. Blended receiver
   // vertices can share a draw with a completely rigid magazine.
   if(!st||!skin||!readField(skin+4,weightCount)||weightCount<vertices||weightCount>vertices*8)continue;
   uintptr_t positions{};unsigned stride{};
   for(unsigned i=0;i<streams;++i){const auto stream=st+i*24;uint16_t step{};uint32_t declaration{},bytes{};
    if(readField(stream+2,step)&&readField(stream+4,bytes)&&readField(ptr(stream+8),declaration)&&bytes==vertices*step&&
       ((step==8&&declaration==0x0a080000)||(step==12&&declaration==0x060c0000))){positions=ptr(stream+16);stride=step;break;}}
   if(!positions)continue;
   struct Span {uint32_t count,offset;};std::vector<Span> spans(vertices);std::vector<unsigned char> positionsData(vertices*stride);
   if(!readMemory(ptr(skin+16),spans.data(),vertices*sizeof(Span))||!readMemory(positions,positionsData.data(),positionsData.size()))continue;
   size_t bytes{};bool safe=true;
   for(auto v:spans){if(!v.count||v.count>8||v.offset%4||v.offset>vertices*32){safe=false;break;}bytes=std::max(bytes,size_t(v.offset)+v.count*4);}
   if(!safe||bytes>size_t(weightCount)*4)continue;std::vector<uint32_t> weights(bytes/4);
   if(!readMemory(ptr(skin+24),weights.data(),bytes))continue;
   Candidate candidate;candidate.draw={table+s*0x400,desc,instance,drawable,records+g*0x250,records,0};
   readField(desc+0x28,candidate.draw.indices);
   for(unsigned v=0;v<vertices;++v){float influence{};
    for(unsigned n=0;n<spans[v].count;++n){const uint32_t packed=weights[spans[v].offset/4+n],bone=packed>>22;
     if(selectedBone[bone])influence+=float(packed&0x3fffff)/4194303.f;}
    if(influence>.0001f&&influence<.9999f)p.rigid=false;
    Vec3 point{};if(stride==12)memcpy(&point,positionsData.data()+v*stride,12);
    else {uint16_t h[3]{};memcpy(h,positionsData.data()+v*stride,6);point={half(h[0]),half(h[1]),half(h[2])};}
    if(!finite(point)||length(point)>2)return false;
    if(!cocking&&p.rigid)candidate.vertices.push_back(point);
    if(influence>.0001f)candidate.selected=true;
    if(influence<.99f)continue;
    if(!cocking&&p.rigid)selectedModel.push_back(point);
    point=transformPoint(toPart,point);if(!finite(point)||length(point)>2)return false;
    lo={std::min(lo.x,point.x),std::min(lo.y,point.y),std::min(lo.z,point.z)};
    hi={std::max(hi.x,point.x),std::max(hi.y,point.y),std::max(hi.z,point.z)};found=true;partVertices.push_back(point);
   }
   if(!cocking&&p.rigid&&!candidate.selected)candidates.push_back(std::move(candidate));
  }
 }
 if(!found||length(hi-lo)<.008f||length(hi-lo)>1.2f)return false;
 if(!cocking&&p.rigid)findCopies(selectedModel,candidates,p.duplicateDraws);
 p.low=lo;p.high=hi;
 // Fit where the fingers actually grasp, rather than the full AABB. A curved
 // rifle magazine's overall center may be empty space near its lower half.
 const float y=lo.y+(hi.y-lo.y)*.35f,band=std::min(.025f,(hi.y-lo.y)*.15f);
 Vec3 a{100,100,100},b{-100,-100,-100};bool section=false;
 for(auto point:partVertices)if(std::abs(point.y-y)<=band){section=true;
  a={std::min(a.x,point.x),std::min(a.y,point.y),std::min(a.z,point.z)};
  b={std::max(b.x,point.x),std::max(b.y,point.y),std::max(b.z,point.z)};}
 if(!section){a=lo;b=hi;}
 p.grasp={(a.x+b.x)*.5f,y,(a.z+b.z)*.5f};p.gripDepth=b.z-a.z;
 // The F90 magazine lies lengthwise over the receiver. The hand wraps
 // around its width; using its 30 cm length floats it beyond the fingers.
 if(p.topFeed)p.gripDepth=hi.x-lo.x;
 p.curl=std::clamp(1.f-std::max(0.f,p.gripDepth-.02f)*5.f,.5f,.92f);
 if(cocking){
  // Rear/top grasp on a REAL weighted surface vertex, not an empty AABB
  // centre (the AK bolt includes a thin side handle and a long carrier).
  const Vec3 wanted{(lo.x+hi.x)*.5f,hi.y,lo.z+(hi.z-lo.z)*.25f};
  float best=100;for(auto v:partVertices){const float d=dot(v-wanted,v-wanted);if(d<best){best=d;p.grasp=v;}}
  p.gripDepth=hi.x-lo.x;
  // Bounded samples from the actual weighted rear/top moving surface, in
  // part space. Contact must not depend on one preselected wrist location.
  std::vector<Vec3> surface;
  for(auto v:partVertices){
   if(p.sideChargingTabs){
    // The protruding left/right tabs lie at the FRONT end of the moving
    // carrier. Both protrude from the F90 and P90 receivers.
    const auto model=transformPoint(p.bind,v);
    if(std::abs(model.x)>.026f&&model.z>.38f)surface.push_back(v);
   }else if(v.z<=lo.z+(hi.z-lo.z)*.75f&&v.y>=lo.y+(hi.y-lo.y)*.4f)surface.push_back(v);
  }
  if(surface.empty())surface.push_back(p.grasp);
  const size_t count=std::min<size_t>(surface.size(),192);
  for(size_t i=0;i<count;++i)p.contactPoints.push_back(surface[i*surface.size()/count]);
 }
 return true;
}
struct Publication {ReloadPartProfile profile;Pose desired;uint64_t serial{};mutable std::atomic<uint64_t> tick;bool modelLocal{},hidden{},rigidRest{};
 bool followsClip{};
 Publication(const ReloadPartProfile& p,Pose d,uint64_t s,uint64_t t,bool local=false,bool hide=false,bool rigid=false):profile(p),desired(d),serial(s),tick(t),modelLocal(local),hidden(hide),rigidRest(rigid){}};
// Empty magazine visibility and slide motion can coexist. Each publisher
// owns one channel; clearing/refreshing it cannot erase the other part.
std::array<std::atomic<std::shared_ptr<const Publication>>,size_t(ReloadPartChannel::Count)> publications;
// Restore the CPU source before the engine releases its own skinning lock.
// Upload/history buffers retain the changed pose and are retired by the game.
struct Saved {uintptr_t anim{},cpu{};unsigned first{};std::vector<std::pair<unsigned,Matrix>> bones;};
thread_local std::vector<Saved> saved;
void collect(const std::shared_ptr<const Publication>& v,uintptr_t anim,uintptr_t cpu,unsigned first,unsigned count,Saved& old,std::vector<std::pair<unsigned,Matrix>>& edits){
 const auto stamp=v?v->tick.load():0;const auto now=GetTickCount64();
 if(!v||v->profile.anim!=anim||!(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive())||now<stamp||now-stamp>100||!cpu||!count||first>=v->profile.total||count>v->profile.total-first)return;
 // A sentinel/no-upload rig has no private destination; never edit it. Both
 // callers run under the native lock and restore before that lock is released.
 const auto upload=ptr(anim+0x240);if(!upload||cpu==upload||ptr(anim+0x220)!=~uintptr_t{})return;
 uintptr_t weapon{};if(!currentReloadPart(v->profile,weapon))return;
 bool hidden=v->hidden;
 if(v->followsClip||hidden){
  short clip{};if(!v->profile.rigid||!readField(weapon+gameRva(0x8c0,0x900),clip)||clip<0||(hidden&&clip!=0))return;
  hidden=clip==0;
 }
 if(!valid(v->desired))return;
 Pose desired=v->desired;
 if(!v->modelLocal){
  World root{};if(!readField(ptr(anim+0x108),root))return;
  const Pose rootPose{root.rotation,root.position};if(!valid(rootPose))return;
  desired=compose(inverse(rootPose),desired);
 }
 // Non-root anim+108 world joints are lazily evaluated: the captured pistol
 // and AK even share the same stale slide entry. Only the locked skin source
 // describes what this upload will render. Skin * bind is the current joint
 // in model space; replace that transform while retaining child animation.
 Matrix delta{};
 if(v->rigidRest&&!hidden){
  // Native shell animations may hide a round with zero scale. A carried,
  // independently weighted single-bone shell uses its verified rest mesh.
  if(!v->profile.rigid)return;
  delta=multiply(matrix(desired),matrix(inverse(v->profile.bind)));
 }else if(hidden){
  // Collapse only the rigid magazine subtree to one finite model-space
  // point. Its triangles have no area; no far-away proxy or asset mutation.
  delta.m[0][3]=v->profile.bind.position.x;delta.m[1][3]=v->profile.bind.position.y;delta.m[2][3]=v->profile.bind.position.z;
 }else{
  Matrix skin{},fromCurrent{};
  if(!readField(cpu+v->profile.joint*sizeof(Matrix),skin)||
     !inverseMatrix(multiply(skin,matrix(v->profile.bind)),fromCurrent))return;
  delta=multiply(matrix(desired),fromCurrent);
 }
 const size_t start=old.bones.size();
 auto append=[&](unsigned index){
  if(index<first||index>=first+count)return true;
  if(std::any_of(old.bones.begin(),old.bones.end(),[&](const auto& b){return b.first==index;}))return false;
  Matrix original{};if(!readField(cpu+index*sizeof(Matrix),original))return false;
  const auto corrected=v->rigidRest?delta:multiply(delta,original);
  for(const auto& row:corrected.m)for(float f:row)if(!std::isfinite(f)||std::abs(f)>100)return false;
  old.bones.emplace_back(index,original);edits.emplace_back(index,corrected);return true;
 };
 if(!std::all_of(v->profile.joints.begin(),v->profile.joints.end(),append)||
    (v->hidden&&!std::all_of(v->profile.hiddenOnlyJoints.begin(),v->profile.hiddenOnlyJoints.end(),append))){
  old.bones.resize(start);edits.resize(start);
 }
}
void apply(uintptr_t anim,uintptr_t cpu,unsigned first,unsigned count){
 Saved old;old.anim=anim;old.cpu=cpu;old.first=first;thread_local std::vector<std::pair<unsigned,Matrix>> edits;
 edits.clear();for(const auto& slot:publications)collect(slot.load(std::memory_order_acquire),anim,cpu,first,count,old,edits);
 if(old.bones.empty())return;
 for(const auto& [index,corrected]:edits)memcpy(reinterpret_cast<void*>(cpu+index*sizeof(Matrix)),&corrected,sizeof(corrected));
 saved.push_back(std::move(old));
 static std::atomic<unsigned> reports{};if(reports.load()<8&&reports.fetch_add(1)<8)logf("ALPHA original reload part skinning anim=%p bones=%zu range=%u+%u; original mesh/material, native stereo/history",(void*)anim,edits.size(),first,count);
}
}
circlevr::Pose ReloadPartProfile::handToPart(float handLength)const{
 // Left wrist +Z follows the palm; -X is controller-up. Align the original
 // part's Y axis with it. Fit the lower half between the actual palm/fingers,
 // leaving the feed end free. Avatar hand size is measured from its rig.
 const auto rotation=circlevr::Quat::fromAxisAngle({0,0,1},1.57079632679f);
 const circlevr::Vec3 palmCenter{0,-handLength*.32f,handLength+gripDepth*.5f};
 return {rotation,palmCenter-circlevr::rotate(rotation,grasp)};
}
bool currentReloadPart(const ReloadPartProfile& p,uintptr_t& weapon){
 weapon=resolveNativeIdentity(p.weapon,[](uintptr_t a,auto& v){return readField(a,v);});
 const auto owner=resolveNativeIdentity(p.owner,[](uintptr_t a,auto& v){return readField(a,v);});
 if(!weapon||!owner||ptr(weapon+0x1a8)!=p.anim||ptr(p.anim+0x18)!=p.skeleton||ptr(p.anim+0xf8)!=p.asset||ptr(weapon+0x198)!=p.mesh)return false;
 NativePlayerSample live{};live.player=owner;live.handle=p.owner.handle;live.generation=p.owner.generation;live.weapon=ptr(owner+gameRva(0x1b28,0x1d88));
 return activeControllerWeapon(live)==weapon&&controllerWeaponIdentity(live,weapon)==p.weapon.handle;
}
enum class PartUse { Magazine, Moving, RoundSeat, RigidItem };
static bool loadPart(uintptr_t weapon,NativeObjectIdentity owner,uint32_t jointHash,ReloadPartProfile& p,bool inventory,PartUse use){
 p={};p.owner=owner;p.weapon={ptr(weapon+0xa8),0};readField(weapon+0xbc,p.weapon.generation);
 p.anim=ptr(weapon+0x1a8);p.asset=ptr(p.anim+0xf8);p.skeleton=ptr(p.anim+0x18);p.mesh=ptr(weapon+0x198);
 int joint{-1};uint32_t section{},treeOffset{},poseOffset{};uint16_t total{},stored{};
 if(!readField(p.skeleton+0x34,p.total)||!p.total||p.total>512)return false;
 if(jointHash){
  const auto names=ptr(p.skeleton+0x58);
  for(unsigned i=1;i<p.total;++i){uint32_t hash{};if(readField(names+i*16,hash)&&hash==jointHash){joint=int(i);break;}}
 }else if(!readField(weapon+gameRva(0xa50,0xa90),joint))return false;
 if(use==PartUse::RoundSeat&&(joint<0||unsigned(joint)>=p.total))joint=0;
 if(!p.weapon.valid()||!p.anim||!p.mesh||joint<0||(joint==0&&use!=PartUse::RoundSeat)||unsigned(joint)>=p.total||
    !readField(p.asset+0x10,total)||total!=p.total||!readField(p.asset+0x12,stored)||!stored||stored>total||
    !readField(p.asset+0x3c,section)||!section||section>0x1000000||
    !readField(p.asset+section+0x14,treeOffset)||!treeOffset||treeOffset>0x1000000||
    !readField(p.asset+0x20,poseOffset)||!poseOffset||poseOffset>0x1000000)return false;
 std::vector<Tree> tree(total);std::vector<Local> locals(stored);std::vector<int> compact(total,-1);
 if(!readMemory(p.asset+section+treeOffset,tree.data(),tree.size()*sizeof(Tree))||!readMemory(p.asset+poseOffset,locals.data(),locals.size()*sizeof(Local)))return false;
 unsigned next{};for(unsigned i=0;i<total;++i)if(!(tree[i].flags&0x40000000))compact[i]=int(next++);if(next!=stored)return false;
 std::vector<Pose> poses(total);std::vector<unsigned char> visited(total);
 std::function<bool(unsigned)> build=[&](unsigned i){if(i>=total||compact[i]<0||visited[i]==1)return false;if(visited[i]==2)return true;visited[i]=1;
  const auto& l=locals[compact[i]];Pose value{l.rotation,l.position};if(!valid(value))return false;
  const int parent=tree[i].parent;if(parent>=0){if(!build(unsigned(parent)))return false;value=compose(poses[parent],value);}poses[i]=value;visited[i]=2;return true;};
 p.joint=unsigned(joint);
 if(use==PartUse::RoundSeat&&(!p.joint||!build(p.joint)||length(poses[p.joint].position)<=.001f)){
  // Without a magazine socket prefer the authored loading-door position.
  // Older rigs with neither socket use the weapon root held in the right hand.
  p.joint=0;const auto names=ptr(p.skeleton+0x58);
  for(unsigned i=1;i<total;++i){uint32_t hash{};
   if(readField(names+i*16,hash)&&hash==0x57401094&&build(i)&&length(poses[i].position)>.001f){p.joint=i;break;}}
 }
 if(!build(p.joint))return false;p.bind=poses[p.joint];
 uint32_t type{};
 if(lostLegacy()&&readField(weapon+0x860,type))type=equippedLegacyAttachmentType(weapon,type);
 if(type==legacyF90Type||type==0x63ece256){
  p.topFeed=use==PartUse::Magazine&&p.joint==16;
  p.sideChargingTabs=use==PartUse::Moving&&jointHash==0x3e0d0961&&p.joint==1;
 }
 if(use!=PartUse::RoundSeat){
  for(unsigned i=0;i<total;++i){int n=int(i);for(unsigned depth=0;depth<total&&n>=0&&unsigned(n)<total;++depth){if(unsigned(n)==p.joint){p.joints.push_back(i);break;}n=tree[n].parent;}}
  if(!bounds(p,use==PartUse::Moving))return false;
 }
 // The authored mag_extra helper can contain a miniature spare magazine.
 // Its independent geometry is not part of the ordinary magazine subtree.
 // Qualify it with the same ownership/geometry reader; never move it into
 // the hand, and never hide blended receiver vertices or unrelated joints.
 if(use==PartUse::Magazine){
  const auto names=ptr(p.skeleton+0x58);bool extraPresent=false;
  for(unsigned i=1;i<p.total;++i){uint32_t hash{};if(readField(names+i*16,hash)&&hash==0x6f9f00b6){extraPresent=true;break;}}
  ReloadPartProfile extra;
  if(extraPresent&&loadWeaponMovingPart(weapon,owner,0x6f9f00b6,extra,inventory)&&extra.rigid)
   std::set_difference(extra.joints.begin(),extra.joints.end(),p.joints.begin(),p.joints.end(),std::back_inserter(p.hiddenOnlyJoints));
 }
 if(inventory){
  const auto live=inventoryReloadOwner(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),weapon,[](uintptr_t a,auto& v){return readField(a,v);},-1,lostLegacy());
  if(!live.valid()||live.player!=owner||live.weapon!=p.weapon||ptr(weapon+0x1a8)!=p.anim||ptr(p.anim+0x18)!=p.skeleton||ptr(p.anim+0xf8)!=p.asset||ptr(weapon+0x198)!=p.mesh)return false;
 }else {uintptr_t live{};if(!currentReloadPart(p,live)||live!=weapon)return false;}
 static std::atomic<uint64_t> nextRevision{};p.revision=++nextRevision;
 logf("ALPHA original reload part prepared weapon=%p joint=%u size=(%.3f %.3f %.3f) well=(%.3f %.3f %.3f); native owned geometry",(void*)weapon,p.joint,p.high.x-p.low.x,p.high.y-p.low.y,p.high.z-p.low.z,p.bind.position.x,p.bind.position.y,p.bind.position.z);return true;
}
bool loadWeaponMovingPart(uintptr_t weapon,NativeObjectIdentity owner,uint32_t jointHash,ReloadPartProfile& p,bool inventory){
 return loadPart(weapon,owner,jointHash,p,inventory,jointHash?PartUse::Moving:PartUse::Magazine);
}
bool loadRifleMagazine(uintptr_t weapon,NativeObjectIdentity owner,ReloadPartProfile& p,bool inventory){
 if(loadWeaponMovingPart(weapon,owner,0,p,inventory))return true;
 int index{-1};
 if(readField(weapon+gameRva(0xa50,0xa90),index)&&index<=0&&loadPart(weapon,owner,0xdc9b1e89,p,inventory,PartUse::Magazine))return true;
 // Some rifles use the separate p90_mag joint of the shared long-gun rig.
 return loadPart(weapon,owner,0xa132cbcf,p,inventory,PartUse::Magazine);
}
bool loadRifleRoundSeat(uintptr_t weapon,NativeObjectIdentity owner,ReloadPartProfile& p,bool inventory){
 return loadPart(weapon,owner,0,p,inventory,PartUse::RoundSeat);
}
bool loadRocketReloadPart(uintptr_t weapon,NativeObjectIdentity owner,ReloadPartProfile& p,bool inventory){
 // The original rocket has a single independently weighted bone. The other
 // moving parts of the launcher must remain attached during pickup.
 return loadPart(weapon,owner,0x9804f130,p,inventory,PartUse::RigidItem)&&p.rigid&&p.joints.size()==1;
}
bool loadReloadPart(uintptr_t weapon,NativeObjectIdentity owner,ReloadPartProfile& p){return loadWeaponMovingPart(weapon,owner,0,p);}
bool loadInventoryReloadPart(uintptr_t weapon,NativeObjectIdentity owner,ReloadPartProfile& p){return loadWeaponMovingPart(weapon,owner,0,p,true);}
void publishReloadPart(const ReloadPartProfile& p,const Pose& pose,uint64_t serial,uint64_t tick,ReloadPartChannel channel){publications[size_t(channel)].store(std::make_shared<Publication>(p,pose,serial,tick),std::memory_order_release);}
void publishCarriedRigidPart(const ReloadPartProfile& p,const Pose& pose,uint64_t serial,uint64_t tick,ReloadPartChannel channel){publications[size_t(channel)].store(std::make_shared<Publication>(p,pose,serial,tick,false,false,true),std::memory_order_release);}
void publishCockingPart(const ReloadPartProfile& p,const Pose& pose,uint64_t serial,uint64_t tick){publications[size_t(ReloadPartChannel::Cocking)].store(std::make_shared<Publication>(p,pose,serial,tick,true),std::memory_order_release);}
void publishRigidCockingPart(const ReloadPartProfile& p,const Pose& pose,uint64_t serial,uint64_t tick){publications[size_t(ReloadPartChannel::Cocking)].store(std::make_shared<Publication>(p,pose,serial,tick,true,false,true),std::memory_order_release);}
void publishHiddenReloadPart(const ReloadPartProfile& p,uint64_t serial,uint64_t tick){
 auto& slot=publications[size_t(ReloadPartChannel::Magazine)];const auto v=slot.load(std::memory_order_acquire);
 if(v&&v->hidden&&p.revision&&v->profile.revision==p.revision&&v->serial==serial){
  if(tick>v->tick.load())v->tick.store(tick);return;
 }
 slot.store(std::make_shared<Publication>(p,p.bind,serial,tick,true,true),std::memory_order_release);
}
void publishIdleRocket(const ReloadPartProfile& p,uint64_t serial,uint64_t tick){
 auto& slot=publications[size_t(ReloadPartChannel::Magazine)];const auto v=slot.load(std::memory_order_acquire);
 if(v&&v->followsClip&&p.revision&&v->profile.revision==p.revision&&v->serial==serial){
  if(tick>v->tick.load())v->tick.store(tick);return;
 }
 auto publication=std::make_shared<Publication>(p,p.bind,serial,tick,true,false,true);
 publication->followsClip=true;slot.store(publication,std::memory_order_release);
}
void clearReloadPart(ReloadPartChannel channel){publications[size_t(channel)].store({},std::memory_order_release);}
void reloadPartSkinning(uintptr_t anim){for(const auto& slot:publications){const auto p=slot.load();if(p&&p->profile.anim==anim){apply(anim,ptr(anim+0x230),0,p->profile.total);return;}}}
void restoreReloadPartSkinning(uintptr_t anim){
 if(saved.empty()||saved.back().anim!=anim)return;auto old=std::move(saved.back());saved.pop_back();
 for(const auto& [index,value]:old.bones)memcpy(reinterpret_cast<void*>(old.cpu+index*sizeof(Matrix)),&value,sizeof(value));
}
void reloadPartDeferred(uintptr_t command,uintptr_t lock){
 const auto anim=lock-0x220;
 bool published=false;for(const auto& slot:publications){const auto p=slot.load();if(p&&p->profile.anim==anim)published=true;}
 if(!published)return;
 uint32_t opcode{},first{},count{};uintptr_t source{},dest{},held{};
 if(!readField(command,opcode)||opcode!=0xa001a||ptr(command+24)!=lock||!readField(lock,held)||held!=~uintptr_t{}||
    !readField(command+8,source)||!readField(command+16,dest)||!readField(command+32,first)||!readField(command+36,count))return;
 const auto cpu=ptr(anim+0x230);if(source!=cpu+first*sizeof(Matrix)||dest!=ptr(anim+0x240)+first*sizeof(Matrix))return;
 apply(anim,cpu,first,count);
}
void restoreReloadPartDeferred(uintptr_t lock){restoreReloadPartSkinning(lock-0x220);}
bool suppressReloadPartDraw(uintptr_t submesh,uint64_t indices){
 const auto v=publications[size_t(ReloadPartChannel::Magazine)].load(std::memory_order_acquire);
 if(!v||(!v->hidden&&v->modelLocal)||v->profile.duplicateDraws.empty())return false;
 const auto it=std::find_if(v->profile.duplicateDraws.begin(),v->profile.duplicateDraws.end(),[&](const auto& d){return d.submesh==submesh&&d.indices==indices;});
 if(it==v->profile.duplicateDraws.end())return false;
 const auto stamp=v->tick.load();const auto now=GetTickCount64();uintptr_t weapon{};
 if(!(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive())||now<stamp||now-stamp>100||!currentReloadPart(v->profile,weapon))return false;
 short clip{};if(v->hidden&&(!readField(weapon+gameRva(0x8c0,0x900),clip)||clip!=0))return false;
 const auto& d=*it;unsigned count{};
 return ptr(v->profile.mesh+8)==d.records&&ptr(d.slot)==d.drawable&&ptr(d.drawable+0x1d0)==d.instance&&
  ptr(submesh+gameRva(0x3e8,0x3e0))==d.instance&&ptr(submesh+gameRva(0x3e0,0x3d8))==d.descriptor&&readField(submesh+gameRva(0,0xa4),count)&&count==d.indices;
}
}
