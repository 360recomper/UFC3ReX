// UDB theme. Never change guest texture data, including the Vale Tudo frame.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>
#include <mutex>
#include <algorithm>

namespace udb_wall {
constexpr unsigned size = 352 * 256 * 8;  // Xenos tiled DXT1, 1400 x 980
using Frame = std::vector<uint8_t>;
struct Album {
  std::array<Frame,7> photo;
  bool valid() const {
    for (unsigned i=0; i<photo.size(); ++i) {
      if (photo[i].size()!=size) return false;
      for (unsigned j=0; j<i; ++j) if (photo[i]==photo[j]) return false;
    }
    return true;
  }
};
// Main-menu time only. On re-entry resume the current still, never skip a slide.
constexpr unsigned fadeSteps=64;
constexpr uint64_t intervalMs=25000, fadeMs=1250;
struct Clock {
  unsigned index=0, mix=fadeSteps;
  uint64_t elapsed=0,last=0;
  bool active=false, pair=false;
  int advance(bool mainMix,uint64_t now) {
    if(!mainMix) {active=false; pair=false; mix=fadeSteps; return -1;}
    if(active && now>=last) elapsed+=now-last;
    active=true; last=now;
    if(elapsed>=intervalMs) {
      index=(index+1)%7; elapsed=0; pair=true;
    }
    const double t=pair && elapsed<fadeMs ? double(elapsed)/fadeMs : 1.0;
    mix=unsigned(t*t*(3.0-2.0*t)*fadeSteps+0.5);
    return int(index)+(pair?7:0);
  }
};
// Keep the native image at LOD 1. LOD 0 duplicates each outgoing BC1 texel
// 2x2 without recompressing it. Four blocks reuse the same endpoint palette.
inline Frame expandBC1(const Frame& src,unsigned pitch) {
  constexpr unsigned dstPitch=5632; // 700 BC1 blocks aligned to 256 bytes
  Frame out(dstPitch*490);
  for(unsigned y=0;y<245;y++) for(unsigned x=0;x<350;x++) {
    const auto* block=src.data()+y*pitch+8*x;
    for(unsigned j=0;j<2;j++) for(unsigned i=0;i<2;i++) {
      auto* target=out.data()+(2*y+j)*dstPitch+8*(2*x+i);
      std::memcpy(target,block,4);
      for(unsigned row=0;row<2;row++){
        unsigned nibble=(block[4+2*j+row]>>(4*i))&15;
        target[4+2*row]=target[5+2*row]=uint8_t((nibble&3)*5+(nibble>>2)*80);
      }
    }
  }
  return out;
}
// Capture only the exact native menu frames that were mirrored. Dropping a
// stale VA from the mirror cache is harmless. Never dereference a saved VA.
struct Mirrors {
  Album album;
  std::atomic<bool> ready{false};
  std::mutex mutex;
  int showing=-1;
  std::atomic<unsigned> mix{fadeSteps};
  std::vector<const void*> paired;
  void remember(const void* tex) {
    std::lock_guard lock(mutex);
    if(showing>=7 && paired.size()<32) paired.push_back(tex);
  }
  bool registered(const void* tex) {
    std::lock_guard lock(mutex);
    return std::find(paired.begin(),paired.end(),tex)!=paired.end();
  }
  std::vector<uint32_t> seen;
  const uint8_t* source(uint32_t va, const uint8_t* bytes, size_t count, const uint8_t** outgoing=nullptr) {
    if (!ready.load() || count!=size || !bytes) return bytes;
    for (int i=0; i<5; ++i) {
      if (std::memcmp(bytes,album.photo[i].data(),size)!=0) continue;
      std::lock_guard lock(mutex);
      if (std::find(seen.begin(),seen.end(),va)==seen.end()) {
        if (seen.size()==32) seen.erase(seen.begin());
        seen.push_back(va);
      }
      if(outgoing && showing>=7) *outgoing=album.photo[(showing-1)%7].data();
      return showing<0 ? bytes : album.photo[showing%7].data();
    }
    return bytes;
  }
  template<class Invalidate> void show(int n, Invalidate invalidate) {
    std::vector<uint32_t> refresh;
    {
      std::lock_guard lock(mutex);
      if (n==showing) return;
      showing=n;
      paired.clear();
      refresh.swap(seen);
    }
    // Never take a GPU lock while holding our registry lock.
    for (auto va:refresh) invalidate(va);
  }
};
inline Mirrors mirrors;
} // namespace udb_wall
