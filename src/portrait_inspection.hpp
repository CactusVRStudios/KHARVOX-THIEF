#pragma once
#include "common/pose.hpp"
#include <algorithm>
#include <cmath>
#include <bit>
#include <atomic>
#include <cstdint>

namespace thief {
enum class PortraitRoom { None, First, Second, Third };

inline PortraitRoom portraitRoomAt(bool thievesEnd,bool rootValid,const float (&root)[3]){
 // Counterclockwise hulls of U4's rgn-cit-bas-{center,right,left}-room and
 // their 3/3/4 rgn-bas-inspect-painting footprints. This includes the space
 // to step back from each canvas. The central dial and its hallway are outside.
 struct Point {float x,z;};
 struct Region {PortraitRoom room;unsigned size;Point corners[11];};
 static constexpr Region regions[]{
  {PortraitRoom::First, 11, {
   {596.8902f, -714.5766f}, {596.9702f, -716.1083f}, {597.5493f, -719.0226f},
   {601.7871f, -721.3030f}, {607.8736f, -720.5880f}, {609.7583f, -716.9647f},
   {610.3922f, -713.4478f}, {607.7734f, -708.9607f}, {602.7457f, -707.8939f},
   {597.8639f, -710.9427f}, {597.2103f, -712.3835f}}},
  {PortraitRoom::Second, 9, {
   {625.4531f, -717.9344f}, {631.2760f, -721.3927f}, {633.9629f, -722.0624f},
   {639.8367f, -718.9495f}, {640.1124f, -714.1450f}, {636.8921f, -708.9309f},
   {630.8740f, -707.9916f}, {628.1100f, -709.5684f}, {625.6702f, -713.6705f}}},
  {PortraitRoom::Third, 8, {
   {610.8586f, -723.9730f}, {614.7754f, -728.1718f}, {620.5969f, -728.1025f},
   {625.0944f, -722.6022f}, {623.3289f, -716.8112f}, {619.5447f, -715.8277f},
   {615.9464f, -715.8579f}, {611.2611f, -716.7001f}}},
 };
 const auto [x,y,z]=root;
 // Use the floor and ceiling of the painting triggers, including their edges.
 if(!thievesEnd||!rootValid||!(x>=596.f&&x<=641.f&&y>=166.132f&&y<=169.896f&&z>=-729.f&&z<=-707.f))
  return PortraitRoom::None;
 for(const auto& region:regions){
  Point a=region.corners[region.size-1];
  bool inside=true;
  for(unsigned i=0;i<region.size;++i){
   const Point b=region.corners[i];
   const float dx=b.x-a.x,dz=b.z-a.z;
   if(dx*(z-a.z)-dz*(x-a.x)<-.001f*(std::abs(dx)+std::abs(dz))){inside=false;break;}
   a=b;
  }
  if(inside)return region.room;
 }
 return PortraitRoom::None;
}
inline PortraitRoom portraitTaskRoom(uint32_t task){
 // The five city tasks tested by ss-cit-tower-basement-inspect-manager.
 switch(task){
 case 0x0e8d15ba: // part-I
 case 0xf196f95f: // part-I-pre-ripped
 case 0x5fe3eb1a: return PortraitRoom::First; // part-I-post-ripped
 case 0xa7d49a72: return PortraitRoom::Second; // part-II
 case 0x2dbdf473: return PortraitRoom::Third; // part-III
 default:return PortraitRoom::None;
 }
}

template<class Read> bool portraitTaskActive(PortraitRoom room,uintptr_t sentinel,Read read){
 // Player::GetDefaultCameraLookAtPoint (U4 1043d6c) queries this active
 // task list by task SID and chapter SID for the subsequent photo sequence.
 uintptr_t first{};
 if(room==PortraitRoom::None||!read(sentinel,first))return false;
 bool active=false;
 auto node=first;
 for(unsigned i=0;node!=sentinel&&i<128;++i){
  uintptr_t task{},next{};uint32_t id{};
  if(!node||!read(node+0x10,task)||!task||!read(task+8,id)||!read(node,next)||next==node)return false;
  const bool finished=id==0xe459cf95||id==0x3b16b371; // final-photos / basement-end
  if(portraitTaskRoom(id)==room||finished){
   uintptr_t chapter{},sameTask{};uint32_t chapterId{};
   if(!read(task+0xf8,chapter)||!chapter||!read(chapter+8,chapterId)||
      !read(node+0x10,sameTask)||sameTask!=task)return false;
   if(chapterId==0xef43106d){ // city
    if(finished)return false;
    active=true;
   }
  }
  node=next;
 }
 uintptr_t sameFirst{};
 return node==sentinel&&active&&read(sentinel,sameFirst)&&sameFirst==first;
}
// U4's empty-handed GunMove is also entered by ordinary native LT/aim.
// Only forward that analog action before a verified interaction. The
// ballroom needs LT to steal the card, independently of portrait zoom.
template<class AuctionOutfit> inline bool keycardInteractionArea(bool rootValid,const float (&root)[3],AuctionOutfit auctionOutfit){
 if(!rootValid)return false;
 const float dx=root[0]+17.2383f,dz=root[2]+18.3051f;
 const float distanceSquared=dx*dx+dz*dz;
 return std::abs(root[1]-4.0047f)<=2.f&&(distanceSquared<=25.f||(distanceSquared<=40.f*40.f&&auctionOutfit()));
}
inline std::atomic<uint64_t> portraitDepthSample{};
inline float portraitDepth(uint64_t now){
 const uint64_t value=portraitDepthSample.load(std::memory_order_relaxed);
 if(uint32_t(now)-uint32_t(value>>32)>100)return 0;
 return std::bit_cast<float>(uint32_t(value));
}
inline std::atomic<uint64_t> portraitInspectionTick{};
inline bool portraitInspectionFresh(uint64_t tick,uint64_t now){
 return tick&&now>=tick&&now-tick<=100;
}
inline bool portraitPoseMatches(uintptr_t expected,uintptr_t actual,uint64_t sampled,uint64_t inspecting,uint64_t now){
 return expected&&expected==actual&&portraitInspectionFresh(sampled,now)&&portraitInspectionFresh(inspecting,now);
}

}
