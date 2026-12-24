#pragma once
#include "pt6_data.h"
// Read only the active local packs. No guest-side fighter allocations or disk cache.
#include <rex/system/lzx.h>
#ifndef MINIZ_HEADER_INCLUDED
#include <miniz.h>
#endif
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
namespace gp_reader {
using U=uint32_t;
using B=uint8_t;
using Bytes=std::vector<B>;
using Path=std::filesystem::path;
inline void require(bool ok,const char* why="pack bounds"){if(!ok)throw std::runtime_error(why);}
struct View {
 const B* p; size_t n;
 View(const Bytes& b):p(b.data()),n(b.size()){}
 View(const B* d,size_t s):p(d),n(s){}
 View cut(size_t k,size_t len)const{require(k<=n && len<=n-k);return {p+k,len};}
 B at(size_t k)const{require(k<n);return p[k];}
 U be(size_t k)const{auto a=cut(k,4).p;return U(a[0])<<24|U(a[1])<<16|U(a[2])<<8|a[3];}
 U half(size_t k)const{auto a=cut(k,2).p;return U(a[0])<<8|a[1];}
 U le(size_t k)const{U u;std::memcpy(&u,cut(k,4).p,4);return u;}
 float f(size_t k)const{return std::bit_cast<float>(be(k));}
 std::string str(size_t k,size_t len=16)const{
   auto a=cut(k,len).p;return std::string((const char*)a,(const char*)std::find(a,a+len,0));
 }
 Bytes unpack()const{
   if(n<16 || str(0,4)!="YZLI")return {p,p+n};
   mz_ulong len=le(4);require(len>0 && len<=64u<<20);
   Bytes out(len);
   require(mz_uncompress(out.data(),&len,p+16,mz_ulong(n-16))==MZ_OK && len==out.size(),"YZ");
   return out;
 }
 std::map<std::string,View> entries()const{
   std::map<std::string,View> result;U count=be(0);require(count>0 && count<=512,"PAC");
   for(U i=0;i<count;i++){
     size_t k=16+i*32;result.emplace(str(k),cut(be(k+24),be(k+20)));
   }return result;
 }
};
struct Roots {
 Path mods,stock,user;
 Bytes read(const std::string& path)const{
   auto name=stock/path;
   if(!mods.empty() && pt6::exists(mods/path))name=pt6::input(mods/path);
   std::ifstream file(name,std::ios::binary|std::ios::ate);
   auto size=file.tellg();require(size>0 && size<=128*1024*1024,"missing or oversized pack");
   Bytes data(static_cast<size_t>(size));file.seekg(0);
   require(bool(file.read((char*)data.data(),data.size())));return data;
 }
};
inline Bytes plane(View in,U expected){
 Bytes packed;
 U total=0;
 for(size_t k=0;k+2<=in.n;){
   U decoded=32768;
   if(in.at(k)==255){decoded=in.half(k+1);k+=3;}
   U bytes=in.half(k);k+=2;
   if(!bytes)break;
   auto frame=in.cut(k,bytes);k+=bytes;
   require(decoded && decoded<=32768 && decoded<=expected-total,"LZX frame");
   total+=decoded;packed.insert(packed.end(),frame.p,frame.p+bytes);
 }
 require(total==expected && !packed.empty(),"LZX size");
 Bytes out(total);
 require(lzx_decompress(packed.data(),packed.size(),out.data(),out.size(),1u<<19,nullptr,0)==0,"LZX decode");
 return out;
}
// Spend more of the fixed 512-square color tile on the central face.
// 2048 source pixels: 640/768/640 columns -> 128/256/128, 512/1536
// rows -> 256/256. Match skinColorUV in gp_stage_ps, including wrap.
inline U faceColumn(U x){
 return x<640?x/5:x<1408?128+(x-640)/3:384+(x-1408)/5;
}
inline U faceRow(U y){return y<512?y/2:256+(y-512)/6;}
inline void texture(View raw,U size,Bytes& out,bool face=false){
 bool mct=raw.str(0,4)=="MCT2";
 auto d=mct?raw.cut(28,128):raw;
 require(d.str(0,4)=="DDS " && d.le(4)==124,"DDS");
 U w=d.le(16),h=d.le(12),levels=mct?raw.be(24):1;
 require(w>0 && w<=4096 && h>0 && h<=4096 && levels>0 && levels<=16);
 U blocks=0;
 for(U i=0;i<levels;i++)blocks+=std::max(1u,((w>>i)+3)/4)*std::max(1u,((h>>i)+3)/4);
 bool bc1=d.str(84,4)=="DXT1";
 require((!mct && bc1)||d.str(84,4)=="DXT5","DXT format");
 Bytes planes[4];
 if(mct)for(U half=0;half<2;half++){
   auto st=raw.cut(raw.be(8+8*half),raw.be(4+8*half));
   size_t k=24;
   for(U j=0;j<2;j++){
     U n=st.be(k);k+=4;
     planes[2*half+j]=plane(st.cut(k,n),4*blocks);k+=n;
   }
 }
 // Decode the first mip and average source pixels into the stage atlas.
 size_t offset=out.size();out.resize(offset+4*size*size);
 std::vector<std::array<U,5>> sums(size*size);
 std::array<U,4096> columns,rows;
 if(face){
   require(size==512,"skin tile");
   for(U i=0;i<w;i++)columns[i]=faceColumn(i*2048/w);
   for(U i=0;i<h;i++)rows[i]=faceRow(i*2048/h);
 }
 for(U y=0;y<(h+3)/4;y++)for(U x=0;x<(w+3)/4;x++){
   U i=y*((w+3)/4)+x;U a,b,colors,lo,hi;uint64_t alpha;
   if(mct){
     U c=View(planes[0]).le(4*i);a=c&65535;b=c>>16;
     colors=View(planes[1]).le(4*i);
     auto channel=[](U v){return ((v&7)<<5 | (v>>11))&252;};
     lo=channel(View(planes[2]).half(4*i));hi=channel(View(planes[2]).half(4*i+2));
     alpha=View(planes[3]).le(4*i);
   }else{
     auto q=d.cut(128+i*(bc1?8:16),bc1?8:16);U c=q.le(bc1?0:8);a=c&65535;b=c>>16;
     colors=q.le(bc1?4:12);lo=bc1?255:q.at(0);hi=bc1?255:q.at(1);
     alpha=bc1?0:((uint64_t(q.le(4))<<16)|(q.le(0)>>16));
   }
   auto rgb=[](U c){return std::array<U,3>{((c>>11)*255+15)/31,(((c>>5)&63)*255+31)/63,((c&31)*255+15)/31};};
   auto ca=rgb(a),cb=rgb(b);
   for(U j=0;j<16;j++){
     U sx=x*4+j%4,sy=y*4+j/4;if(sx>=w||sy>=h)continue;
     U ci=(colors>>(j*2))&3;
     constexpr U remap[4]={0,1,3,6};
     U ai=mct?remap[(alpha>>(j*2))&3]:U(alpha>>(j*3))&7;
     U opacity=ai==0?lo:ai==1?hi:lo>hi?((8-ai)*lo+(ai-1)*hi)/7:ai<6?((6-ai)*lo+(ai-1)*hi)/5:ai==6?0:255;
     const U y0=face?rows[sy]:sy*size/h, x0=face?columns[sx]:sx*size/w;
     const U y1=face?(sy+1<h?rows[sy+1]:size):(sy+1)*size/h;
     const U x1=face?(sx+1<w?columns[sx+1]:size):(sx+1)*size/w;
     for(U v=y0;v<std::max(y0+1,y1);v++)
     for(U u=x0;u<std::max(x0+1,x1);u++){
       auto& dst=sums[v*size+u];
       for(U k=0;k<3;k++)dst[k]+=ci==0?ca[k]:ci==1?cb[k]:bc1&&a<=b?(ca[k]+cb[k])/2:((4-ci)*ca[k]+(ci-1)*cb[k])/3;
       dst[3]+=bc1&&a<=b&&ci==3?0:opacity;dst[4]++;
     }
   }
 }
 for(size_t i=0;i<sums.size();i++)for(U k=0;k<4;k++)
   out[offset+4*i+k]=B(sums[i][k]/std::max(1u,sums[i][4]));
}
} // gp_reader
