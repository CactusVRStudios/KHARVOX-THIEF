#include "manual_reload_policy.hpp"
#include "top_feed_magazine.hpp"
#include "manual_reload_gate.hpp"
#include "manual_reload_visual.hpp"
#include "manual_magazine_visibility.hpp"
#include <cassert>
#include <cstdio>
#include <unordered_map>
#include <type_traits>
using namespace thief;
// The two executables use different player registries, controller offsets and
// weapon classes. A matching gun type alone does not establish ownership.
void checkInventoryLayout(bool legacy){
 constexpr uintptr_t base=0x10000000,actor=0x40000,actorNode=0x50000;
 constexpr uintptr_t gun=0x60000,gunNode=0x70000,control=0x80000;
 const uintptr_t registry=base+(legacy?0x3eebe80:0x3d4c4e0)+16;
 std::unordered_map<uintptr_t,uintptr_t> memory{
  {registry,actorNode},{registry+8,17},{actorNode+8,actor},{actor+0xa8,actorNode},{actor+0xbc,17},
  {actor+(legacy?0x1d88:0x1b28),control},{control,base+(legacy?0x2a47f90:0x28fa708)},
  {control+0x108,actor},{control+0x158,gunNode},{control+0x160,6},
  {gunNode+8,gun},{gun+0xa8,gunNode},{gun+0xbc,6},{gun,base+(legacy?0x2a9bf48:0x294a9e8)}};
 const auto read=[&](uintptr_t at,auto& out){
  const auto it=memory.find(at);if(it==memory.end())return false;
  out=static_cast<std::remove_reference_t<decltype(out)>>(it->second);return true;
 };
 const auto owner=inventoryReloadOwner(base,gun,read,-1,legacy);
 // Checkpoint with the toy already equipped, then switch to an ordinary pistol and back.
 const auto typeField=gun+(legacy?0x860:0x820);uint32_t type{};
 assert(!readManualReloadType(gun,legacy,type,read));
 memory[typeField]=0xa0884721u;
 assert(readManualReloadType(gun,legacy,type,read)==legacy);
 memory[typeField]=0x08e26ab0u; // beretta-pistol
 assert(readManualReloadType(gun,legacy,type,read)&&type==0x08e26ab0u);
 memory[typeField]=0xa0884721u;
 assert(readManualReloadType(gun,legacy,type,read)==legacy);
 assert(owner.valid()&&owner.index==1&&owner.player.matches(actorNode,17)&&owner.weapon.matches(gunNode,6));
 assert(!inventoryReloadOwner(base,gun,read,-1,!legacy).valid());
 assert(!inventoryReloadOwner(base,gun,read,0,legacy).valid());
 memory[gun]=base+(legacy?0x2a97eb0:rpgWeaponVtableRva);
 assert(inventoryReloadOwner(base,gun,read,1,legacy).valid());
 assert(manualReloadRpg(base,memory[gun],0x7525aa5c,legacy));
 memory[gun+0xbc]=7;
 assert(!inventoryReloadOwner(base,gun,read,1,legacy).valid());
}
int main(){
 checkInventoryLayout(false);checkInventoryLayout(true);
 {
  using namespace circlevr;
  const Vec3 low{-.028f,-.015f,-.282f},high{.028f,.020f,.019f};
  const Pose seat{Quat::fromAxisAngle({0,1,0},.72f),{2,1,3}};
  Pose local{Quat::identity(),{0,.018f,.135f}};
  assert(topFeedInsertion(compose(seat,local),seat,low,high,1));
  local.position.x=.14f;assert(!topFeedInsertion(compose(seat,local),seat,low,high,1));
  local.position.x=0;local.orientation=Quat::fromAxisAngle({0,1,0},1.57f);
  assert(!topFeedInsertion(compose(seat,local),seat,low,high,1));
  local.position={.01f,0,0};assert(topFeedInsertion(compose(seat,local),seat,low,high,1));
 }
 static_assert(manualReloadCompletionRva(ManualReloadItem::RifleRound,true)==0x151e2f0);
 static_assert(manualReloadCompletionRva(ManualReloadItem::Rocket,true)==0x14f73e0);
 assert(rocketInventoryContact(.12f)&&!rocketInventoryContact(.17f)&&!rocketInventoryContact(NAN));
 {
  // Recorded Quest approach: still gripping the inventory item, first far
  // from the model, then 3 cm away with the two wrists still 26 cm apart.
  ManualReloadPolicy rpg;ManualReloadKey key{{{11,1},1},{12,2},1,1};
  rpg.controls(key,true,false,false,true,100);
  assert(rpg.controls(key,true,true,true,true,101));
  rpg.contact(rocketInventoryContact(.2840f),102);assert(!rpg.dispatch(103,false,true));
  rpg.contact(rocketInventoryContact(.0301f),104);assert(rpg.dispatch(105,false,true));
  rpg.accepted(true);assert(!rpg.dispatch(500,false,true));
 }
 WeaponStartupSample firearm{true,2,1,{4,5},true};
 for(unsigned mode=0;mode<8;++mode)for(int clip:{-1,0,1,30})for(int reserve:{0,30}){
  firearm.mode=mode;const auto state=manualAmmoAvailability(firearm,30,clip,reserve,false);
  assert(state.empty==(weaponOutMode(mode)&&clip==0));
  assert(state.eligible==((mode==2||mode==4)&&clip>=0&&clip<30&&reserve>0));
 }
 firearm.mode=2;firearm.attached=false;assert(!manualAmmoAvailability(firearm,30,0,30,true).empty);
 firearm.attached=true;assert(!manualAmmoAvailability(firearm,0,0,30,true).empty);
 ManualMagazineVisibility visibility;NativeObjectIdentity gun{41,2},actor{55,3};unsigned char flags=4;unsigned hides{},shows{};bool owned=true;
 auto retired=[](auto){return false;};
 auto inspect=[&](auto w,auto p,unsigned char& f){f=flags;return owned&&w==gun&&p==actor;};
 auto send=[&](auto,uint32_t e){if(e==hideMagazineEvent){flags|=2;++hides;}else {assert(e==showMagazineEvent);flags&=~2u;++shows;}return true;};
 visibility.update(gun,actor,true,inspect,send,retired);visibility.update(gun,actor,true,inspect,send,retired);assert(flags==6&&hides==1);
 visibility.update(gun,actor,false,inspect,send,retired);assert(flags==4&&shows==1); // carrying/refill
 flags=6;visibility.update(gun,actor,true,inspect,send,retired);visibility.update({},actor,false,inspect,send,retired);assert(flags==6&&shows==1); // native hide preserved
 flags=4;visibility.update(gun,actor,true,inspect,send,retired);visibility.update({},actor,false,inspect,send,retired);assert(flags==4&&shows==2); // switch
 visibility.update(gun,actor,true,inspect,send,retired);owned=false;visibility.update({},actor,false,inspect,send,retired);assert(shows==2); // no writes to recycled/transferred weapon
 // Switch A -> B while A cannot be read; both restoration tickets must survive.
 NativeObjectIdentity other{72,4};unsigned char otherFlags=4;bool failShow=true;
 auto inspectPair=[&](auto w,auto o,unsigned char& f){
  if(o!=actor)return false;if(w==other){f=otherFlags;return true;}return inspect(w,o,f);
 };
 auto sendPair=[&](auto w,uint32_t event){
  if(w==gun){if(failShow&&event==showMagazineEvent)return false;return send(w,event);}
  assert(w==other);if(event==hideMagazineEvent)otherFlags|=2;else otherFlags&=~2u;return true;
 };
 visibility.update(other,actor,true,inspectPair,sendPair,retired);assert(otherFlags==6&&visibility.pending.size()==2);
 owned=true;visibility.update(other,actor,false,inspectPair,sendPair,retired);
 assert(otherFlags==4&&flags==6&&visibility.pending.size()==1);
 failShow=false;visibility.update(gun,actor,false,inspectPair,sendPair,retired);assert(flags==4&&visibility.pending.empty());
 // Equipped B: native fallback while B streams, manual insertion when its own rig is ready.
 InventoryReloadOwner held{actor,other,1,2,0};
 assert(!manualEquippedReloadGate(held,actor,gun,true));
 assert(!manualEquippedReloadGate(held,actor,other,false));
 assert(manualEquippedReloadGate(held,actor,other,true));
 visibility.update(other,actor,true,inspectPair,sendPair,retired);assert(otherFlags==6);
 ManualReloadPolicy switched;ManualReloadKey newKey{{actor,1},other,1,1};
 switched.controls(newKey,true,false,false,true,100);
 assert(switched.controls(newKey,true,true,true,true,110));switched.contact(false,120);switched.contact(true,130);
 assert(switched.dispatch(140,false,true));switched.accepted(true);assert(!switched.visible());
 visibility.update(other,actor,false,inspectPair,sendPair,retired);assert(otherFlags==4&&visibility.pending.empty());
 ManualReloadKey k{{{1,2},3},{4,5},6,7};ManualReloadPolicy p;
 auto input=[&](bool down,bool shoulder,bool eligible=true,bool valid=true,uint64_t now=100){return p.controls(k,valid,down,shoulder,eligible,now);};
 assert(!input(true,true)); // held during startup never picks up
 input(false,false);assert(!input(true,true,false));assert(!p.reserved());
 assert(!input(true,true)); // rejected press needs release
 input(false,false);assert(input(true,true));assert(p.visible());
 p.contact(true,110);assert(!p.dispatch(120,false,true)); // must approach from outside
 p.contact(false,120);p.contact(true,130);assert(!p.dispatch(140,true,true)); // fire priority
 assert(!p.dispatch(140,false,false));assert(p.dispatch(150,false,true));
 p.accepted(false);assert(!p.dispatch(200,false,true));assert(p.dispatch(310,false,true));
 p.accepted(true);assert(!p.visible()&&!p.reserved()&&p.blocksSupport());assert(!p.dispatch(500,false,true));
 input(true,true,true,true,600);assert(!p.visible()&&p.blocksSupport());input(false,false);assert(!p.reserved()&&!p.blocksSupport());
 assert(input(true,true));auto serial=p.serial;k.weapon.generation++;input(true,true);assert(!p.reserved());
 input(false,false);assert(input(true,true));assert(p.serial>serial);
 input(true,false,true,false);assert(!p.reserved());assert(!input(true,true));
 input(false,false);assert(input(true,true));k.player.recenter++;input(true,true);assert(!p.reserved());
 input(false,false);assert(input(true,true));p.contact(false,1000);p.contact(true,1010);input(true,false,true,true,2600);
 assert(p.phase==ManualReloadPolicy::Phase::Carrying);assert(!p.dispatch(2700,false,true));
 // Cover/ground transitions keep identity; relocation does not key by object pointer.
 p.contact(false,2700);p.contact(true,2710);assert(p.dispatch(2720,false,true));
 k.session++;input(true,true);assert(!p.reserved());
 // All quaternion branches and the double-cover sign used for generated frames.
 using namespace circlevr;
 for(Vec3 axis: {Vec3{1,0,0},Vec3{0,1,0},Vec3{0,0,1},normalize(Vec3{1,2,3})})for(float a:{0.f,.5f,2.f,3.14159f}){
  auto q=Quat::fromAxisAngle(axis,a);auto r=reloadBasis(rotate(q,{1,0,0}),rotate(q,{0,1,0}),rotate(q,{0,0,1}));
  assert(std::abs(q.x*r.x+q.y*r.y+q.z*r.z+q.w*r.w)>.9999f);
  auto m=reloadMidpoint(q,{-q.x,-q.y,-q.z,-q.w});assert(length(rotate(q,{0,0,1})-rotate(m,{0,0,1}))<.0001f);
 }
 puts("Manual reload: fresh presses, native rejection/retry, fire priority, insertion, cancellation and stereo orientation passed.");
}
