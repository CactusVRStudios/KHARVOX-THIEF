#include "cracktro2.hpp"
#include "pause_bindings_image.hpp"
#include <windows.h>
#include <mmsystem.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace thief {
namespace {
constexpr uint32_t background=0xff210000; // RGBA bytes 00 00 21 ff.
struct Sprite {
 std::vector<uint32_t> pixels;
 unsigned width,height;
 Sprite(const std::filesystem::path& path,unsigned w,unsigned h):width(w),height(h){
  auto image=loadBindingsImage(path.c_str(),true);
  if(image.width!=w||image.height!=h)throw std::runtime_error("Cracktro sprite dimensions");
  pixels.resize(size_t(w)*h);
  memcpy(pixels.data(),image.rgba.data(),pixels.size()*4);
 }
 uint32_t at(int x,int y)const{
  return unsigned(x)<width&&unsigned(y)<height?pixels[y*width+x]:0;
 }
};
}
struct Cracktro2::Impl {
 Sprite logo,font,copper,eq;
 std::filesystem::path song;
 std::string scroll;
 std::vector<unsigned char> volumes;
 std::vector<uint32_t> frame,history,warped,bars,barCopy;
 std::array<int,640> deformation{};
 int64_t last=-1;
 bool music=false;
 Impl(const std::filesystem::path& dir):
  logo(dir/"logo.png",640,112),font(dir/"font32.png",640,72),
  copper(dir/"cop.png",640,32),eq(dir/"eq.png",528,960),song(dir/"possessed.wav"),
  frame(640*480),history(640*32),warped(640*32),bars(528*100),barCopy(bars.size()){
  std::ifstream file(dir/"scroll.txt");
  std::getline(file,scroll);
  if(scroll.empty())throw std::runtime_error("Missing Cracktro scroller text");
  std::ifstream levels(dir/"volumes.bin",std::ios::binary);
  volumes.assign(std::istreambuf_iterator<char>(levels),{});
  if(volumes.empty()||volumes.size()%4)throw std::runtime_error("Invalid Cracktro music envelopes");
  deformation.fill(1);
  for(int i:{0,32,607,639})deformation[i]=3;
  for(int i:{64,96,128,511,543,575})deformation[i]=2;
  for(int i:{415,447,449,478,479,480})deformation[i]=-1;
 }
 void step(int64_t tick){
  const auto travel=(tick+1)*3-672;
  for(int y=0;y<32;++y)for(int x=0;x<4;++x){
   const auto offset=travel+x;
   uint32_t pixel=0;
   if(offset>=0&&y<24){
    int glyph=scroll[(offset/32)%scroll.size()]-32;
    if(glyph>=0&&glyph<60)pixel=font.at(glyph%20*32+int(offset%32),glyph/20*24+y);
   }
   history[y*640+610+x]=pixel;
  }
  std::fill(warped.begin(),warped.end(),0);
  int dest=0;
  for(int x=0;x<640;++x){
   for(int j=0;j<deformation[x];++j){
    const int column=dest+j;
    if(unsigned(column)>=640)continue;
    for(int y=0;y<32;++y)if(history[y*640+x]>>24)warped[y*640+column]=copper.at(column+20,y);
   }
   // Negative entries fold the output back into the previous column.
   dest+=deformation[x]>0?deformation[x]:1+deformation[x];
  }
  for(int y=0;y<32;++y){
   std::copy_n(&warped[y*640+9],631,&history[y*640]);
   std::fill_n(&history[y*640+631],9,0);
  }
 }
 void tile(int index,int top){
  for(int y=std::max(0,-top);y<std::min(48,100-top);++y)for(int x=0;x<528;++x){
   auto c=eq.at(x,index*48+y);
   if(c>>24)bars[(top+y)*528+x]=c;
  }
 }
 void copyBars(int left,int top,int height,double sx,double sy){
  barCopy=bars;
  for(int y=0;y<height*sy;++y)for(int x=0;x<528*sx&&left+x<528;++x){
   auto c=barCopy[int(y/sy)*528+int(x/sx)];
   if(c>>24)bars[(top+y)*528+left+x]=c;
  }
 }
 const uint32_t* render(double seconds){
  const int64_t tick=int64_t(seconds*60);
  if(tick==last)return frame.data();
  if(last>tick||tick-last>720){last=std::max<int64_t>(-1,tick-720);std::fill(history.begin(),history.end(),0);}
  while(last<tick)step(++last);
  std::fill(frame.begin(),frame.end(),background);
  for(int strip=0;strip<16;++strip){
   const double wave=std::sin(tick*.096+strip*.006);
   const int y=int(6+2*wave+strip*7+strip*6*std::abs(-1+wave));
   std::copy_n(&logo.pixels[strip*7*640],7*640,&frame[y*640]);
  }
  for(int y=0;y<32;++y)for(int x=0;x<570;++x)
   if(auto c=warped[y*640+x];c>>24)frame[(310+y)*640+40+x]=c;
  std::fill(bars.begin(),bars.end(),0);
  const auto* volume=&volumes[(uint64_t(seconds*50)%(volumes.size()/4))*4];
  const int index=int(tick%21),second=int(tick%31);
  if(volume[3])tile(index,-36);
  if(std::fmod(seconds,76.8)>46)copyBars(134,10,16,.5,1);
  if(volume[0])copyBars(56,44,10,.8,1.2);
  tile(index,0);
  if(second>=10)tile(second-10,2);
  if(volume[1])tile(index,80);
  for(int y=0;y<100;++y)for(int x=0;x<528;++x)
   if(auto c=bars[y*528+x];c>>24)frame[(360+y)*640+52+x]=c;
  return frame.data();
 }
};
Cracktro2::Cracktro2(const std::filesystem::path& assets):p(std::make_unique<Impl>(assets)){}
Cracktro2::~Cracktro2(){stopMusic();}
const uint32_t* Cracktro2::render(double seconds){return p->render(seconds);}
void Cracktro2::startMusic(){
 p->music=PlaySoundW(p->song.c_str(),nullptr,SND_FILENAME|SND_ASYNC|SND_LOOP|SND_NODEFAULT)!=FALSE;
}
void Cracktro2::stopMusic(){if(p->music){PlaySoundW(nullptr,nullptr,0);p->music=false;}}
}
