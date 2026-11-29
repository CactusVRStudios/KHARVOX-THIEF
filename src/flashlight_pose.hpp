#pragma once
#include "native_identity.hpp"
#include <cstdint>
namespace thief::flashlight {
constexpr uintptr_t branchRva=0xbf1d1c,recordsRva=0x3d24280;
constexpr uintptr_t zeroFlag=uintptr_t(1)<<6;
constexpr uint8_t cameraOverrides=0xc0;
// Slot zero alone has a special third-person camera-aim path. Keep its slot,
// light/shadow resources and settings, but select the existing model-pose path.
inline void useModelPose(uintptr_t& flags,uint8_t& recordFlags){
 flags&=~zeroFlag;recordFlags&=uint8_t(~cameraOverrides);
}
enum class Attachment { Unknown, Hand, Body };
struct OwnedLight {uintptr_t record{},model{};uint8_t flags{};Attachment attachment{};uint32_t locator{};};
inline Attachment attachmentKind(uint32_t locator,uint32_t handLocator){
 if(locator==0x61a48e01||locator==0xe446a2ce||(handLocator&&locator==handLocator))return Attachment::Hand;
 return locator==0x9706055e?Attachment::Body:Attachment::Unknown; // native flashlightAttach
}
template<class Read> bool ownedLight(uintptr_t base,NativeObjectIdentity player,
 uintptr_t actor,uintptr_t light,Read&& read,OwnedLight& out,bool legacy=false){
 out={};if(!actor||!light||resolveNativeIdentity(player,read)!=actor)return false;
 auto identity=[&](uintptr_t address){NativeObjectIdentity id;
  if(!read(address,id.handle)||!read(address+8,id.generation))return NativeObjectIdentity{};return id;};
 uintptr_t vt{},controller{},owner{};uint32_t index{};
 if(!read(actor,vt)||vt!=base+(legacy?0x2a4bfe8:0x28fd958)||
    !read(actor+(legacy?0x1ff0:0x1d90),controller)||!controller||!read(controller,vt)||vt!=base+(legacy?0x2a23ea8:0x28d6998)||
    !read(controller+8,owner)||owner!=actor||!read(light,vt)||vt!=base+(legacy?0x2a082a0:0x28bb288)||
    !read(light+0x1a0,index)||index!=0)return false;
 const auto lightId=identity(base+(legacy?0x3ec2cf0:recordsRva)+0x48);
 if(resolveNativeIdentity(lightId,read)!=light)return false;
 const auto modelId=identity(base+(legacy?0x3ecea68:0x2effd28));
 const auto model=resolveNativeIdentity(modelId,read);
 if(!model||!read(model,vt)||vt!=base+(legacy?0x2b9d060:0x2a45d60)||
    identity(light+0x190)!=modelId||identity(model+(legacy?0x4e0:0x4c0))!=player)return false;
 uint8_t flags{};if(!read(base+(legacy?0x3ec2cf0:recordsRva)+0x58,flags)||(flags&6)!=2)return false;
 // Read this actor's locator table: indices differ between character rigs.
 // The controller's desired mode can lead the actual attachment transition.
 uintptr_t locators{},entries{};uint32_t count{},locator{},handLocator{};uint8_t slot{};
 if(!read(actor+0x1e0,locators)||!locators||!read(locators+4,count)||!count||count>1024||
    !read(locators+8,entries)||!entries||!read(model+(legacy?0x688:0x678),slot)||slot>=count||
    !read(entries+size_t(slot)*48+32,locator)||!read(controller+0x1a0,handLocator))return false;
 // Revalidate all native lifetimes and attachment links. No heap address is
 // retained between frames; relocalized/recycled objects cannot inherit a fix.
 if(resolveNativeIdentity(player,read)!=actor||resolveNativeIdentity(lightId,read)!=light||
    resolveNativeIdentity(modelId,read)!=model||identity(base+(legacy?0x3ecea68:0x2effd28))!=modelId||
    identity(base+(legacy?0x3ec2cf0:recordsRva)+0x48)!=lightId||identity(light+0x190)!=modelId||
    identity(model+(legacy?0x4e0:0x4c0))!=player||!read(controller+8,owner)||owner!=actor||
    !read(actor+(legacy?0x1ff0:0x1d90),owner)||owner!=controller||!read(light+0x1a0,index)||index!=0)return false;
 uintptr_t check{};uint32_t checkCount{},checkLocator{},checkHand{};uint8_t checkSlot{};
 if(!read(actor+0x1e0,check)||check!=locators||!read(locators+8,check)||check!=entries||
    !read(locators+4,checkCount)||checkCount!=count||!read(model+(legacy?0x688:0x678),checkSlot)||checkSlot!=slot||
    !read(entries+size_t(slot)*48+32,checkLocator)||checkLocator!=locator||
    !read(controller+0x1a0,checkHand)||checkHand!=handLocator)return false;
 out={base+(legacy?0x3ec2cf0:recordsRva),model,flags,attachmentKind(locator,handLocator),locator};return true;
}
void install();
}
