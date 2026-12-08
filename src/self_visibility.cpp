#include "self_visibility.hpp"
#include "body_visibility.hpp"
#include "head_asset_cache.hpp"
#include "camera_hook.hpp"
#include "first_person.hpp"
#include "self_visibility_props.hpp"
#include "scene_state.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <string_view>
namespace thief {namespace {
struct GearDraw {
 NativeObjectIdentity prop; // Owns the attachment to the player's rig.
 uintptr_t mesh{},slot{};uint8_t locator{};bool coil{};int inventorySlot{-1};
 NativeObjectIdentity strap{}; // When present, the drawable belongs to this child of prop.
 bool characterCloth{},holstering{};
};
struct Heads {
 std::unordered_map<uintptr_t,GearDraw> gear;
 std::unordered_set<uint32_t> bodyGroups;
 uintptr_t handle{},player{},mesh{};uint32_t generation{};unsigned count{};std::array<uintptr_t,64> drawables{};
};
std::atomic<std::shared_ptr<const Heads>> heads;
std::atomic<uint64_t> nextPass{},activePass{};
bool owned(const Heads& h,uintptr_t& player,uintptr_t& mesh){uint32_t gen{};
 // The native heap relocates Player and mesh objects without changing their
 // handle/generation. Resolve the handle at submission, not a cached address.
 return h.handle&&h.generation&&readField(h.handle+8,player)&&player&&
  readField(player+0xbc,gen)&&gen==h.generation&&readField(player+0x198,mesh)&&mesh;
}
bool headAsset(uintptr_t drawable,uint32_t& hash,char (&name)[96]){
 static thread_local HeadAssetCache cache;
 return cache.lookup(drawable,activePass.load(std::memory_order_acquire),readMemory,[]()->const std::array<uint32_t,256>&{
  static const auto crc=[] {std::array<uint32_t,256> t{};readMemory(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))+gameRva(0x2a913c0,0x2bea360),t.data(),sizeof(t));return t;}();return crc;
 },hash,name,gameRva(0x178,0x170),alphaSettings().bodyVisibility==BodyVisibility::HandsOnly);
}
bool member(uintptr_t mesh,uintptr_t drawable,uint32_t hash){
 uintptr_t records{};uint32_t count{};
 if(!readField(mesh+8,records)||!records||!readField(mesh+0x14,count)||!count||count>128)return false;
 for(unsigned i=0;i<count;++i){const auto group=records+i*0x250;uint32_t id{};unsigned char lods{};
  if(!readField(group+0x18,id)||id!=hash||!readField(group+0x242,lods)||!lods||lods>12)continue;
  for(unsigned j=0;j<lods;++j){uintptr_t current{};if(readField(group+j*32,current)&&current==drawable)return true;}
 }
 return false;
}
auto field=[](uintptr_t address,auto& value){return readField(address,value);};
NativeObjectIdentity identityAt(uintptr_t address){
 NativeObjectIdentity id{};
 if(!readField(address,id.handle)||!readField(address+8,id.generation))return {};
 return id;
}
void collectGear(Heads& h,NativeObjectIdentity holstering){
 const NativeObjectIdentity owner{h.handle,h.generation};
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 auto collectMesh=[&](uintptr_t object,GearDraw gear){
  uintptr_t mesh{},records{};uint32_t groups{};
  if(!object||!readField(object+0x198,mesh)||!mesh||!readField(mesh+8,records)||!records||
     !readField(mesh+0x14,groups)||groups>128)return;
  gear.mesh=mesh;
  for(unsigned i=0;i<groups;++i){
   auto group=records+i*0x250;uint8_t lods{};
   if(!readField(group+0x242,lods)||lods>12)continue;
   for(unsigned j=0;j<lods;++j){uintptr_t draw{};gear.slot=group+j*32;
    if(readField(gear.slot,draw)&&draw)h.gear.emplace(draw,gear);
   }
  }
 };
 const auto coil=stowedRope(h.player,owner,base,field,lostLegacy());
 if(coil.valid())collectMesh(resolveNativeIdentity(coil,field),GearDraw{.prop=coil,.coil=true});
 uintptr_t loc{},entries{},anim{},rig{},labels{};uint32_t count{},bones{};
 if(!readField(h.player+0x1e0,loc)||!loc||!readField(loc+8,entries)||!entries||
    !readField(loc+4,count)||count>1024||!readField(h.player+0x1a8,anim)||!anim||
    !readField(anim+0x18,rig)||!rig||!readField(rig+0x34,bones)||bones>2048||!readField(rig+0x58,labels)||!labels)return;
 auto collect=[&](NativeObjectIdentity id,int inventorySlot=-1){
  auto prop=resolveNativeIdentity(id,field);uint8_t locator{};uint32_t tag{};int16_t bone{};
  if(!prop||identityAt(prop+gameRva(0x4c0,0x4e0))!=owner)return;
  if(holstering.valid()&&id==holstering&&inventorySlot>=0&&inventorySlot<=1){
   GearDraw gear{.prop=id,.inventorySlot=inventorySlot,.holstering=true};
   collectMesh(prop,gear);
   if(inventorySlot==1){
    gear.strap=attachedRifleStrap(prop,id,base,field,lostLegacy());
    collectMesh(resolveNativeIdentity(gear.strap,field),gear);
   }
   return;
  }
  uintptr_t clothType{};
  if(alphaSettings().bodyVisibility==BodyVisibility::HandsOnly&&readField(prop,clothType)&&
     clothType==base+gameRva(0x2a57ff0,0x2baf780)){
   collectMesh(prop,GearDraw{.prop=id,.characterCloth=true});return;
  }
  if(!readField(prop+gameRva(0x678,0x688),locator)||locator>=count)return;
  auto entry=entries+size_t(locator)*48;
  if(!readField(entry+32,tag)||tag==0x61a48e01||tag==0xe446a2ce)return;
  GearDraw gear{.prop=id,.locator=locator,.inventorySlot=inventorySlot};
  if(tag!=0x9706055e){
   uintptr_t ptr{};char name[96]{};
   if(!readField(entry+36,bone)||bone<0||unsigned(bone)>=bones||
      !readField(labels+size_t(bone)*16+8,ptr)||!ptr||!readMemory(ptr,name,sizeof(name))||
      !memchr(name,0,sizeof(name)))return;
   uintptr_t vt{};
   const bool stowed=stowedInventoryLocator(inventorySlot,tag,name);
   if(!bodyGearBone(name)&&!stowed&&!(readField(prop,vt)&&beltPiton(vt,base,tag,lostLegacy())))return;
   if(inventorySlot==1&&stowed){
    const auto strap=attachedRifleStrap(prop,id,base,field,lostLegacy());
    if(strap.valid()){
     auto child=gear;child.strap=strap;
     collectMesh(resolveNativeIdentity(strap,field),child);
    }
   }
  }
  collectMesh(prop,gear);
 };
 uintptr_t weapons{},props{},records{};uint32_t n{};
 if(readField(h.player+gameRva(0x1b28,0x1d88),weapons)&&weapons){
  for(int slot=0;slot<3;++slot){
   const auto item=identityAt(weapons+0x148+slot*16);
   if(currentInventorySlot(h.player,base,slot,item,field,lostLegacy()))collect(item,slot);
  }
 }
 if(readField(h.player+gameRva(0x18a0,0x1b10),props)&&props&&identityAt(props+0x68)==owner&&
    readField(props+0x58,n)&&n<=64&&readField(props+0x60,records)&&records)
  for(unsigned i=0;i<n;++i)collect(identityAt(records+i*0x28+8));
 collect(identityAt(base+gameRva(0x2effd28,0x3ecea68)));
}
void filter(safetyhook::Context& c){
 // The original JE already rejects this drawable. No ownership/asset query is
 // needed, and preserving the native flags is sufficient.
 if(c.rflags&(uintptr_t(1)<<6))return;
 const auto h=heads.load(std::memory_order_acquire);if(!h)return;
 if(lostLegacy()&&!lostLegacyFirstPersonActive())return;
 auto gear=h->gear.find(c.rdi);
 if(gear!=h->gear.end()){
  const auto& g=gear->second;NativeObjectIdentity owner{h->handle,h->generation};
  auto prop=resolveNativeIdentity(g.prop,field);uintptr_t mesh{},draw{};uint8_t locator{};
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  if(prop&&resolveNativeIdentity(owner,field)==h->player&&
     (g.inventorySlot<0||currentInventorySlot(h->player,base,g.inventorySlot,g.prop,field,lostLegacy()))&&
     (g.coil?stowedRope(h->player,owner,base,field,lostLegacy())==g.prop:
      identityAt(prop+gameRva(0x4c0,0x4e0))==owner&&
       (g.holstering||g.characterCloth||(readField(prop+gameRva(0x678,0x688),locator)&&locator==g.locator)))){
   if(g.holstering){
    NativePlayerSample identity{};
    identity.handle=h->handle;identity.generation=h->generation;
    if(holsteringWeaponForPlayer(identity)!=g.prop)return;
   }
   uintptr_t meshOwner=prop;
   if(g.strap.valid())
    meshOwner=attachedRifleStrap(prop,g.prop,base,field,lostLegacy())==g.strap?resolveNativeIdentity(g.strap,field):0;
   if(meshOwner&&readField(meshOwner+0x198,mesh)&&mesh==g.mesh&&readField(g.slot,draw)&&draw==c.rdi){
    c.rflags|=uintptr_t(1)<<6;return;
   }
  }
 }
 bool match=false;for(unsigned i=0;i<h->count;++i)if(h->drawables[i]==c.rdi){match=true;break;}
 uint32_t hash{};char name[96]{};
 // A newly streamed LOD or relocated drawable can appear after camera commit.
 // Qualify that candidate, then prove it belongs to this player's CURRENT
 // mesh table. A similarly named NPC head is never enough to suppress it.
 if(!match){
  const bool headOrWearable=headAsset(c.rdi,hash,name);
  if(h->bodyGroups.contains(hash)&&!hasPreparedHands(h->mesh,c.rdi)){
   uintptr_t player{},mesh{};
   if(owned(*h,player,mesh)&&member(mesh,c.rdi,hash)){c.rflags|=uintptr_t(1)<<6;return;}
  }
  if(!headOrWearable)return;
 }
 uintptr_t player{},mesh{};if(!owned(*h,player,mesh))return;
 if(!match||player!=h->player||mesh!=h->mesh){
  if(match&&!headAsset(c.rdi,hash,name))return;
  const auto type=headAttachmentType(name);
  const bool wearable=alphaSettings().bodyVisibility==BodyVisibility::HandsOnly&&wornAttachmentAsset(name);
  if(type||wearable){
   // A shirt-named group on the main actor may share a drawable with hand
   // skin. Only hide a whole garment here when it is a separate owned prop.
   if(!ownedHeadAttachment(player,{h->handle,h->generation},
      reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),type,c.rdi,hash,field,member,lostLegacy(),wearable))return;
  }else if(!member(mesh,c.rdi,hash))return;
  static std::atomic<unsigned> recovered{};if(recovered.fetch_add(1)<8)
   logf("ALPHA head submission resolved current owner/LOD asset=%s player=%p mesh=%p drawable=%p",name,(void*)player,(void*)mesh,(void*)c.rdi);
 }
 // After native CMP [RDI+1a0],0, before JE17286df. Skip this owned head's
 // prepared draw-list submission without changing any shared visibility byte.
 // This early list is common to passes: hidden head/gear shadows also go.
 // Separate head attachments stay off the fast list: validate their current
 // parent and generation each submission, even within the same camera frame.
 c.rflags|=uintptr_t(1)<<6;
 static std::atomic<unsigned> reports{};if(reports.fetch_add(1)<4)logf("ALPHA owned-head submission suppressed drawable=%p; common-list filter (shadows/reflections also affected)",(void*)c.rdi);
}
}
AlphaSelfVisibilityPass::AlphaSelfVisibilityPass(){next();}
AlphaSelfVisibilityPass::~AlphaSelfVisibilityPass(){activePass.compare_exchange_strong(token,0);}
void AlphaSelfVisibilityPass::next(){token=nextPass.fetch_add(1,std::memory_order_relaxed)+1;activePass.store(token,std::memory_order_release);}
void updateAlphaSelfVisibility(const NativePlayerSample& player,bool active,bool preserveOnMiss){
 if(!alphaEnabled())return;
 auto previous=heads.load(std::memory_order_acquire);
 if(!active){
  if(preserveOnMiss&&previous&&previous->handle==player.handle&&previous->generation==player.generation){
   uintptr_t current{},mesh{};if(owned(*previous,current,mesh))return;
  }
  heads.store({});clearBodyVisibility();return;
 }
 auto h=std::make_shared<Heads>();h->handle=player.handle;h->generation=player.generation;
 if(!owned(*h,h->player,h->mesh)){heads.store({});clearBodyVisibility();return;}
 collectGear(*h,holsteringWeaponForPlayer(player));
 prepareBodyVisibility(h->player,h->handle,h->generation,h->mesh);
 const auto mesh=h->mesh;
 uintptr_t records{};uint32_t count{};
 if(!readField(mesh+8,records)||!readField(mesh+0x14,count)||!records||!count||count>128){
  // Keep ownership even if this transient table cannot be enumerated yet;
  // the draw-time path above validates current membership before hiding.
  heads.store(h,std::memory_order_release);return;
 }
 for(unsigned i=0;i<count;++i){
  const auto group=records+i*0x250;uint32_t id{};unsigned char lods{};
  if(!readField(group+0x18,id)||!readField(group+0x242,lods)||!lods||lods>12)continue;
   if(alphaSettings().bodyVisibility==BodyVisibility::HandsOnly)h->bodyGroups.insert(id);
  for(unsigned j=0;j<lods;++j){
   uintptr_t drawable{};uint32_t hash{};char name[96]{};
   if(!readField(group+j*32,drawable)||!drawable||!headAsset(drawable,hash,name)||hash!=id||headAttachmentType(name)||
      (alphaSettings().bodyVisibility==BodyVisibility::HandsOnly&&wornAttachmentAsset(name)))continue;
   if(h->count<h->drawables.size())h->drawables[h->count++]=drawable;
   if(j==0&&(!previous||previous->mesh!=mesh||previous->count==0))logf("ALPHA owned self-view mesh identified asset=%s id=%08x lods=%u; body group retained",name,id,lods);
  }
 }
 uintptr_t current{},currentMesh{};if(!owned(*h,current,currentMesh)){heads.store({});clearBodyVisibility();return;}
 // Publish one immutable policy/list, rather than separate enabled/time bits.
 // Its lifetime follows view mode and validated ownership, not a150ms timer.
 heads.store(h,std::memory_order_release);
}
void installAlphaSelfVisibility(){
 if(!alphaEnabled())return;static std::once_flag once;std::call_once(once,[]{
  installBodyVisibility();
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));unsigned char bytes[13]{};
  constexpr unsigned char expected[]{0x80,0xbf,0xa0,0x01,0,0,0,0x0f,0x84,0xa8,0,0,0};
  const auto branch=base+gameRva(0x172862a,0x181b5da);
  if(!readMemory(branch,bytes,sizeof(bytes))||memcmp(bytes,expected,sizeof(bytes))){logf("ALPHA head filter rejected: native visibility branch signature mismatch");return;}
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(branch+7),filter));
  logf("ALPHA owned head filter installed=%d",bool(*hook));
 });
}
}
