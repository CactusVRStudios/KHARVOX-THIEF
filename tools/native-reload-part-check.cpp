// Production geometry selection and skinning, replaying captured native data
// into PRIVATE memory in this test process. No game injection or writes.
#include "../src/native_reload_part.cpp"
#include "cocking_grip.hpp"
#include "manual_cocking_policy.hpp"
#include "shotgun_reload.hpp"
#include "manual_sniper.hpp"
#include <fstream>
#include <set>
#include <cstdio>
#include <stdexcept>
void logf(const char*,...){}
bool lostLegacyFirstPersonActive(){return false;}
uint32_t thief::equippedLegacyAttachmentType(uintptr_t,uint32_t type){return type;}
namespace thief {
uintptr_t fixtureWeapon{};
bool firstPersonActive(){return true;}
uintptr_t activeControllerWeapon(const NativePlayerSample&){return fixtureWeapon;}
uintptr_t controllerWeaponIdentity(const NativePlayerSample&,uintptr_t w){return w==fixtureWeapon?ptr(w+0xa8):0;}
}
void require(bool v,const char* text){if(!v)throw std::runtime_error(text);}
template<class T>void write(uintptr_t p,T value){memcpy((void*)p,&value,sizeof(value));}
circlevr::Vec3 vertex(const thief::Matrix& m,circlevr::Vec3 p){
 return {m.m[0][0]*p.x+m.m[0][1]*p.y+m.m[0][2]*p.z+m.m[0][3],
         m.m[1][0]*p.x+m.m[1][1]*p.y+m.m[1][2]*p.z+m.m[1][3],
         m.m[2][0]*p.x+m.m[2][1]*p.y+m.m[2][2]*p.z+m.m[2][3]};
}
int main(int argc,char** argv){try{
 using namespace thief;using namespace circlevr;
 require(manualReloadCompletionRva(ManualReloadItem::LauncherRound,true)==manualReloadCompletionRva(ManualReloadItem::RifleRound,true)&&
         carriedShells(ManualReloadItem::LauncherRound),"launcher carries a real shell and dispatches one round");

 // Multiple material sections and duplicate seam vertices; incomplete groups stay visible.
 std::vector<Vec3> model{{0,0,0},{1,0,0},{0,1,0},{0,0,1}};
 Candidate c1{},c2{},stray{};c1.draw.slot=c2.draw.slot=1;stray.draw.slot=2;c1.draw.indices=c2.draw.indices=stray.draw.indices=3;
 c1.vertices={model[0],model[1],model[2],model[1]};c2.vertices={model[1],model[2],model[3]};stray.vertices=c1.vertices;
 std::vector<Candidate> sections{c1,c2,stray};std::vector<ReloadPartDraw> copies;findCopies(model,sections,copies);
 require(copies.size()==2&&copies[0].slot==1&&copies[1].slot==1,"only complete same-drawable split duplicate suppressed");
 std::ifstream f(argc>1?argv[1]:"research/native-magazine/original-parts.bin",std::ios::binary);require(bool(f),"fixture present");
 const uint32_t jointHash=argc>2?uint32_t(std::strtoul(argv[2],nullptr,0)):0;
 auto get=[&](auto& v){f.read((char*)&v,sizeof(v));require(bool(f),"complete fixture");};
 uint32_t magic{},nw{},nb{};uintptr_t owner{};get(magic);get(owner);get(nw);get(nb);
 require(magic==0x31504c52&&nw>0&&nw<=2&&nb<4096,"bounded native fixture");
 std::vector<uintptr_t> weapons(nw);for(auto& w:weapons)get(w);
 struct Block{uintptr_t at;std::vector<char> data;};std::vector<Block> blocks;std::set<uintptr_t> pages;
 for(unsigned i=0;i<nb;++i){uintptr_t at{};uint32_t n{};get(at);get(n);require(n&&n<16000000,"bounded block");
  Block b{at,std::vector<char>(n)};f.read(b.data.data(),n);require(bool(f),"complete block");blocks.push_back(std::move(b));
  for(auto page=at&~uintptr_t(65535);page<at+n;page+=65536)pages.insert(page);
 }
 for(auto p:pages)require(VirtualAlloc((void*)p,65536,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)==(void*)p,"private replay address available");
 for(const auto& b:blocks)memcpy((void*)b.at,b.data.data(),b.data.size());
 uint32_t gen{};readField(owner+0xbc,gen);NativeObjectIdentity actor{ptr(owner+0xa8),gen};
 for(auto weapon:weapons){
  if(argc>3&&weapon!=uintptr_t(std::strtoull(argv[3],nullptr,0)))continue;
  if(argc>2&&std::string(argv[2])=="shotgun"){
   fixtureWeapon=weapon;ShotgunReloadParts shells;ReloadPartProfile part;bool usesShells{};
   require(prepareShotgunReload(weapon,actor,false,part,shells,usesShells)&&usesShells,"four original shotgun shells and native muzzle");
   ShotgunReloadParts single;
   require(loadShotgunParts(weapon,actor,single,false,0xad18784e)&&single.count==1&&single.shells[0].joint==11,"single launcher round uses the full cartridge joint");
   require(shells.count==4,"standard shotgun still carries four shells");
   const auto& p=shells.shells[0];const auto nativeCpu=ptr(p.anim+0x230);
   std::vector<Matrix> original(p.total),cpu(p.total),upload(p.total);
   require(readMemory(nativeCpu,original.data(),original.size()*sizeof(Matrix)),"shotgun skin fixture");cpu=original;
   write(p.anim+0x230,uintptr_t(cpu.data()));write(p.anim+0x240,uintptr_t(upload.data()));write(p.anim+0x220,~uintptr_t{});
   World root{};readField(ptr(p.anim+0x108),root);const Pose rootPose{root.rotation,root.position};
   const Pose hand=compose(rootPose,Pose{Quat::fromAxisAngle({0,1,0},.7f),{-.3f,.2f,.1f}});
   for(unsigned eye=0;eye<2;++eye){
    if(eye==1){for(const auto& s:shells.shells)cpu[s.joint]={};original=cpu;} // Native animation can hide shells by zero scaling.
    for(unsigned i=0;i<4;++i)publishCarriedRigidPart(shells.shells[i],compose(hand,shotgunShellInHand(shells.shells[i],i,.065f)),1,GetTickCount64(),shotgunChannel(i));
    reloadPartSkinning(p.anim);require(saved.size()==1&&saved[0].bones.size()==4,"all four shell bones updated together");
    for(unsigned i=0;i<4;++i){const auto& s=shells.shells[i];
     const auto target=compose(inverse(rootPose),compose(hand,shotgunShellInHand(s,i,.065f)));
     const auto point=(s.low+s.high)*.5f;
     require(length(vertex(cpu[s.joint],transformPoint(s.bind,point))-transformPoint(target,point))<.0005f,"real shell geometry follows palm");
    }
    for(unsigned i=0;i<p.total;++i)if(i<11||i>14)require(!memcmp(&cpu[i],&original[i],sizeof(Matrix)),"receiver and pump unchanged");
    restoreReloadPartSkinning(p.anim);require(!memcmp(cpu.data(),original.data(),cpu.size()*sizeof(Matrix)),"shell edits restored after upload");
   }
   clearShotgunParts();reloadPartSkinning(p.anim);require(saved.empty(),"insertion/cancel clears all shells");
   require(shotgunInsertionContact({0,0,.2f},{0,0,0},{0,0,.5f},1),"barrel contact accepted");
   require(!shotgunInsertionContact({.2f,0,.2f},{0,0,0},{0,0,.5f},1),"distant hand rejected");
   require(!shotgunInsertionContact({0,0,.2f},{0,0,0},{0,0,.5f},0),"invalid scale rejected");
   printf("Shotgun bundle: four native shells, palm placement, both eyes, unchanged receiver/pump, restore/cancel and barrel contact passed.\n");continue;
  }
  fixtureWeapon=weapon;ReloadPartProfile p;
  if(argc>2&&std::string_view(argv[2])=="rocket"){
   require(loadRocketReloadPart(weapon,actor,p),"original independently weighted rocket");
   const auto cpu=ptr(p.anim+0x230);std::vector<Matrix> original(p.total),upload(p.total);
   require(readMemory(cpu,original.data(),p.total*sizeof(Matrix)),"RPG skin matrices");
   write(p.anim+0x240,uintptr_t(upload.data()));write(p.anim+0x220,~uintptr_t{});
   World root{};readField(ptr(p.anim+0x108),root);const Pose rootPose{root.rotation,root.position};
   const Pose target{{0,0,0,1},{-.25f,.3f,.12f}};
   for(bool collapsed:{false,true}){
    if(collapsed){original[p.joint]={};write(cpu+p.joint*sizeof(Matrix),Matrix{});}
    publishCarriedRigidPart(p,compose(rootPose,target),3,GetTickCount64(),ReloadPartChannel::Magazine);
    reloadPartSkinning(p.anim);
    require(saved.size()==1&&saved[0].bones.size()==1&&saved[0].bones[0].first==p.joint,"only carried rocket moves");
    require(readMemory(cpu,upload.data(),p.total*sizeof(Matrix)),"sample carried rocket");
    require(length(vertex(upload[p.joint],transformPoint(p.bind,p.grasp))-transformPoint(target,p.grasp))<.001f,"rocket follows the inventory gesture even when hidden");
    restoreReloadPartSkinning(p.anim);
    require(!memcmp((void*)cpu,original.data(),p.total*sizeof(Matrix)),"native RPG pose restored after eye upload");
   }
   publishIdleRocket(p,4,GetTickCount64());
   for(short clip:{short(1),short(0),short(1)}){
    write(weapon+0x8c0,clip);
    reloadPartSkinning(p.anim);require(saved.size()==1,"RPG ammo state submitted to eye");
    Matrix drawn{};require(readField(cpu+p.joint*sizeof(Matrix),drawn),"RPG eye pose");
    for(auto point:{p.high,p.low}){
     const auto modelPoint=transformPoint(p.bind,point);
     require(length(vertex(drawn,modelPoint)-(clip?modelPoint:p.bind.position))<.001f,"loaded rocket in authored pose or hidden immediately after shot");
    }
    restoreReloadPartSkinning(p.anim);require(!memcmp((void*)cpu,original.data(),p.total*sizeof(Matrix)),"idle RPG restores source");
   }
   clearReloadPart();reloadPartSkinning(p.anim);require(saved.empty(),"cancelling releases original rig");
   puts("RPG pickup, loaded checkpoint, immediate empty/refill and eye uploads passed.");continue;
  }
  if(argc>2&&std::string_view(argv[2])=="rifle-feed"){
   ReloadPartProfile magazine,seat;uintptr_t live{};
   require(loadRifleMagazine(weapon,actor,magazine),"captured detachable magazine");
   require(loadRifleRoundSeat(weapon,actor,seat)&&currentReloadPart(seat,live)&&live==weapon,"owned single-round seat");
   require(seat.joints.empty()&&length(seat.bind.position-magazine.bind.position)<.0001f,"round targets the socket without moving any geometry");
   int previousIndex{};require(readField(weapon+0xa50,previousIndex),"magazine socket index");
   write(weapon+0xa50,-1);
   require(loadRifleMagazine(weapon,actor,p)&&p.joint==magazine.joint,"named magazine with no cached index");
   const auto jointName=ptr(p.skeleton+0x58)+p.joint*16;uint32_t originalName{};
   require(readField(jointName,originalName),"fixture magazine name");
   write(jointName,0xa132cbcFu);
   require(loadRifleMagazine(weapon,actor,p)&&p.joint==magazine.joint,"alternate weighted magazine joint");
   write(jointName,originalName);
   const auto records=ptr(seat.mesh+8);write(seat.mesh+8,uintptr_t{});
   require(!loadRifleMagazine(weapon,actor,p),"unavailable mesh cannot supply a magazine");
   require(loadRifleRoundSeat(weapon,actor,seat)&&seat.joints.empty(),"single round can be inserted with no magazine index or geometry");
   fixtureWeapon=0;require(!currentReloadPart(seat,live),"single round invalid after stow");
   fixtureWeapon=weapon;write(seat.mesh+8,records);write(weapon+0xa50,previousIndex);
   printf("Owned magazine and loose-round seat passed, including missing magazine and stowing.\n");continue;
  }
  if(argc>2&&std::string(argv[2])=="shotgun-magazine"){
   ShotgunReloadParts shells;bool usesShells{};
   require(!prepareShotgunReload(weapon,actor,false,p,shells,usesShells),"box-fed rig has no four-shell bundle");
   require(prepareShotgunReload(weapon,actor,true,p,shells,usesShells)&&!usesShells&&p.rigid&&p.joint==2,"box-fed shotgun selects its rigid magazine from a blended draw");
   require(p.hiddenOnlyJoints==std::vector<unsigned>{15},"separate miniature magazine recognized");
  }
  const bool loaded=loadWeaponMovingPart(weapon,actor,jointHash,p);
  if(argc>2&&std::string(argv[2])=="audit"){
   uint32_t type{};readField(weapon+0x820,type);
   printf("Magazine audit type=%08x supported=%d rigid=%d extraJoints=%zu duplicateDraws=%zu\n",type,loaded,loaded&&p.rigid,p.hiddenOnlyJoints.size(),p.duplicateDraws.size());
   if(loaded&&p.rigid&&!p.hiddenOnlyJoints.empty()){
    const auto nativeCpu=ptr(p.anim+0x230);std::vector<Matrix> original(p.total),cpu(p.total),upload(p.total);
    require(readMemory(nativeCpu,original.data(),original.size()*sizeof(Matrix)),"audit skin readable");cpu=original;
    write(p.anim+0x230,uintptr_t(cpu.data()));write(p.anim+0x240,uintptr_t(upload.data()));write(p.anim+0x220,~uintptr_t{});
    short clip{};readField(weapon+0x8c0,clip);write(weapon+0x8c0,short(0));
    publishHiddenReloadPart(p,1,GetTickCount64());reloadPartSkinning(p.anim);require(!saved.empty(),"audit hide applied");
    for(auto joint:p.hiddenOnlyJoints)for(Vec3 point:{Vec3{},Vec3{.1f,.2f,.3f}})
     require(length(vertex(cpu[joint],point)-p.bind.position)<1e-6f,"every extra magazine has zero triangle area");
    restoreReloadPartSkinning(p.anim);require(!memcmp(cpu.data(),original.data(),cpu.size()*sizeof(Matrix)),"audit restores all bones");
    write(weapon+0x8c0,short(1));reloadPartSkinning(p.anim);require(saved.empty(),"audit refill restores extras");
    clearReloadPart();write(weapon+0x8c0,clip);
   }
   continue;
  }
  require(loaded,"production reader accepts original weapon fixture");
  if(argc>4&&std::string(argv[4])=="duplicate"){
   require(p.duplicateDraws.size()==1,"exact rigid magazine duplicate found in live AK geometry");
   require(!p.hiddenOnlyJoints.empty(),"authored miniature mag_extra geometry found");
   const auto nativeCpu=ptr(p.anim+0x230);std::vector<Matrix> original(p.total),cpu(p.total),upload(p.total);
   require(readMemory(nativeCpu,original.data(),original.size()*sizeof(Matrix)),"miniature fixture skin readable");cpu=original;
   write(p.anim+0x230,uintptr_t(cpu.data()));write(p.anim+0x240,uintptr_t(upload.data()));write(p.anim+0x220,~uintptr_t{});
   const auto d=p.duplicateDraws[0];short clip{};readField(weapon+0x8c0,clip);write(weapon+0x8c0,short(0));
   publishHiddenReloadPart(p,1,GetTickCount64());
   require(suppressReloadPartDraw(d.submesh,d.indices),"empty rigid copy suppressed");
   auto hidden=publications[0].load();publishHiddenReloadPart(p,1,GetTickCount64());
   require(hidden==publications[0].load(),"heartbeat reuses hidden profile");
   fixtureWeapon=0;require(!suppressReloadPartDraw(d.submesh,d.indices),"stowing immediately stops draw suppression");
   fixtureWeapon=weapon;require(suppressReloadPartDraw(d.submesh,d.indices),"redrawing same empty magazine hides it again");
   for(unsigned eye=0;eye<2;++eye){
    reloadPartSkinning(p.anim);require(!saved.empty(),"miniature hide applied");
    for(unsigned joint:p.hiddenOnlyJoints)for(Vec3 point:{Vec3{},Vec3{.1f,.2f,.3f}})
     require(length(vertex(cpu[joint],point)-p.bind.position)<1e-6f,"miniature vertices collapse without triangle area");
    for(unsigned j=0;j<p.total;++j)if(std::find(p.joints.begin(),p.joints.end(),j)==p.joints.end()&&std::find(p.hiddenOnlyJoints.begin(),p.hiddenOnlyJoints.end(),j)==p.hiddenOnlyJoints.end())
     require(!memcmp(&cpu[j],&original[j],sizeof(Matrix)),"miniature hide leaves receiver, trigger and bolt unchanged");
    upload=cpu;restoreReloadPartSkinning(p.anim);require(!memcmp(cpu.data(),original.data(),cpu.size()*sizeof(Matrix)),"miniature source fully restored");
   }
   require(!suppressReloadPartDraw(d.submesh+0x400,d.indices),"receiver and other submeshes retained");
   require(!suppressReloadPartDraw(d.submesh,d.indices+3),"changed draw rejected");
   write(weapon+0x8c0,short(1));require(!suppressReloadPartDraw(d.submesh,d.indices),"refill immediately restores rigid copy");
   reloadPartSkinning(p.anim);require(saved.empty(),"refill restores miniature native pose too");
   publishReloadPart(p,p.bind,2,GetTickCount64());require(suppressReloadPartDraw(d.submesh,d.indices),"carried magazine has no duplicate in receiver");
   write(weapon+0xbc,p.weapon.generation+1);require(!suppressReloadPartDraw(d.submesh,d.indices),"recycled weapon never suppressed");write(weapon+0xbc,p.weapon.generation);
   const auto descriptor=ptr(d.submesh+0x3e0);write(d.submesh+0x3e0,uintptr_t(0));require(!suppressReloadPartDraw(d.submesh,d.indices),"streamed replacement rejected");write(d.submesh+0x3e0,descriptor);
   publishReloadPart(p,p.bind,3,GetTickCount64()-101);require(!suppressReloadPartDraw(d.submesh,d.indices),"expired publication rejected");
   clearReloadPart();require(!suppressReloadPartDraw(d.submesh,d.indices),"cancel restores native draw");write(weapon+0x8c0,clip);
   printf("AK duplicate magazine: exact geometry, empty/carried/refill/cancel, ownership, streaming and expiry passed.\n");continue;
  }
  printf("Original part: weapon=%p joint=%u extents=%.4f/%.4f/%.4f well=%.4f/%.4f/%.4f curl=%.3f\n",(void*)weapon,p.joint,p.high.x-p.low.x,p.high.y-p.low.y,p.high.z-p.low.z,p.bind.position.x,p.bind.position.y,p.bind.position.z,p.curl);
  const auto nativeCpu=ptr(p.anim+0x230);std::vector<Matrix> original(p.total),cpu(p.total),upload(p.total);
  require(readMemory(nativeCpu,original.data(),original.size()*sizeof(Matrix)),"captured skin matrices");cpu=original;
  write(p.anim+0x230,uintptr_t(cpu.data()));write(p.anim+0x240,uintptr_t(upload.data()));write(p.anim+0x220,~uintptr_t{});
  const auto worlds=ptr(p.anim+0x108);World root{},partWorld{};readField(worlds,root);readField(worlds+p.joint*sizeof(World),partWorld);
  const Pose rootPose{root.rotation,root.position};
  // Rotate/translate the part as if held at the shoulder; a fixed model-space
  // vertex follows its joint exactly. Other weapon vertices stay unchanged.
  const Pose desiredLocal{Quat::fromAxisAngle({0,0,1},1.2f),{-.3f,.4f,.1f}};
  Pose desired=compose(rootPose,desiredLocal);
  // Check actual vertices, not an expected matrix built from the algorithm
  // under test. Captured non-root world joints are stale in these fixtures.
  // The distant world-space fixture is ~600 m from origin; float world-to-
  // model conversion has ~0.1 mm roundoff. Local cocking uses a tighter bound.
  auto verticesAt=[&](const Matrix& skin,Pose target,float tolerance=.00025f){
   for(auto local:{p.low,p.high,p.grasp,Vec3{},Vec3{.04f,.03f,.02f}}){
    const auto actual=vertex(skin,transformPoint(p.bind,local)),expected=transformPoint(target,local);const float error=length(actual-expected);
    if(error>=tolerance)fprintf(stderr,"vertex error=%.8f actual=(%.7f %.7f %.7f) expected=(%.7f %.7f %.7f) root=(%.3f %.3f %.3f)\n",error,actual.x,actual.y,actual.z,expected.x,expected.y,expected.z,root.position.x,root.position.y,root.position.z);
    require(error<tolerance,"original mesh vertices remain at the requested part pose");
   }
  };
  if(manualBoltRifle(weapon)){
   for(unsigned eye=0;eye<2;++eye){
    for(unsigned j:p.joints)cpu[j]={};const auto collapsed=cpu;
    if(jointHash)publishRigidCockingPart(p,desiredLocal,1,GetTickCount64());
    else publishCarriedRigidPart(p,desired,1,GetTickCount64(),ReloadPartChannel::Magazine);
    reloadPartSkinning(p.anim);require(saved.size()==1,"hidden/animated sniper part overridden");
    for(unsigned j:p.joints)verticesAt(cpu[j],desiredLocal);
    restoreReloadPartSkinning(p.anim);
    require(!memcmp(cpu.data(),collapsed.data(),cpu.size()*sizeof(Matrix)),"sniper animation restored after upload");
    clearReloadPart();clearReloadPart(ReloadPartChannel::Cocking);cpu=original;
   }
  }
  for(unsigned eye=0;eye<2;++eye){
   publishReloadPart(p,desired,1,GetTickCount64());reloadPartSkinning(p.anim);
   require(saved.size()==1,"one scoped source edit");
   for(unsigned j=0;j<p.total;++j)if(std::find(p.joints.begin(),p.joints.end(),j)==p.joints.end())require(!memcmp(&cpu[j],&original[j],sizeof(Matrix)),"no unrelated weapon deformation");
   require(memcmp(&cpu[p.joint],&original[p.joint],sizeof(Matrix))!=0,"original magazine moved");
   verticesAt(cpu[p.joint],desiredLocal);
   upload=cpu;restoreReloadPartSkinning(p.anim);
   require(saved.empty()&&!memcmp(cpu.data(),original.data(),cpu.size()*sizeof(Matrix)),"CPU completely restored before unlock");
   require(memcmp(&upload[p.joint],&original[p.joint],sizeof(Matrix))!=0,"native destination retains carried part for eye rendering");
  }
  alignas(8) unsigned char cmd[40]{};write(uintptr_t(cmd),uint32_t(0xa001a));write(uintptr_t(cmd)+8,uintptr_t(cpu.data()+p.joint));write(uintptr_t(cmd)+16,uintptr_t(upload.data()+p.joint));
  write(uintptr_t(cmd)+24,p.anim+0x220);write(uintptr_t(cmd)+32,p.joint);write(uintptr_t(cmd)+36,1u);
  publishReloadPart(p,desired,1,GetTickCount64());reloadPartDeferred(uintptr_t(cmd),p.anim+0x220);require(saved.size()==1,"late native segment corrected");
  verticesAt(cpu[p.joint],desiredLocal);
  upload[p.joint]=cpu[p.joint];restoreReloadPartDeferred(p.anim+0x220);require(saved.empty()&&!memcmp(cpu.data(),original.data(),cpu.size()*sizeof(Matrix)),"deferred source restored");
  write(p.anim+0x240,uintptr_t(cpu.data()));reloadPartSkinning(p.anim);require(saved.empty(),"sentinel/direct buffer untouched");write(p.anim+0x240,uintptr_t(upload.data()));
  write(p.anim+0x220,uintptr_t(0));reloadPartSkinning(p.anim);require(saved.empty(),"unlocked source untouched");write(p.anim+0x220,~uintptr_t{});
  publishReloadPart(p,desired,1,GetTickCount64()-101);reloadPartSkinning(p.anim);require(saved.empty(),"expired hand pose rejected");
  publishReloadPart(p,desired,1,GetTickCount64());write(weapon+0xbc,p.weapon.generation+1);reloadPartSkinning(p.anim);require(saved.empty(),"recycled weapon rejected");write(weapon+0xbc,p.weapon.generation);
  clearReloadPart();reloadPartSkinning(p.anim);require(saved.empty(),"cancellation restores original part automatically");
  const auto grip=p.handToPart(.065f);
  require(length(transformPoint(grip,p.grasp)-Vec3{0,-.065f*.32f,.065f+p.gripDepth*.5f})<1e-5f,"actual grasp cross-section placed in palm");
  if(!jointHash){
   require(p.rigid,"captured pistol/AK magazines have no receiver-blended vertices and may be hidden independently");
   short clip{};require(readField(weapon+0x8c0,clip),"captured clip readable");write(weapon+0x8c0,short(0));
   const bool boxShotgun=argc>2&&std::string_view(argv[2])=="shotgun-magazine";
   const uint32_t otherJoint=boxShotgun?0x06c47866:(manualBoltRifle(weapon)?0x45513bb7:0x3e0d0961);
   ReloadPartProfile bolt;require(loadWeaponMovingPart(weapon,actor,otherJoint,bolt),"independent moving part on the same weapon available");
   auto pulled=bolt.bind;pulled.position.z-=.04f;
   auto invisible=[&]{
    for(auto joint:p.joints)for(auto point:{p.low,p.high,p.grasp,Vec3{}})
     require(length(vertex(cpu[joint],transformPoint(p.bind,point))-p.bind.position)<1e-6f,"all magazine vertices collapse to one point, with no visible triangle area");
   };
   auto boltAt=[&]{const Vec3 point{.02f,.03f,.04f};require(length(vertex(cpu[bolt.joint],transformPoint(bolt.bind,point))-transformPoint(pulled,point))<1e-5f,"slide remains visible and moves while magazine is absent");};
   write(uintptr_t(cmd)+8,uintptr_t(cpu.data()));write(uintptr_t(cmd)+16,uintptr_t(upload.data()));write(uintptr_t(cmd)+32,0u);write(uintptr_t(cmd)+36,p.total);
   for(bool deferred:{false,true})for(unsigned eye=0;eye<2;++eye){
    publishHiddenReloadPart(p,9,GetTickCount64());publishCockingPart(bolt,pulled,10,GetTickCount64());
    if(deferred)reloadPartDeferred(uintptr_t(cmd),p.anim+0x220);else reloadPartSkinning(p.anim);
    require(saved.size()==1,"both part edits share one scoped native source restoration");invisible();boltAt();
    for(unsigned j=0;j<p.total;++j)if(std::find(p.joints.begin(),p.joints.end(),j)==p.joints.end()&&std::find(p.hiddenOnlyJoints.begin(),p.hiddenOnlyJoints.end(),j)==p.hiddenOnlyJoints.end()&&std::find(bolt.joints.begin(),bolt.joints.end(),j)==bolt.joints.end())
     require(!memcmp(&cpu[j],&original[j],sizeof(Matrix)),"empty magazine leaves receiver and other bones unchanged");
    upload=cpu;restoreReloadPartSkinning(p.anim);require(saved.empty()&&!memcmp(cpu.data(),original.data(),cpu.size()*sizeof(Matrix)),"combined source completely restored before unlock");
   }
   clearReloadPart(ReloadPartChannel::Cocking);reloadPartSkinning(p.anim);require(saved.size()==1,"clearing slide cannot restore empty magazine");invisible();restoreReloadPartSkinning(p.anim);
   publishCockingPart(bolt,pulled,11,GetTickCount64());clearReloadPart();reloadPartSkinning(p.anim);
   require(saved.size()==1&&!memcmp(&cpu[p.joint],&original[p.joint],sizeof(Matrix)),"clearing magazine leaves slide alone");boltAt();restoreReloadPartSkinning(p.anim);
   publishHiddenReloadPart(p,12,GetTickCount64());publishReloadPart(p,desired,13,GetTickCount64());reloadPartSkinning(p.anim);
   verticesAt(cpu[p.joint],desiredLocal);boltAt();restoreReloadPartSkinning(p.anim);
   publishHiddenReloadPart(p,14,GetTickCount64());write(weapon+0x8c0,short(1));reloadPartSkinning(p.anim);
   require(saved.size()==1&&!memcmp(&cpu[p.joint],&original[p.joint],sizeof(Matrix)),"native refill restores magazine immediately even before hide publication is cleared");boltAt();restoreReloadPartSkinning(p.anim);
   clearReloadPart(ReloadPartChannel::Cocking);write(weapon+0x8c0,short(0));
   publishHiddenReloadPart(p,15,GetTickCount64()-101);reloadPartSkinning(p.anim);require(saved.empty(),"expired empty visibility cannot affect later frames");
   publishHiddenReloadPart(p,16,GetTickCount64());write(weapon+0xbc,p.weapon.generation+1);reloadPartSkinning(p.anim);require(saved.empty(),"hidden magazine rejects recycled weapon identity");write(weapon+0xbc,p.weapon.generation);
   auto blended=p;blended.rigid=false;publishHiddenReloadPart(blended,17,GetTickCount64());reloadPartSkinning(p.anim);require(saved.empty(),"blended magazine geometry is not collapsed into the receiver");
   clearReloadPart();write(weapon+0x8c0,clip);
  }
  if(jointHash){
   require(!p.contactPoints.empty()&&p.contactPoints.size()<=192,"bounded original surface samples");
   const auto surface=p.contactPoints[p.contactPoints.size()/2];
   // Reproject the LATEST tracked controllers through bindings recorded in
   // a previous animation frame. A far hand moving close must acquire now;
   // a formerly close hand moving away must no longer be considered near.
   for(float scale:{.5f,1.f,2.f})for(float yaw:{0.f,.9f,2.f}){
    const Pose carrier{Quat::fromAxisAngle({0,1,0},yaw),{3,1,-2}};
    const Pose xrRight{{},{.2f,1.3f,-.4f}};
    const auto rightGrip=CockingReach::nativeTracking(xrRight,scale);
    const auto bolt=compose(rightGrip,Pose{Quat::fromAxisAngle({0,1,0},.2f),{.02f,.04f,.03f}});
    const Pose wristOffset{Quat::fromAxisAngle({0,0,1},-1.57079632679f),{.025f,0,-.08f}};
    const auto wrist=compose(bolt,cockingHandAtSurface(.065f,surface,Quat::fromAxisAngle({1,0,0},.5f)));
    const auto leftGrip=compose(wrist,inverse(wristOffset));auto farGrip=leftGrip;farGrip.position.y+=.6f*scale;
    const auto xrLeft=CockingReach::nativeTracking(leftGrip,1/scale),xrFar=CockingReach::nativeTracking(farGrip,1/scale);
    CockingReach reach;
    reach.record(compose(carrier,farGrip),compose(carrier,rightGrip),compose(carrier,bolt),compose(carrier,compose(farGrip,wristOffset)),1000);
    require(reach.fresh(1000)&&reach.fresh(1100)&&!reach.fresh(1101)&&!reach.fresh(999),"proximity bindings expire and reject future timestamps");
    require(reach.contact(p,xrLeft,xrRight,scale,.065f).distance<1e-4f,"current near controllers override previously far animation pose across scale and world turns");
    reach.record(compose(carrier,leftGrip),compose(carrier,rightGrip),compose(carrier,bolt),compose(carrier,wrist),1001);
    require(reach.contact(p,xrFar,xrRight,scale,.065f).distance/scale>.3f,"current distant hand cannot reuse a stale nearby result");
    const Pose move{Quat::fromAxisAngle({0,1,0},.8f),{.4f,.3f,-.2f}};
    require(reach.contact(p,compose(move,xrLeft),compose(move,xrRight),scale,.065f).distance<1e-4f,"moving and rotating both controllers transports contact rigidly");
    reach={};require(!reach.fresh(1002),"identity reset invalidates proximity bindings");
   }
   for(float pitch:{-.9f,0.f,.8f})for(float yaw:{0.f,.7f,2.f}){
    const Pose world{Quat::fromAxisAngle({0,1,0},yaw),{1,2,3}};
    // The fingers touch a real surface although the wrist points away from
    // the final fitted wrist orientation. Acquisition must use hand contact.
    const auto q=Quat::fromAxisAngle({0,1,0},-1.57079632679f)*Quat::fromAxisAngle({0,0,1},pitch);
    const Pose free{q,surface-rotate(q,{0,-.065f*.32f,.09f})};
    const auto contact=cockingContact(p,world,compose(world,free),.065f);
    require(contact.distance<1e-4f,"actual fingers touching slide acquire despite different approach orientation");
    const auto locked=cockingHandAtSurface(.065f,contact.surface,free.orientation);
    require(length(transformPoint(locked,{0,-.065f*.32f,.065f})-contact.surface)<1e-5f,"locked palm uses the contacted surface");
    for(auto axis:{Vec3{1,0,0},Vec3{0,1,0},Vec3{0,0,1}})
     require(length(rotate(compose(world,locked).orientation,axis)-rotate(compose(world,free).orientation,axis))<1e-5f,"acquisition preserves wrist orientation instead of twisting it");
    auto remoteWrist=free;remoteWrist.position.y+=1;
    require(cockingContact(p,world,compose(world,remoteWrist),.065f).distance>.5f,"remote hand cannot acquire slide");
   }
   const auto handInPart=cockingHandAtSurface(.065f,p.grasp,Quat::fromAxisAngle({1,0,0},.9f));const Vec3 palm{0,-.065f*.32f,.065f};
   // A corrupt/stale world cache must not move or hide a weapon-local part.
   World poison{};poison.position={NAN,NAN,NAN};write(worlds,poison);write(worlds+p.joint*sizeof(World),poison);
   for(float pull:{0.f,.01f,.04f,.075f,0.f}){
    auto moved=p.bind;moved.position.z-=pull;const auto partWorld=compose(rootPose,moved),handWorld=compose(partWorld,handInPart);
    require(length(transformPoint(handWorld,palm)-transformPoint(partWorld,p.grasp))<1e-4f,"palm remains on original slide surface throughout pull");
    for(bool deferred:{false,true}){
     publishCockingPart(p,moved,2,GetTickCount64());
     if(deferred)reloadPartDeferred(uintptr_t(cmd),p.anim+0x220);else reloadPartSkinning(p.anim);
     require(saved.size()==1,"model-local slide ignores stale world cache in both native upload paths");
     verticesAt(cpu[p.joint],moved,1e-5f);
     for(unsigned j=0;j<p.total;++j)if(std::find(p.joints.begin(),p.joints.end(),j)==p.joints.end())require(!memcmp(&cpu[j],&original[j],sizeof(Matrix)),"cocking leaves receiver and magazine unchanged");
     restoreReloadPartSkinning(p.anim);require(!memcmp(cpu.data(),original.data(),cpu.size()*sizeof(Matrix)),"cocking source restored");
    }
   }
   write(worlds,root);write(worlds+p.joint*sizeof(World),partWorld);
   publishCockingPart(p,p.bind,2,GetTickCount64());clearReloadPart();
   reloadPartSkinning(p.anim);require(saved.size()==1,"idle magazine cannot erase cocking publication");restoreReloadPartSkinning(p.anim);
   clearReloadPart(ReloadPartChannel::Cocking);reloadPartSkinning(p.anim);require(saved.empty(),"cocking clears its own publication");
   CockingClosure closure;closure.adoptEquipped(7,true,false);
   require(closure.closed,"newly drawn loaded pistol restores closed pose without a manual stroke");
   for(unsigned frame=0;frame<8;++frame){
    if(closure.closed)publishCockingPart(p,p.bind,3,GetTickCount64());
    reloadPartSkinning(p.anim);require(saved.size()==1,"completed chambering retains loaded rest beyond trigger release");
    verticesAt(cpu[p.joint],p.bind,1e-5f);restoreReloadPartSkinning(p.anim);
   }
   closure.nativeShot();if(!closure.closed)clearReloadPart(ReloadPartChannel::Cocking);
   reloadPartSkinning(p.anim);require(saved.empty()&&!memcmp(cpu.data(),original.data(),cpu.size()*sizeof(Matrix)),"next native shot returns skinning to native recoil or empty lock-back");
  }
  write(p.anim+0x230,nativeCpu);
 }
 puts("Original part checks passed for supplied fixture: geometry, both upload paths, eye replay, cancellation, lifetime guards and moving-part palm contact.");
 return 0;
}catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
