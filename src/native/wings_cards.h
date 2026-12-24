#pragma once
#include "wings.h"
#include "career_portrait.h"
#include <condition_variable>
#include <thread>
#include <cstdio>
namespace bd::gpu::wings {
// Resolve the same silver fist and bolt used by the game's PRIDE transition.
// Decode on the portrait worker, publish immutable artwork only after success.
inline bool readMark() {
 using namespace ufc3_portrait;
 for (const auto& root:Roots()){
   const auto file=root/"DAT"/"menu"/"mad"/"Trnstn_PRIDE.pac";
   std::vector<uint8_t> bytes;
   std::error_code ec;
   auto size=std::filesystem::file_size(file,ec);
   if(ec || size<64 || size>(8u<<20) || !ReadAt(file,0,uint32_t(size),bytes))continue;
   auto find=[&](size_t offset,size_t total,const char* name,const char* type)->std::pair<size_t,size_t>{
     if(total<16 || total>bytes.size() || offset>bytes.size()-total)return {};
     auto b=bytes.data()+offset;
     unsigned n=BE32(b);
     if(n>(total-16)/32 || BE32(b+12)!=16)return {};
     for(unsigned i=0;i<n;++i){
       auto item=b+16+i*32;
       if(std::strncmp((const char*)item,name,16) || std::strncmp((const char*)item+16,type,4))continue;
       size_t at=BE32(item+24),len=BE32(item+20);
       if(len>total || at>total-len)return {};
       return {offset+at,len};
     }
     return {};
   };
   auto tex=find(0,bytes.size(),"Trnstn_PRIDE","tex");
   auto [at,len]=find(tex.first,tex.second,"trns_PR_logo","dds");
   if(len<0x70034)continue;
   auto dims=BE32(bytes.data()+at+0x24);
   if((dims&8191)!=819 || ((dims>>13)&8191)!=470)continue;
   Image art;
   if(!DecodeTex(bytes,at,art))continue;
   for(unsigned y=0;y<100;++y)for(unsigned x=0;x<180;++x){
     unsigned sum[4]{};
     for(unsigned j=0;j<4;++j)for(unsigned k=0;k<4;++k){
       unsigned col=24+(x*4+k)*772/720,row=12+(y*4+j)*425/400;
       auto c=&art.rgba[4*(row*art.w+col)];
       for(int i=0;i<3;i++)sum[i]+=c[i]*c[3]/255;
       sum[3]+=c[3];
     }
     for(int i=0;i<4;i++)emblem[180*y+x]|=uint16_t(((sum[i]+136)/272)<<(4*i));
   }
   available.store(true,std::memory_order_release);
   return true;
 }
 return false;
}
// Use the PRIDE result textures. Only the upper 34 rows contain the flag.
inline unsigned readFlags(){
 using namespace ufc3_portrait;
 for(const auto& root:Roots()){
   const auto file=root/"DAT"/"menu"/"Textures"/"PRD_winflag.pac";
   std::error_code ec;
   auto size=std::filesystem::file_size(file,ec);
   std::vector<uint8_t> bytes;
   if(ec || size<16+45*32 || size>(4u<<20) || !ReadAt(file,0,uint32_t(size),bytes))continue;
   if(BE32(bytes.data())!=45 || BE32(bytes.data()+12)!=16)continue;
   unsigned count=0;
   for(unsigned id=1;id<flags.size();++id){
     char label[16]{};
     std::snprintf(label,sizeof(label),"pwf_%03u",id);
     auto item=bytes.data()+16+32*(id-1);
     if(std::memcmp(item,label,16) || std::memcmp(item+16,"dds",4))continue;
     size_t at=BE32(item+24),len=BE32(item+20);
     if(len!=0x4034 || len>size || at>size-len)continue;
     auto dims=BE32(bytes.data()+at+0x24);
     if((dims&8191)!=63 || ((dims>>13)&8191)!=63)continue;
     Image art;
     if(!DecodeTex(bytes,at,art) || art.w!=64 || art.h!=64 || art.rgba.size()!=64*64*4)continue;
     for(unsigned y=0;y<16;y++)for(unsigned x=0;x<24;x++){
       unsigned sum[3]{};
       for(unsigned j=0;j<2;j++)for(unsigned k=0;k<2;k++){
         auto c=&art.rgba[4*(((4*y+2*j+1)*34/64)*64+(4*x+2*k+1)*64/96)];
         for(int i=0;i<3;++i)sum[i]+=c[i];
       }
       flags[id][y*24+x]=uint16_t((sum[0]>>5)|((sum[1]>>4)<<5)|((sum[2]>>5)<<11));
     }
     flagValid[id]=true;
     ++count;
   }
   if(count){flagsLoaded.store(true,std::memory_order_release);return count;}
 }
 return 0;
}
// No guest pointers on the decoder. Keep two immutable portraits per bout.
inline std::shared_ptr<const Pixels> decode(uint32_t id) {
 if(!id || id>=9999)return {};
 auto src=ufc3_portrait::Load(int(id));
 if (!src || !src->w || !src->h || src->w>8192 || src->h>8192 ||
     src->rgba.size()!=size_t(src->w)*src->h*4)return {};
 auto result=std::make_shared<Pixels>();
 const float w=float(src->w),h=src->h*src->crop_h;
 const float scale=std::max(w/112.f,h/128.f);
 // Centre the crop and preserve aspect. Supersample premultiplied pixels.
 for(unsigned y=0;y<128;y++)for(unsigned x=0;x<112;x++){
   unsigned sum[4]{};
   for(unsigned j=0;j<3;j++)for(unsigned k=0;k<3;k++){
     const float u=w*.5f+(float(x)-56.f+(k+.5f)/3.f)*scale;
     const float v=h*.5f+(float(y)-64.f+(j+.5f)/3.f)*scale;
     if(u<0 || u>=w || v<0 || v>=h)continue;
     auto c=&src->rgba[4*(unsigned(v)*src->w+unsigned(u))];
     for(int i=0;i<3;i++)sum[i]+=c[i]*c[3]/255;
     sum[3]+=c[3];
   }
   uint16_t rgba=sum[3]>1147?0x8000:0;
   for(int i=0;i<3;i++)rgba|=uint16_t(((sum[i]*31+1147)/2295)<<(i*5));
   (*result)[112*y+x]=rgba;
 }
 return result;
}
struct Cards {
 std::mutex mu;
 std::condition_variable_any wake;
 uint64_t version{};
 std::array<uint32_t,2> pair{};
 std::shared_ptr<const Pixels> images[2];
 std::jthread worker;
 Cards():worker([this](std::stop_token stop){
   bool loaded=false;
   try{loaded=readMark();}catch(...){}
   BD_INFO("[wings] trns_PR_logo loaded={}",loaded);
   unsigned count=0;
   try{count=readFlags();}catch(...){}
   BD_INFO("[wings] PRD_winflag count={}",count);
   uint64_t done=0;
   for(;;){
     std::unique_lock lock(mu);
     if(!wake.wait(lock,stop,[&]{return done!=version;}))return;
     done=version;
     auto ids=pair;
     for(int i=0;i<2;++i){
       lock.unlock();
       std::shared_ptr<const Pixels> image;
       try{ image=decode(ids[i]); }catch(...){}
       lock.lock();
       if(stop.stop_requested())return;
       if(version!=done)break;
       images[i]=image;
       BD_INFO("[wings] slot={} portrait={}",ids[i],bool(image));
     }
   }
 }){}
 void queue(uint32_t blue,uint32_t red){
   std::lock_guard lock(mu);
   if(pair[0]==blue && pair[1]==red)return;
   pair={blue,red};images[0].reset();images[1].reset();++version;wake.notify_one();
 }
 std::shared_ptr<const Pixels> get(unsigned i,uint32_t id){
   std::lock_guard lock(mu);
   return i<2 && pair[i]==id?images[i]:nullptr;
 }
};
inline Cards& cards(){static Cards worker;return worker;}
}
