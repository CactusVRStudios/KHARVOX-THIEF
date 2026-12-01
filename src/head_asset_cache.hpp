#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <string_view>
#include "self_visibility_props.hpp"

namespace thief {
// One instance per worker. Cache only immutable self-view asset classification for
// one native draw invocation, NOT ownership or the decision to hide a mesh.
// Resolve resource/instance/name aliases again even on a hit: newly streamed
// LODs and relocated/reused drawable addresses must take the current path.
class HeadAssetCache {
 struct Entry {uint64_t pass{};uintptr_t resource{},name{};uint32_t hash{};bool head{};std::array<char,96> text{};};
 std::array<Entry,256> entries{};
public:
 template<class Reader,class Crc> bool lookup(uintptr_t drawable,uint64_t pass,Reader&& read,Crc&& crc,uint32_t& hash,char (&name)[96],uintptr_t instanceNameOffset=0x178,bool handsOnly=false){
  std::array<unsigned char,0x28> links{};uintptr_t resource{},instance{},namePointer{},resourceName{};
  // The two native pointer fields share this small readable object span.
  if(!drawable||!read(drawable+0x1b0,links.data(),links.size()))return false;
  std::memcpy(&resource,links.data(),8);std::memcpy(&instance,links.data()+0x20,8);
  if(!resource||!instance||!read(instance+instanceNameOffset,&namePointer,8)||!namePointer||
     !read(resource+0x38,&resourceName,8)||resourceName!=namePointer)return false;
  auto& entry=entries[((resource>>4)^(namePointer>>4))&(entries.size()-1)];
  if(pass&&entry.pass==pass&&entry.resource==resource&&entry.name==namePointer){
   hash=entry.hash;if(entry.head)std::memcpy(name,entry.text.data(),sizeof(name));
   return entry.head;
  }
  if(!read(namePointer,name,sizeof(name)))return false; // Never cache a failed read.
  const auto end=static_cast<const char*>(std::memchr(name,0,sizeof(name)));if(!end)return false;
  // The draw filter verifies the active player or attached prop after classification.
  const std::string_view asset(name,end-name);
  const bool head=asset.ends_with("-head")||asset=="hero-divesuit-gear"||
                  asset=="cassie-glasses"||headAttachmentType(asset)!=0||(handsOnly&&wornAttachmentAsset(asset));
  hash=0;if(head||handsOnly)for(unsigned char ch:asset)hash=(hash<<8)^crc()[((hash>>24)^ch)&255];
  if(pass){entry.pass=pass;entry.resource=resource;entry.name=namePointer;entry.head=head;entry.hash=hash;if(head)std::memcpy(entry.text.data(),name,sizeof(name));}
  return head;
 }
};
}
