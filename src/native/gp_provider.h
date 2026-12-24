#pragma once
#include "gp_open.h"
#include "gp_field.h"
#include "ufc3_paths.h"
#include <condition_variable>
#include <thread>
#include "../mod_pack.h"
REXCVAR_DECLARE(bool, ufc3_fighter_kits);

extern bool ufc3_rickson_pair(uint8_t*);
namespace ufc3_attire { uint32_t FieldKit(uint32_t tour,uint32_t id); }
namespace gp_open {
// One background reader. The game thread snapshots IDs and paths. Never pass
// guest addresses to the worker or wait for decompression on the draw thread.
struct Request { Field field; gp_reader::Roots roots; uint32_t kit[16]{}; bool ricksonGi{},kits{}; };
// Presentation only. All access under Reader::mutex. Never store an Event
// in the GP bracket snapshot or publish an Event generation as a GP title.
struct EventTake {
 uint32_t card{},blue{},red{};
 uint64_t generation{};
 bool checked{},confirmed{};
 Field field{};
};
inline std::atomic<uint64_t> openingSequence{};
struct Reader {
 EventTake event{};
 std::mutex mutex;
 std::condition_variable_any changed;
 Request pending{};
 std::atomic<uint64_t> newest{};
 std::shared_ptr<const Packed> complete;
 std::jthread thread;
 Reader():thread([this](std::stop_token stop){work(stop);}){}
 void work(std::stop_token stop){
   while(!stop.stop_requested()){
     Request req;
     {
       std::unique_lock lock(mutex);
       if(!changed.wait(lock,stop,[&]{return pending.field.generation!=0;}))return;
       req=std::move(pending);pending={};
     }
     auto& f=req.field;
     uint32_t i=0;
     try{
       gp_reader::FieldData source;
       auto heights=gp_reader::heights(req.roots);
       for(;i<f.count;i++){
         if(stop.stop_requested() || newest.load()!=f.generation)break;
         // Keep the bracket identity. Only the ceremony model follows the gi swap.
         const bool gi=req.ricksonGi && f.id[i]==344 && req.kit[i]==1;
         gp_reader::add(source,req.roots,heights,i,gi?345u:f.id[i],gi?0u:req.kit[i]);
         BD_INFO("[GP24] id={} skin detail={}",f.id[i],source.hasDetail[i]);
         BD_INFO("[GP22] slot={} id={} shirt={} hat={} unavailable={}",i,f.id[i],
                 bool(source.gear[i]&1),bool(source.gear[i]&2),source.failed[i]);
       }
       if(i!=f.count || stop.stop_requested() || newest.load()!=f.generation)continue;
       // Only optional geometry can be dropped at this point.
       if(req.kits)for(uint32_t j=0;j<f.count;j++){
         if(f.id[j]!=340 && f.id[j]!=280)continue;
         if(stop.stop_requested() || newest.load()!=f.generation)break;
         auto locks=gp_reader::strands(source,req.roots,j);
         BD_INFO("[GP hair] slot={} id={} kit={} classicLocks={}",j,f.id[j],req.kit[j],locks);
       }
       if(stop.stop_requested() || newest.load()!=f.generation)continue;
       auto built=std::make_shared<Packed>();
       built->field=f;built->indices=uint32_t(source.indices.size());
       built->geometry=4*built->indices+32*uint32_t(source.vertices.size());
       built->material=uint32_t(source.atlas.size());
       gp_reader::require(built->geometry+built->material<=144u*1024*1024-256,"field capacity");
       for(auto& k:source.indices)k=4*built->indices+k*32;
       auto& data=built->bytes;
       data.resize(built->geometry+built->material);
       std::memcpy(data.data(),source.indices.data(),4*built->indices);
       std::memcpy(data.data()+4*built->indices,source.vertices.data(),32*source.vertices.size());
       std::memcpy(data.data()+built->geometry,source.atlas.data(),built->material);
       std::lock_guard lock(mutex);
       if(newest.load()==f.generation){
         BD_INFO("[GP11] prepared field={} count={} triangles={}",f.generation,f.count,built->indices/3);
         complete=std::move(built);
         if(event.generation!=f.generation)readyTitle.store(f.generation);
       }
     }catch(const std::exception& e){
       BD_INFO("[GP11] fallback field={} slot={} id={} reason={}",f.generation,i,i<f.count?f.id[i]:0,e.what());
     }
   }
 }
};
inline Reader& reader(){static Reader value;return value;}
std::shared_ptr<const Packed> consume(uint64_t generation){
 auto& r=reader();std::lock_guard lock(r.mutex);
 if(r.newest.load()!=generation)return {};
 r.newest.store(0);r.pending={};
 return std::move(r.complete);
}
// sub_82321CD8 uses the two slot indices at +1920/+2036, then addresses
// the selected participant rows at +64 with stride 116. Prefer the resolved
// bracket over the earlier auto-fill snapshot if the first pair agrees.
// The first pair is also checked against the two loaded fighter models
// by the matchup card and camera. Only adapt the local presentation copy.
inline void matchOpeningGi(Field& f,uint32_t blue,uint32_t red,bool verified){
 if(!verified || f.count<2 || (blue==345)==(red==345))return;
 for(uint32_t i=0;i<2;i++)if(f.id[i]==344 && f.id[i^1]==(blue==345?red:blue)){
   f.id[i]=345;
   return;
 }
}
inline void endEvent(Reader& r){
 if(r.event.generation && r.event.generation==r.newest.load()){
   r.newest.store(0);r.pending={};r.complete.reset();
 }
 r.event={};
}
void onEvent(uint8_t* base,uint32_t card,const Field& f,uint32_t blue,uint32_t red,bool warm){
 auto& r=reader();
 const bool enabled=card && f.count && REXCVAR_GET(ufc3_gp_opening) &&
     REXCVAR_GET(ufc3_gp_directed) && REXCVAR_GET(ufc3_gp_models) && REXCVAR_GET(ufc3_walkout_lights)==3;
 {
   std::lock_guard lock(r.mutex);
   if(enabled && r.event.card==card && r.event.blue==blue && r.event.red==red &&
        r.event.field.count==f.count && !std::memcmp(f.id,r.event.field.id,sizeof(f.id))){
     if(!warm){r.event.field.title=f.title;r.event.confirmed=true;}
     return;
   }
   endEvent(r);
   if(!enabled)return;
   Request req{f,{rex::to_path(rex::cvar::GetFlagByName("mods_root")),ufc3_paths::GameDataRoot(),ufc3_paths::UserDataRoot()}};
   req.kits=REXCVAR_GET(ufc3_fighter_kits) && ufc3_pack::Active();
   // sub_82232690 selects attire zero for the remaining distinct fighters.
   // The first pair already has effective codes. Never borrow GP kit history.
   req.kit[0]=blue%100;req.kit[1]=red%100;
   for(unsigned i=0;i<2;i++)if(f.id[i]==344 && req.kit[i]==1)req.ricksonGi=::ufc3_rickson_pair(base);
   req.field.generation=++openingSequence;
   r.event={card,blue,red,req.field.generation,false,!warm,f};
   r.newest.store(req.field.generation);
   r.complete.reset();r.pending=std::move(req);
   BD_INFO("[Event opening] queued field={} fights={} blue={} red={}",r.event.generation,f.count/2,blue,red);
 }
 r.changed.notify_one();
}
inline Field claimEvent(Reader& r,uint32_t card,uint32_t blue,uint32_t red){
 std::lock_guard lock(r.mutex);
 auto& e=r.event;
 if(!e.card || e.checked)return {};
 e.checked=true;
 if(!e.confirmed || e.card!=card || e.blue!=blue || e.red!=red || e.generation!=r.newest.load() ||
    !r.complete || r.complete->field.generation!=e.generation){
   BD_INFO("[Event opening] stale or incomplete field={}, using normal walkouts",e.generation);
   return {};
 }
 auto field=r.complete->field;
 field.title=e.field.title; // Confirmed card can be renamed after model warmup.
 return field;
}
void onBout(uint8_t* base,uint32_t tour){
 if(!REXCVAR_GET(ufc3_gp_opening) || !REXCVAR_GET(ufc3_gp_directed) ||
    !REXCVAR_GET(ufc3_gp_models) || REXCVAR_GET(ufc3_walkout_lights)!=3)return;
 auto load=[&](uint32_t address){uint32_t value;std::memcpy(&value,base+address,4);return _byteswap_ulong(value);};
 auto& r=reader();
 uint64_t next=++openingSequence;
 {
   std::lock_guard lock(r.mutex);
   r.event={};readyTitle.store(0);r.newest.store(next);r.pending={};r.complete.reset();
 }
 if(!tour)return;
 const auto first=load(tour+8);
 BD_INFO("[GP11] bracket match={} cursor={} mode={} size={}",first,load(tour+12),load(tour+20),load(tour+32));
 if(load(tour+20)!=1 || load(tour+12)>1)return;
 Field f=read(tour);
 Field field{};
 field.count=count(load(tour+32));
 if(!field.count)return;
 const uint32_t red=load(0x83541FE0)/100,blue=load(0x83541FE0+20712)/100;
 for(uint32_t i=0;i<field.count;i++){
   if(first+i/2>=15 || first>=15)break;
   uint32_t index=load(tour+1920+(first+i/2)*264+(i%2)*116);
   if(index>=field.count)break;
   uint32_t row=tour+64+index*116;
   field.id[i]=load(row+4);
   BD_INFO("[GP11] slot={} ref={} participant={} row={} packed={} fill={}",i,index,field.id[i],load(row),load(row+16),f.id[i]);
 }
 const bool giOpener=(blue==345 || red==345) &&
     ufc3_attire::FieldKit(tour,344)==1 && ::ufc3_rickson_pair(base);
 matchOpeningGi(field,blue,red,giOpener);
 matchOpeningGi(f,blue,red,giOpener);
 if(valid(field,blue,red))f=field;
 if(f.count!=field.count || !valid(f,f.id[0],f.id[1])){
   BD_INFO("[GP11] unresolved field pair={}/{} count={}",red,blue,f.count);
   save(0,{});return;
 }
 f.generation=next;
 save(tour,f);
 Request req{f,{rex::to_path(rex::cvar::GetFlagByName("mods_root")),ufc3_paths::GameDataRoot(),ufc3_paths::UserDataRoot()}};
 {
   req.kits=REXCVAR_GET(ufc3_fighter_kits) && ufc3_pack::Active();
   for(uint32_t i=0;i<f.count;i++){
     req.kit[i]=ufc3_attire::FieldKit(tour,f.id[i]);
     if(f.id[i]==344 && req.kit[i]==1)req.ricksonGi=::ufc3_rickson_pair(base);
     if(req.kit[i])BD_INFO("[GP kit] slot={} id={} kit={}",i,f.id[i],req.kit[i]);
   }
   std::lock_guard lock(r.mutex);r.pending=std::move(req);
 }
 r.changed.notify_one();
 BD_INFO("[GP11] native field={} count={} red={} blue={} source={}",next,f.count,red,blue,valid(field,blue,red)?"participants":"automatic");
}
} // gp_open
