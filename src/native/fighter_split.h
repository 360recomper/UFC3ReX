#pragma once
#include <DirectXPackedVector.h>
namespace bd::gpu::kit {
inline void centroid(u8 *dst,const u8 *a,const u8 *b,const u8 *c){
  std::memcpy(dst,a,56);
  for(int k=0;k<12;k+=4){
    float x,y,z;std::memcpy(&x,a+k,4);std::memcpy(&y,b+k,4);std::memcpy(&z,c+k,4);
    float f=(x+y+z)/3.f;std::memcpy(dst+k,&f,4);
  }
  for(int k=40;k<48;k+=4){
    u32 x,y,z,t=0;std::memcpy(&x,a+k,4);std::memcpy(&y,b+k,4);std::memcpy(&z,c+k,4);
    for(int lo:{0,10,21}){
      int len=lo?11:10;u32 mask=(1u<<len)-1;
      auto signedVal=[&](u32 q){return int(q<<(32-lo-len))>>(32-len);};
      t|=(u32((signedVal(x)+signedVal(y)+signedVal(z))/3)&mask)<<lo;
    }
    std::memcpy(dst+k,&t,4);
  }
  for(int k=48;k<52;k++)dst[k]=u8((unsigned(a[k])+b[k]+c[k]+1)/3);
  using namespace DirectX::PackedVector;
  for(int k=52;k<56;k+=2){
    auto get=[&](const u8 *src){uint16_t h;std::memcpy(&h,src+k,2);return XMConvertHalfToFloat(h);};
    uint16_t h=XMConvertFloatToHalf((get(a)+get(b)+get(c))/3.f);std::memcpy(dst+k,&h,2);
  }
}
// Split only interiors with identical skin bindings. Keep the original boundary.
inline bool refine(VideoState &s,std::vector<u8> &vb,const std::vector<u32> &indices){
  u32 nv=u32(vb.size()/56),total=0;
  std::vector<u32> idx;idx.reserve(indices.size()*18);
  vb.reserve(vb.size()+indices.size()*56);
  auto tri=[&](u32 a,u32 b,u32 c){idx.insert(idx.end(),{a,a,a,b,c,c});};
  for(u32 j=2;j<indices.size();j++){
    u32 i=indices[j-2],k=indices[j-1],l=indices[j];if(i==k||k==l||i==l)continue;
    if(j&1)std::swap(i,k);
    const auto *a=vb.data()+56*i,*b=vb.data()+56*k,*c=vb.data()+56*l;
    ++total;
    if(!std::memcmp(a+16,b+16,24)&&!std::memcmp(a+16,c+16,24)){
       u32 q=u32(vb.size()/56);vb.resize(vb.size()+56);
       centroid(vb.data()+q*56,a,b,c);
       tri(i,k,q);tri(k,l,q);tri(l,i,q);
    } else tri(i,k,l);
  }
  if(!total)return false;
  auto v=UploadHostBytes(vb.data(),u32(vb.size()),16),i=UploadHostBytes(idx.data(),u32(idx.size()*4),4);
  if(!v.memory||!i.memory)return false;
  plume::RenderVertexBufferView vv(v.ref,u32(vb.size()));
  plume::RenderIndexBufferView ii(i.ref,u32(idx.size()*4),plume::RenderFormat::R32_UINT);
  s.command_list->setVertexBuffers(0,&vv,1,s.input_slots);
  s.command_list->setIndexBuffer(&ii);
  s.command_list->drawIndexedInstanced(u32(idx.size()),1,0,0,0);
  s.dirtyStates.vertexStreamFirst=0;s.dirtyStates.vertexStreamLast=0;s.dirtyStates.indices=true;
  return true;
}
}
