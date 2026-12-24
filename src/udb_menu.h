#pragma once
#include "udb_wallpaper.h"
#include "vt_gp_mode.h"
#include "ufc3_paths.h"
#include <fstream>
#include <windows.h>

namespace bd::gpu { void SvrMirrorInvalidate(uint32_t); void MarkAllTextureSlotsDirty(); }
namespace udb_wall {
namespace fs=std::filesystem;
namespace m=ufc3_menus;
inline uint32_t system(uint8_t* b) { return m::L32(b,0x83577434); }
inline bool mixed(uint8_t* b,uint32_t sys) {
  return sys && !(m::L32(b,sys+128)&16) && m::L32(b,sys+132)==1 && m::L32(b,sys+136)==1;
}
inline bool load() {
  if (rex::cvar::GetFlagByName("mods_enabled")=="false") return false;
  const fs::path root=rex::to_path(rex::cvar::GetFlagByName("mods_root"));
  if (root.empty()) return false;
  const auto folder=root/"DAT/menu/Textures";
  constexpr int ids[]={12,51,13,53,14,52,54};
  auto frame=[&](int id,int index,Frame& bytes) {
    auto file=folder/("menubg_00"+std::to_string(id/10)+"_00"+std::to_string(id%10)+".mpc");
    std::ifstream f(file,std::ios::binary);
    f.seekg(2048+722944*index);
    char header[52]{};
    if (!f.read(header,sizeof(header)) || std::memcmp(header,"360",3)) return false;
    bytes.resize(size);
    return bool(f.read(reinterpret_cast<char*>(bytes.data()),size));
  };
  Album a;
  for (int i=0;i<7;++i) {
    if (!frame(ids[i],0,a.photo[i])) return false;
    Frame original;
    if (i<5 && (!frame(11,i,original) || original!=a.photo[i])) return false;
  }
  if (!a.valid()) return false;
  mirrors.album=std::move(a);
  mirrors.ready=true;
  return true;
}
inline bool enabled() {
  static const bool ok=load();
  return ok;
}
// One migration per user data root. The game can exit before its next native
// save. Keep the initial selection only as a pending comparison, never write
// SYSTEM.DAT or request a save. Any confirmed user choice has priority, even
// an explicit return to the old selection.
inline fs::path marker() {
  auto root=ufc3_paths::UserDataRoot();
  if (!root.is_absolute()) return {};
  return root/"udb-all7-v2.once";
}
inline void finish() {
  auto file=marker();
  if (file.empty()) return;
  HANDLE h=CreateFileW(file.c_str(),FILE_APPEND_DATA,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
  if (h==INVALID_HANDLE_VALUE) return;
  const auto n=GetFileSize(h,nullptr);
  if (n==0 || n==12) {
    DWORD written=0;
    if (!WriteFile(h,"!",1,&written,nullptr) || written!=1)
      REXLOG_WARN("[udb7] could not record theme confirmation");
  }
  CloseHandle(h);
}
inline void seed(uint8_t* b,uint32_t sys) {
  auto file=marker();
  if (file.empty()) return;
  auto flags=m::L32(b,sys+128);
  const std::array<uint32_t,3> old{flags&16,m::L32(b,sys+132),m::L32(b,sys+136)};
  if (mixed(b,sys)) {finish(); return;}
  HANDLE h=CreateFileW(file.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
  if (h==INVALID_HANDLE_VALUE) return;
  bool created=GetLastError()!=ERROR_ALREADY_EXISTS;
  DWORD got=0;
  bool use=false;
  if (created) {
    use=WriteFile(h,old.data(),sizeof(old),&got,nullptr) && got==sizeof(old);
  } else if (GetFileSize(h,nullptr)==sizeof(old)) {
    std::array<uint32_t,3> original{};
    use=ReadFile(h,original.data(),sizeof(original),&got,nullptr) && got==sizeof(original) && original==old;
    if (!use) { CloseHandle(h); finish(); return; }
  }
  CloseHandle(h);
  if (!use) return;
  REXLOG_INFO("[udb7] {} selection {}/{} dlc={} -> 1/1",created?"first":"pending",old[1],old[2],bool(old[0]));
  m::S32(b,sys+128,flags&~16u);
  m::S32(b,sys+132,1);
  m::S32(b,sys+136,1);
}
inline std::atomic<bool> checked{false};
inline void beforeBind(uint8_t* b) {
  uint32_t sys=system(b);
  if (!sys || !m::L32(b,sys+132) || !m::L32(b,sys+136) || !enabled()) return;
  if (!checked.exchange(true)) seed(b,sys);
  REXLOG_INFO("[udb7] binding {}/{} dlc={}",m::L32(b,sys+132),m::L32(b,sys+136),bool(m::L32(b,sys+128)&16));
}
inline void tick(uint8_t* b,uint32_t vt,uint64_t now) {
  static Clock clock;
  static int active=-1;
  if (!mirrors.ready.load()) return;
  const bool collection=mixed(b,system(b));
  int index=clock.advance(vt==m::kMainMenuVt && collection,now);
  if(collection && vt && vt!=m::kMainMenuVt && !ufc3_vt_gp::Active()) {
    if(ufc3_vt_gp::RulesetScene(vt,ufc3_venues::GameMode(b))) {
      // Follow the native cursor before accept, even when the Vale Tudo tile is unavailable.
      const uint32_t flow=m::L32(b,m::kFlowPtr);
      if(flow && m::L32(b,flow+312)==1 && !ufc3_vt_gp::valeTile.load()) index=1;
    } else if(ufc3_venues::GameMode(b)==8) {
      const uint32_t tour=m::L32(b,0x8335D5B8);
      if(tour && m::L32(b,tour+20)==1) index=1;
    }
  }
  if(mirrors.mix.load(std::memory_order_relaxed)!=clock.mix) {
    mirrors.mix.store(clock.mix,std::memory_order_relaxed);
    bd::gpu::MarkAllTextureSlotsDirty();
  }
  if (active==index) return;
  active=index;
  mirrors.show(index,bd::gpu::SvrMirrorInvalidate);
  REXLOG_INFO("[udb7] menu index {} pair={}",index<0 ? -1 : index%7,index>=7);
}
}
REX_EXTERN(__imp__sub_82AC7C70);
extern "C" REX_FUNC(sub_82AC7C70) {
  if (ctx.r4.u32) udb_wall::beforeBind(base);
  __imp__sub_82AC7C70(ctx,base);
}

REX_EXTERN(__imp__sub_82A45E68);
extern "C" REX_FUNC(sub_82A45E68) {
  // Only called from the native positive confirmation path (82A469A0).
  const auto options=ctx.r3.u32;
  __imp__sub_82A45E68(ctx,base);
  if (options && udb_wall::mirrors.ready.load() &&
      ufc3_menus::L32(base,options+412)==1) {
    udb_wall::checked=true;
    udb_wall::finish();
    REXLOG_INFO("[udb7] native theme choice confirmed");
  }
}
