// Run the production deferred-output callback against local owned buffers.
// No injected process, OpenXR, native functions or game writes.
#include "../src/weapon_grip.cpp"
#include <cstdio>
#include <stdexcept>
#include <thread>
#include <semaphore>
void logf(const char*,...){}
bool lostLegacyFirstPersonActive(){return false;}
uint32_t thief::equippedLegacyAttachmentType(uintptr_t,uint32_t type){return type;}
namespace thief {
NativePlayerSample fixture;FingerGestureSample gesture;bool empty=true;
// This fixture exercises the finger upload with the magazine and slide inactive.
void reloadPartSkinning(uintptr_t){}
void restoreReloadPartSkinning(uintptr_t){}
void reloadPartDeferred(uintptr_t,uintptr_t){}
void restoreReloadPartDeferred(uintptr_t){}
void manualReloadNativeRendererReady(bool){}
void manualCockingRendererReady(bool){}
NativePlayerSample observeNativePlayer(uintptr_t,bool){return fixture;}
NativePlayerSample observeNativePlayer(){return fixture;}
bool unarmedFingerGesture(const NativePlayerSample& p){return empty&&proceduralFingerContext(p.body,p.state);}
FingerGestureSample fingerGesture(const NativePlayerSample& p){return empty&&proceduralFingerContext(p.body,p.state)?gesture:FingerGestureSample{};}
bool firstPersonActive(){return true;}
uintptr_t activeControllerWeapon(const NativePlayerSample&){return 0;}
uintptr_t controllerWeaponIdentity(const NativePlayerSample&,uintptr_t){return 0;}
bool firstPersonView(const NativePlayerSample&,circlevr::Pose&){return false;}
}
void require(bool value,const char* msg){if(!value)throw std::runtime_error(msg);}
int main(){try{
 using namespace thief;
 std::array<unsigned char,0x1b90> actor{};std::array<unsigned char,0x280> anim{};std::array<uintptr_t,2> node{};
 auto put=[](auto& b,size_t n,const auto& v){memcpy(reinterpret_cast<unsigned char*>(b.data())+n,&v,sizeof(v));};
 node[1]=uintptr_t(actor.data());put(actor,0xbc,uint32_t(7));put(actor,0x1a8,uintptr_t(anim.data()));
 fixture.player=uintptr_t(actor.data());fixture.handle=uintptr_t(node.data());fixture.generation=7;
 fixture.body=BodyContext::OnFoot;strcpy_s(fixture.state,".?AVMove@Player@@");
 auto identity=transform(Local{{1,1,1,0},Quat::identity(),{0,0,0},0});
 std::array<Matrix,3> matrices{identity,identity,identity},upload=matrices,previous=matrices;
 std::array<unsigned char,40> command{};
 put(anim,0x230,uintptr_t(matrices.data()));put(anim,0x240,uintptr_t(upload.data()));
 put(anim,0x220,~uintptr_t{});
 put(command,0,uint32_t(0xa001a));put(command,8,uintptr_t(&matrices[2]));
 put(command,16,uintptr_t(&upload[2]));put(command,24,uintptr_t(anim.data())+0x220);
 put(command,32,uint32_t(2));put(command,36,uint32_t(1));
 auto& s=state;s={};s.player=fixture.player;s.handle=fixture.handle;s.generation=7;s.anim=uintptr_t(anim.data());
 s.gestureQualified=true;s.total=3;s.palm[0]=0;s.palm[1]=1;s.palmBind[0]=s.palmBind[1]=identity;
 Finger f{};f.index=2;f.hand=0;f.inverseBind=identity;f.curl=1.25f;f.gestureBone=true;
 f.reference=Local{{1,1,1,0},Quat::identity(),{0,0,0},0};s.fingers.push_back(f);
 gesture.owner=playerIdentity(fixture);gesture.active[0]=true;gesture.curl[0]=.8f;installed=fingerOutputInstalled=true;
 safetyhook::Context early{},output{};early.r14=s.anim;
 output.rdi=s.anim+0x220;output.r12=uintptr_t(command.data());
 const auto expected=transform(Local{{1,1,1,0},proceduralFingerRotation(Quat::identity(),1.25f,.8f,0,false),{0,0,0},0});
 auto nativeCopy=[&]{memcpy(&upload[2],&matrices[2],sizeof(Matrix));};
 for(unsigned frame=0;frame<12;++frame){
  matrices[2]=identity;s.gestureFrame=frame%2;s.armsApplied=false;s.gestureHands={false,false};s.updated=0;
  skinningGrip(early);upload=matrices;
  require(std::abs(upload[2].m[1][1]-expected.m[1][1])<.00001f,"initial whole-skeleton copy retains gesture if no deferred work");
  // The deferred secondary segment overwrites the early pose, even after
  // the mesh has already bound this buffer. Fix at its locked output command.
  matrices[2]=identity;outputSkinningGesture(output);
  require(upload[2].m[1][1]==expected.m[1][1],"callback leaves GPU upload ownership to native copy");
  nativeCopy();require(std::abs(upload[2].m[1][1]-expected.m[1][1])<.00001f,"deferred segment must publish controller curl");
  require(previous[2].m[1][1]==1&&matrices[0].m[1][1]==1,"history and non-finger joints untouched");
 }
 matrices[0].m[0][3]=.25f;matrices[2]=identity;outputSkinningGesture(output);nativeCopy();
 require(std::abs(upload[2].m[0][3]-.25f)<.00001f,"curl follows current native palm");
 // No thread-local deduplication: identical addresses on another worker are
 // still a new output command and must replace a newly authored idle pose.
 std::binary_semaphore runOutput(0),done(0);bool migrated=true;
 std::thread worker([&]{for(unsigned frame=0;frame<4;++frame){runOutput.acquire();outputSkinningGesture(output);nativeCopy();done.release();}});
 for(unsigned frame=0;frame<4;++frame){matrices[2]=identity;runOutput.release();done.acquire();
  migrated=migrated&&std::abs(upload[2].m[1][1]-expected.m[1][1])<.00001f;}
 worker.join();require(migrated,"worker migration and address reuse cannot skip a new pose");
 for(const char* contact:{".?AVEdge@Player@@",".?AVFreeRope@Player@@",".?AVInvestigate@Player@@"}){
  strcpy_s(fixture.state,contact);fixture.body=classifyNativeBody(contact);matrices[2]=identity;outputSkinningGesture(output);nativeCopy();
  require(upload[2].m[1][1]==1,"contact/prop pose wins before next input poll");
 }
 strcpy_s(fixture.state,".?AVMove@Player@@");fixture.body=BodyContext::OnFoot;
 s.supportHeld=true;outputSkinningGesture(output);require(matrices[2].m[1][1]==1,"current animation support contact wins even before input publication");s.supportHeld=false;
 empty=false;outputSkinningGesture(output);require(matrices[2].m[1][1]==1,"weapon blocks stale empty-hand pose");empty=true;
 gesture.active[0]=false;outputSkinningGesture(output);require(matrices[2].m[1][1]==1,"inactive tracking retains native pose");gesture.active[0]=true;
 put(command,16,uintptr_t(&previous[2]));outputSkinningGesture(output);require(matrices[2].m[1][1]==1,"history destination rejected");put(command,16,uintptr_t(&upload[2]));
 put(command,36,uint32_t(5));outputSkinningGesture(output);require(matrices[2].m[1][1]==1,"out-of-range segment rejected");put(command,36,uint32_t(1));
 put(anim,0x220,uintptr_t(0));outputSkinningGesture(output);require(matrices[2].m[1][1]==1,"unlocked output rejected");put(anim,0x220,~uintptr_t{});
 put(command,8,uintptr_t(matrices.data()));outputSkinningGesture(output);require(matrices[2].m[1][1]==1,"offset source must match firstJoint");put(command,8,uintptr_t(&matrices[2]));
 // Epilogue: a mesh LOD requests 0xbb and omits segment 2 (0x04).
 // Reproduce registration, delayed execution, and native buffer rotation.
 std::array<unsigned char,48> tail{};
 std::array<unsigned char,3*32> streams{};
 put(tail,0,uint32_t(0xa001a));put(tail,8,uintptr_t(&matrices[2]));put(tail,16,uintptr_t(&upload[2]));
 put(tail,24,s.anim+0x220);put(tail,32,uint32_t(2));put(tail,36,uint32_t(1));put(tail,40,uint32_t(0x20005));
 put(streams,64,uintptr_t(tail.data()));put(streams,64+12,uint32_t(12));
 s.skeleton=0x1234;s.fingerFirst=2;s.fingerSegment=2;scheduledFingerAnim=s.anim;
 DeferredPoseRecord record{s.anim,uintptr_t(streams.data()),0,s.skeleton,0,0,uintptr_t(matrices.data()),0,uintptr_t(upload.data()),0,s.anim+0x220};
 safetyhook::Context publish{};publish.rsi=uintptr_t(&record);publish.rbp=s.anim;
 auto registerJob=[&]{requestCassieFingers(publish);};
 record.completed=4;registerJob();require(record.requested==0,"disabled or already completed segment retained");
 record.completed=0;put(tail,40,uint32_t(0));registerJob();require(record.requested==0,"unrecognized output stays native");put(tail,40,uint32_t(0x20005));
 empty=false;registerJob();require(record.requested==0,"no free-hand registration during native contact");empty=true;
 record.owner++;registerJob();require(record.requested==0,"another animation owner remains native");record.owner--;
 gesture.tick=GetTickCount64();registerJob();record.requested|=0xbb;require(record.requested==0xbf&&record.completed==0,"real finger job survives a missing LOD request");
 gesture.curl[0]=0;matrices[2]=identity;skinningGrip(early);
 require(matrices[2].m[1][1]==expected.m[1][1],"both full and deferred copies use the registered frame's input");
 matrices[2]=identity;
 auto newerCpu=matrices,newerUpload=upload;
 put(anim,0x238,uintptr_t(matrices.data()));put(anim,0x248,uintptr_t(upload.data()));
 put(anim,0x230,uintptr_t(newerCpu.data()));put(anim,0x240,uintptr_t(newerUpload.data()));
 output.r12=uintptr_t(tail.data());gesture.curl[0]=0;matrices[2]=identity;outputSkinningGesture(output);
 require(matrices[2].m[1][1]==expected.m[1][1]&&newerCpu[2].m[1][1]==1,"delayed job uses captured grip under its own lock");
 require(upload[2].m[1][1]==1,"historical upload is never directly edited");nativeCopy();
 require(upload[2].m[1][1]==expected.m[1][1],"native delayed copy receives its own frame's fist");
 output.r12=uintptr_t(command.data());matrices[2]=identity;outputSkinningGesture(output);
 require(matrices[2].m[1][1]==1,"same historical operands from another command are rejected");
 output.r12=uintptr_t(tail.data());put(anim,0x248,uintptr_t(previous.data()));outputSkinningGesture(output);
 require(matrices[2].m[1][1]==1,"expired native job cannot claim a recycled output");
 put(anim,0x248,uintptr_t(upload.data()));empty=false;outputSkinningGesture(output);
 require(matrices[2].m[1][1]==1,"contact cancels pending gesture");empty=true;
 ++gesture.bindingsEpoch;outputSkinningGesture(output);
 require(matrices[2].m[1][1]==1,"changed controller bindings cancel pending gesture");
 put(anim,0x230,uintptr_t(matrices.data()));put(anim,0x240,uintptr_t(upload.data()));output.r12=uintptr_t(command.data());gesture.curl[0]=.8f;
 put(actor,0xbc,uint32_t(8));outputSkinningGesture(output);require(matrices[2].m[1][1]==1,"reused owner generation rejected");
 puts("Production finger output: deferred native rewrite, current palms, segment bounds, native lock, history isolation, worker migration and owner/contact guards passed.");return 0;
 }catch(const std::exception& e){printf("Finger upload failed: %s\n",e.what());return 1;}}
