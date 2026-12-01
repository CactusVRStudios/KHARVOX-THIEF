#pragma once
#include <fstream>

// Test-only reader for local asset images prepared by body-visibility-assets-check.py.
// The runtime reads the same descriptors after the game relocates their pointers.
struct BodyAssetFixture {
 std::vector<unsigned char> data;
 std::vector<uint32_t> entries;
 explicit BodyAssetFixture(const char* path){
  std::ifstream f(path,std::ios::binary);
  auto word=[&]{uint32_t x{};f.read(reinterpret_cast<char*>(&x),4);assert(f);return x;};
  data.resize(word());f.read(reinterpret_cast<char*>(data.data()),data.size());assert(f);
  for(auto n=word();n--;){
   auto field=word(),target=word();assert(field+sizeof(uintptr_t)<=data.size()&&target<=data.size());
   auto ptr=reinterpret_cast<uintptr_t>(data.data()+target);memcpy(data.data()+field,&ptr,sizeof(ptr));
  }
  for(auto n=word();n--;){auto offset=word();assert(offset<data.size());entries.push_back(offset);}
 }
 uintptr_t at(unsigned i)const{return reinterpret_cast<uintptr_t>(data.data()+entries.at(i));}
};
inline void checkBodyAssets(const char* rigPath,const char* meshPath,std::string_view expectedSkin){
 using namespace thief;
 BodyAssetFixture rig(rigPath),mesh(meshPath);BodyVisibilityRegion region{};
 assert(regionFor(rig.at(0),rig.at(1),region));
 unsigned selected[2]{},excluded{};
 for(unsigned i=0;i<mesh.entries.size();++i){
  auto descriptor=mesh.at(i);uintptr_t material{},name{};
  assert(readField(descriptor+0x50,material)&&readField(material,name));
  std::string_view id(reinterpret_cast<const char*>(name));id=id.substr(0,id.find(':'));id.remove_prefix(id.rfind('/')+1);
  uint32_t count{};assert(readField(descriptor+0x28,count));
  std::array<unsigned char,0x400> instance{};memcpy(instance.data()+bodyLayout.count,&count,4);
  auto part=makePart(reinterpret_cast<uintptr_t>(instance.data()),0,descriptor,region);
  if(id!=expectedSkin){assert(part->indices.empty());++excluded;continue;}
  assert(part->supported);
  if(part->indices.empty())continue;
  const auto streams=field<uintptr_t>(part->signature,0x38);const circlevr::Vec3* positions{};
  for(unsigned j=0;j<field<uint32_t>(part->signature,0x2c);++j){
   uintptr_t decl{},data{};uint32_t attribute{};
   assert(readField(streams+j*24+8,decl)&&readField(decl,attribute)&&readField(streams+j*24+16,data));
   if(attribute==0x060c0000)positions=reinterpret_cast<const circlevr::Vec3*>(data);
  }
  assert(positions);
  for(size_t j=0;j<part->indices.size();j+=3){
   unsigned h=region.handContains(region.arms[0],positions[part->indices[j]])?0:1;
   for(unsigned k=0;k<3;++k)assert(region.handContains(region.arms[h],positions[part->indices[j+k]]));
   ++selected[h];
  }
 }
 assert(!mesh.entries.empty()&&excluded);
 if(expectedSkin!="-")assert(selected[0]&&selected[1]);
 printf("hand triangles L/R %u/%u, excluded material partitions %u\n",selected[0],selected[1],excluded);
}
