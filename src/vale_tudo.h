#pragma once
#include "vt_gp_mode.h"
// Exhibition and Grand Prix. The third cursor is UI state. The guest only receives 0 (UFC) or 1 (PRIDE).
namespace ufc3_vt {
namespace v = ufc3_venues;
namespace m = ufc3_menus;
constexpr uint32_t kSelect = ufc3_vt_gp::kExhibition, kRule = ufc3_rules::kSettings + 0x32922;
constexpr int kArt = 0x5654004D;  // dedicated non-fighter slot, released with the UI texture cache
inline std::atomic<int> visible{-1}, prior{-1};
inline std::atomic<bool> posted{false}, ready{false};
inline uint32_t selector = 0;
inline std::atomic<int> pending{-1};
inline bool Active() { return prior.load() >= 0; }
// EXH_opt_pr.mad is identical for Xbox and PlayStation. Keep the native row
// text, focus animations and controls. Strip only the two arrows and the pip
// group from each locked row after the game updates the layout instance.
inline void FixedRowIcons(uint8_t* b, uint32_t layout) {
  if (visible.load()!=3 || !Active() || !layout) return;
  const uint32_t nodes=m::L32(b,layout+16);
  if (!nodes) return;
  const uint32_t root=m::L32(b,nodes+4);
  if (!root || m::L32(b,root+32)!=356) return;
  // sub_82B31128 steps 316-byte nodes. Validate the complete layout fingerprint
  // before touching instance alpha. Unknown layouts keep their native icons.
  struct Icon { uint32_t index, name; };
  constexpr Icon icons[]={
    {66,0x6489cfef}, {68,0x6489cfee}, {72,0x164a5cb6},    // weight
    {126,0x6589d158},{128,0x6589d159},{132,0x144a5963},   // rounds
    {246,0x1eab0f82},{248,0x64e8e8e5},{252,0x184a5f95},   // rules
  };
  for (auto icon : icons) {
    const uint32_t node=m::L32(b,nodes+316*icon.index+4);
    const uint32_t info=node ? m::L32(b,node) : 0;
    if (!info || m::L32(b,info)!=icon.name) return;
  }
  // Local and composed RGBA in sub_82B2C7B8 / sub_82B2A7C0.
  for (auto icon : icons) {
    const uint32_t instance=nodes+316*icon.index;
    b[instance+59]=b[instance+123]=0;
  }
}
inline bool Preparing() { return Active() || pending==2; }
inline int SavedHands() {
  int n = prior.load();
  return n < 0 ? ufc3_bk::HandsRef().load(std::memory_order_relaxed) : n;
}
inline bool Historic(int i) {
  if(i<0 || i>=int(v::Venues().size())) return false;
  const auto& a=v::Venues()[i];
  if(!a.pride || a.base!=20 || !a.arena || !a.no_walkouts) return false;
  return (a.id==78 && a.name=="BRASILIA 1980" && v::VenueOct(a)==2) ||
         (a.id==79 && a.name=="CLUBE 1955" && v::VenueOct(a)==2) ||
         (a.id==80 && a.name=="JAULA BAIXA" && v::VenueOct(a)==0);
}
inline bool ExtraRing(int i) {
  if (i<0) return false;
  const auto& a = v::Venues()[i];
  if (!a.pride || a.base!=20 || !a.arena) return false;
  return Historic(i) || (a.id==75 && a.name=="PANCRASE 1995") ||
         (a.id==76 && a.name=="THAI GYM" && a.no_walkouts);
}
inline bool OrdinaryExhibition(uint8_t* b) {
  if (Active() || v::GameMode(b)!=3) return false;
  std::lock_guard lock(ufc3_legend::g_mu);
  return ufc3_legend::g.rule.empty();
}
// Bake the selected event's broadcast look once, before upload. Leave the PNG and live logos intact.
inline void GradePhoto(std::vector<uint8_t>& pixels, int w, int h) {
  const auto src = pixels;
  auto sat=[](float v) {return std::clamp(v,0.f,1.f);};
  auto luma=[&](int x,int y) {
    const auto* p=src.data()+4*(w*std::clamp(y,0,h-1)+std::clamp(x,0,w-1));
    return .26f*p[0]+.63f*p[1]+.11f*p[2];
  };
  uint32_t seed=77;
  for (int y=0;y<h;++y) for (int x=0;x<w;++x) {
    const int i=4*(y*w+x);
    const float L=luma(x,y);
    // Suppress compression noise, then restore broader facial contrast.
    const float soft=.36f*L+.16f*(luma(x-1,y)+luma(x+1,y)+luma(x,y-1)+luma(x,y+1));
    const float surround=.25f*(luma(x-7,y)+luma(x+7,y)+luma(x,y-7)+luma(x,y+7));
    float t=sat((soft-31.f)/228.f);
    t=t*(.68f+.32f*t*(3.f-2.f*t));
    const float u=2.f*x/w-1.f,v=2.f*y/360.f-1.f;
    const float falloff=1.f-.30f*sat(.88f*u*u+.55f*v*v);
    const float blue=sat((src[i+2]-src[i]-24.f)/60.f);
    const float gold=sat((src[i+1]-src[i+2]-45.f)/50.f);
    const float accent=std::max(blue,gold);
    seed=1664525u*seed+1013904223u;
    const float grain=(int(seed>>24)-128)*.035f;
    const float value=(249.f*t+.145f*(soft-surround)+grain)*falloff;
    for (int c=0;c<3;++c) {
      const float chroma=(src[i+c]-L)*(.135f+.59f*accent);
      const float tint=c==0 ? 4.f*t : (c==2 ? 3.f-5.f*t : 0.f);
      pixels[i+c]=uint8_t(std::clamp(2.f+value+chroma*falloff+tint,0.f,255.f));
    }
  }
}
inline bool LoadPNG(const char* file, int slot, int w, int h) {
  auto path = pt6::input(v::StageDir() / file);
  std::error_code ec;
  auto size = std::filesystem::file_size(path, ec);
  std::vector<uint8_t> bytes;
  if (ec || !size || size > (12u<<20) || !ufc3_portrait::ReadAt(path, 0, uint32_t(size), bytes)) return false;
  auto image = std::make_shared<ufc3_portrait::Image>();
  int x=0,y=0;
  image->rgba = rex::ui::DecodeImageRGBA(bytes.data(),bytes.size(),x,y);
  if (image->rgba.empty() || x!=w || y!=h) return false;
  if (slot==kArt+1 && image->rgba.size()==size_t(w)*h*4) {
    GradePhoto(image->rgba,x,y);
    REXLOG_INFO("[vt] broadcast grade applied to selected photo");
  }
  image->w=x; image->h=y;
  auto& c=ufc3_portrait::C();
  std::lock_guard lock(c.m);
  c.images[slot]=image;
  return true;
}
inline bool Available() {
  int n = v::VenueIndex(77);
  if (n < 0 || !ufc3_pack::Active()) return false;
  const auto& arena = v::Venues()[n];
  if (!arena.pride || arena.base != 20 || !arena.no_walkouts || !arena.arena || arena.name != "VALE TUDO BRASIL") return false;
  static const bool art=[]{
    if (!LoadPNG("vale_tudo.png",kArt,1200,912)) return false;
    const bool dedicated=LoadPNG("vale_tudo_photo.png",kArt+1,640,477) &&
                         LoadPNG("vale_tudo_marks.png",kArt+2,1024,1280);
    REXLOG_INFO("[vt] photo ready {}",dedicated);
    return true;
  }();
  return art;
}
class Selector final : public rex::ui::ImGuiDialog {
 public:
  explicit Selector(rex::ui::ImGuiDrawer* d) : rex::ui::ImGuiDialog(d) {}
  void OnClose() override { posted = false; }
  void OnDraw(ImGuiIO& io) override {
    int p = visible.load();
    if (p < 0) { Close(); return; }
    float w = io.DisplaySize.x, h = io.DisplaySize.y, k = std::min(w/1920.f, h/1080.f);
    if (k <= 0) return;
    const ufc3_portrait::Image* info = nullptr;
    auto tex = ufc3_portrait::Texture(kArt, ufc3_reveal::S().immediate, &info);
    if (!tex) return;
    auto pt = [&](float x, float y) { return ImVec2((w-1920*k)*.5f+x*k, (h-1080*k)*.5f+y*k); };
    auto dl = ImGui::GetBackgroundDrawList();
    // Render only the selected VT background between the live header and button legend.
    // Reuse the stock two dimmed logo textures over it. All other menu states stay native.
    if (p==2) {
      auto photo=ufc3_portrait::Texture(kArt+1,ufc3_reveal::S().immediate,&info);
      auto marks=ufc3_portrait::Texture(kArt+2,ufc3_reveal::S().immediate,&info);
      if (photo && marks) {
        // The stock chrome is slanted. Follow its edges so the prior wallpaper never shows through.
        auto quad=[&](float l,float r,float top,float a,float b,float bottom) {
          auto uv=[](float x,float y){return ImVec2(x/1920.f,y/1431.f);};
          dl->AddImageQuad(reinterpret_cast<ImTextureID>(photo),pt(l,top),pt(r,top),pt(b,bottom),pt(a,bottom),
                           uv(l,top),uv(r,top),uv(b,bottom),uv(a,bottom),IM_COL32(209,207,207,255));
        };
        quad(0,1920,0,0,1920,60);
        quad(0,260,60,0,190,130);
        quad(0,1920,130,0,1920,908);
        quad(1736,1920,908,1638,1920,1004);
        quad(0,1920,1004,0,1920,1080);
        dl->AddRectFilledMultiColor(pt(0,0),pt(1920,60),IM_COL32(5,7,14,170),IM_COL32(5,7,14,170),
                                    IM_COL32(5,7,14,50),IM_COL32(5,7,14,50));
        dl->AddRectFilledMultiColor(pt(0,130),pt(1920,908),IM_COL32(5,7,14,11),IM_COL32(5,7,14,11),
                                    IM_COL32(5,7,14,159),IM_COL32(5,7,14,159));
        dl->AddRectFilledMultiColor(pt(0,1004),pt(1920,1080),IM_COL32(5,7,14,167),IM_COL32(5,7,14,167),
                                    IM_COL32(5,7,14,228),IM_COL32(5,7,14,228));
        auto logo=[&](float cx,float cy,float width,float height,float v0,float v1) {
          auto id=reinterpret_cast<ImTextureID>(marks);
          dl->AddImage(id,pt(cx-width/2,cy-height/2+5),pt(cx+width/2,cy+height/2+5),{0,v0},{1,v1},IM_COL32(0,0,0,220));
          dl->AddImage(id,pt(cx-width/2,cy-height/2),pt(cx+width/2,cy+height/2),{0,v0},{1,v1},IM_COL32(127,133,144,245));
        };
        logo(548,512,678,424,0,.5f);
        logo(1348,506,563,352,.5f,1);
      }
    }
    // Match Options shares the selector footer only. The game draws the entire menu.
    if (p==2 || p==3) {
      // Restore just the stock mark's footprint. Keep the native button legend and scrolling tips.
      auto band=[&](float a,float b,ImU32 top,ImU32 bottom) {
        dl->AddRectFilledMultiColor(pt(208,a),pt(443,b),top,top,bottom,bottom);
      };
      constexpr auto silver=IM_COL32(120,156,200,255), blue=IM_COL32(5,103,211,255),
                     navy=IM_COL32(3,49,110,255), edge=IM_COL32(2,5,8,255), bar=IM_COL32(33,35,33,255);
      band(908,910,silver,silver);
      band(910,912,silver,blue);
      band(912,956,blue,navy);
      band(956,960,navy,edge);
      band(960,970,edge,bar);
      band(970,999,bar,bar);
      band(999,1004,bar,edge);
      dl->AddImage(reinterpret_cast<ImTextureID>(tex),pt(196,906),pt(450,1002),{0,.5f},{1,1});
      if (p==3) return;
    }
    float y = p==2 ? .5f : 0.f;
    float hw = p==2 ? 303.f : 276.f, hh = hw*.38f;
    dl->AddImage(reinterpret_cast<ImTextureID>(tex),pt(960-hw,762-hh),pt(960+hw,762+hh),{0,y},{1,y+.5f});
    if (!ready.exchange(true)) REXLOG_INFO("[vt] selector drawn {} x {}", w, h);
  }
};
inline void Start(uint8_t* b) {
  if (Active() || ufc3_rules::g_fight_on) return;
  prior = ufc3_bk::Hands();
  ufc3_rules::PushFightRules(ufc3_rules::StockFightRules({
      {"ufc3_rules","valetudo"}, {"ufc3_rule_round_format","custom"}, {"ufc3_rule_rounds","1"},
      {"ufc3_rule_round_minutes","30"}, {"ufc3_rule_first_round_minutes","30"}}), "Vale Tudo Exhibition");
  ufc3_bk::HandsRef() = ufc3_rules::PresetHands(REXCVAR_GET(ufc3_rules));
  if (ufc3_bk::g_pad_ctx) ufc3_jukebox::EnterBrazil(*ufc3_bk::g_pad_ctx, b);
  REXLOG_INFO("[vt] started hands {} -> {} default venue 77", prior.load(), ufc3_bk::Hands());
}
inline void End(uint8_t* b) {
  if (!Active()) return;
  ufc3_rules::PopFightRules(b, "leave Vale Tudo");
  ufc3_bk::HandsRef() = prior.load();
  prior = -1;
  ufc3_jukebox::LeaveBrazil();
  REXLOG_INFO("[vt] restored hands {} rules {}", ufc3_bk::Hands(), REXCVAR_GET(ufc3_rules));
}
// The script's own Cmn_UPchg animations dim PRIDE when the cursor moves below the two logos.
inline bool Clip(uint8_t* b, const char* label) {
  namespace ts = ufc3_tscreen;
  if (!ufc3_bk::g_pad_ctx || !selector) return false;
  const auto& parent = *ufc3_bk::g_pad_ctx;
  uint32_t control = m::L32(b,selector+224);
  if (!control) return false;
  uint32_t layout = ts::Call(sub_8295C228,parent,b,control,ts::GuestA(b,"Cmn_UPchg"));
  if (!layout) return false;
  PPCContext ctx = parent;
  ctx.r1.u64 = ts::Sp(parent);
  ctx.r3.u64 = control;
  ctx.r4.u64 = ts::GuestA(b,label);
  ctx.r5.u64 = layout;
  ctx.r6.u64 = 0;
  ctx.r9.u64 = 1;
  ctx.f1.f64 = ctx.f2.f64 = 0;
  sub_82921A28(ctx,b);
  if (m::Trace()) REXLOG_INFO("[vt] clip {} -> {}",label,ctx.r3.s32);
  return ctx.r3.u32!=0;
}
inline void (*previous)(uint8_t*,uint32_t,uint32_t) = nullptr;
inline void Backdrop(uint8_t* b, bool on) {
  static v::Trn tr{"Vale Tudo",""};
  if(on==tr.applied)return;
  if(on){
    auto sys=m::L32(b,0x83577434);
    if(!sys || (m::L32(b,sys+128)&16))return;
    auto group=m::L32(b,sys+132),set=m::L32(b,sys+136);
    if(group<1||group>5||set<1||set>4)return;
    auto path=std::filesystem::path("DAT/menu/Textures")/("menubg_00"+std::to_string(group)+"_00"+std::to_string(set)+".mpc");
    auto src=pt6::input(std::filesystem::path(rex::cvar::GetFlagByName("mods_root"))/path);
    std::error_code ec;
    if(!std::filesystem::is_regular_file(src,ec))src=std::filesystem::path(rex::cvar::GetFlagByName("game_data_root"))/path;
    auto dst=rex::filesystem::GetExecutableFolder()/"vt_bg.bin";
    v::TrswEntry pair;
    if(!ufc3_portrait::ReadAt(src,2048+4*722944+52,722944-52,pair.stock) ||
       !ufc3_portrait::ReadAt(dst,0,722944-52,pair.venue))return;
    tr.trsw.clear();tr.trsw.push_back(std::move(pair));
  }
  v::TrswScan(tr,!on);
  REXLOG_INFO("[vt-bg] swap {} copies {}",on,tr.trsw.front().hits.size());
  v::TrswApply(tr,on);
}
inline void Pad(uint8_t* b, uint32_t user, uint32_t state) {
  if (previous) previous(b,user,state);
  // The Hands guard in bare_knuckle.h locks the preset. Keep R3 for both fighters.
  if (user) return;
  uint32_t flow = m::L32(b,m::kFlowPtr), sc = flow ? m::L32(b,flow+16) : 0;
  uint32_t vt = sc >= 0x10000 ? m::L32(b,sc) : 0;
  static uint32_t last = 0;
  static int held = 0;
  static uint64_t showAt = 0, dimAt = 0;
  static bool below = false, sendRight = false, sendLeft = false;
  const uint64_t now = GetTickCount64();
  const bool gpSelector = vt == ufc3_vt_gp::kSelector;
  if (vt != last) {
    // The game constructs TOU_OPTION before the scene switch, so the latch is set
    // at confirm, never here. Keep it through loading, bracket edits and bouts.
    ufc3_vt_gp::highlight = -1;
    ufc3_vt_gp::valeTile = false;
    if (vt == m::kMainMenuVt || vt == kSelect || vt == m::kMatchOptsVt)
      ufc3_vt_gp::Reset();
    if (vt == ufc3_vt_gp::kOptions && ufc3_vt_gp::Active())
      REXLOG_INFO("[vt-gp] options venue {}",ufc3_vt_gp::Venue());
    last = vt;
    const bool gpBackdrop = ufc3_vt_gp::Active() && v::GameMode(b)==8 && !gpSelector && !ufc3_rules::g_fight_on;
    if (vt==m::kSelectFighterVt || vt==m::kMatchOptsVt || vt==0x8210D860 || vt==kSelect) {
      auto sys=m::L32(b,0x83577434);
      if(sys) REXLOG_INFO("[vt-bg] scene {:08X} theme {}/{} flags {:08X}",vt,m::L32(b,sys+132),m::L32(b,sys+136),m::L32(b,sys+128));
    }
    if (gpSelector || vt == kSelect || vt == m::kMatchOptsVt || vt == m::kMainMenuVt) {
      if (m::Trace()) REXLOG_INFO("[vt] scene {:08X} mode {} top {} key {} native {} byte {} hands {} rules {}",
          vt, v::GameMode(b), b[flow+0x74+m::kMainTopKey], b[flow+0x77], m::L32(b,flow+312),
          b[kRule], ufc3_bk::Hands(), REXCVAR_GET(ufc3_rules));
      bool returning = gpSelector ? ufc3_vt_gp::Active() : Active();
      if (gpSelector) ufc3_vt_gp::Reset();
      if (vt == m::kMatchOptsVt && pending==2 && v::GameMode(b)==3 && m::L32(b,flow+312)==1) Start(b);
      pending = -1;
      if (gpSelector || vt == kSelect || vt == m::kMainMenuVt) End(b);
      if ((gpSelector || (vt==kSelect && v::GameMode(b)==3)) && !ufc3_rules::g_fight_on && Available()) {
        std::lock_guard lock(ufc3_legend::g_mu);
        auto& rs = ufc3_reveal::S();
        if (ufc3_legend::g.rule.empty() && rs.drawer && rs.post && rs.immediate) {
          selector = sc;
          held = 0;
          sendLeft = sendRight = false;
          below = returning && m::L32(b,flow+312)==1;
          ufc3_vt_gp::valeTile = below;
          showAt = now+420;
          dimAt = below ? now+700 : 0;
        }
      }
    }
    // Start() commits a fresh Exhibition choice above, before the native wallpaper swap.
    Backdrop(b, gpBackdrop || (Active() && (vt==m::kSelectFighterVt || vt==0x8210D860 || vt==m::kMatchOptsVt)));
  }
  if (ufc3_bk::g_pad_ctx) ufc3_jukebox::Recue(*ufc3_bk::g_pad_ctx, b);  // after End() above, or a theme that failed
  if (vt==m::kMatchOptsVt && Active()){
    selector=0;ready=false;visible=3;
    if (!posted.exchange(true)) ufc3_reveal::S().post([] {
      if (auto d=ufc3_reveal::S().drawer) new Selector(d); else posted=false;
    });
    return;
  }
  if(visible==3)visible=-1;
  if ((!gpSelector && vt != kSelect) || sc != selector) {
    if (selector) { selector = 0; visible = -1; ready = false; ufc3_vt_gp::valeTile = false; }
    return;
  }
  if (now < showAt) return;
  bool pride = m::L32(b,flow+312)!=0;
  visible = below ? 2 : int(pride);
  if (gpSelector) ufc3_vt_gp::highlight = visible.load();
  if (!posted.exchange(true)) ufc3_reveal::S().post([] {
    if (auto d=ufc3_reveal::S().drawer) new Selector(d);
    else posted=false;
  });
  if (!ready) return;
  const uint16_t buttons = ufc3_bk::Load16(b,state+4);
  int x = int16_t(ufc3_bk::Load16(b,state+8)), y = int16_t(ufc3_bk::Load16(b,state+10));
  int dir = (buttons&2)||y< -17500 ? 2 : (buttons&1)||y>17500 ? 1 :
            (buttons&4)||x< -17500 ? 4 : (buttons&8)||x>17500 ? 8 : 0;
  if (dir != held) {
    held = dir;
    sendLeft = sendRight = false;
    if (dir && !(buttons&0x1000)) {
      pending = -1;
      if (gpSelector) ufc3_vt_gp::Reset();
    }
    if (below && dir && dir!=2) {
      below = false;
      dimAt = 0;
      Clip(b,"prd_on");
      Clip(b,"prd_oned");
    } else if (!below && (dir==2 || (dir==8 && pride))) {
      below = true;
      sendRight = !pride;
      dimAt = now+(pride ? 0 : 350);
    } else if ((dir==4 && pride) || (dir==8 && !pride)) {
      sendRight = dir==8;
      sendLeft = dir==4;
    }
    if (m::Trace() && dir) REXLOG_INFO("[vt] direction {} pride {} below {}",dir,pride,below);
  }
  if (below && dimAt && now>=dimAt) {
    if (pride) {
      Clip(b,"prd_off");
      Clip(b,"prd_offed");
    } else below = false;
    dimAt = 0;
  }
  ufc3_vt_gp::valeTile = below;
  if (dir) {
    b[state+5] = (b[state+5]&0xF0) | (sendRight ? 8 : sendLeft ? 4 : 0);
    std::memset(b+state+8,0,4);
  }
  if (gpSelector) {
    ufc3_vt_gp::highlight = below ? 2 : int(pride);
    if (buttons&0x2000) ufc3_vt_gp::Reset();
    else if (buttons&0x1000) {
      // GP shares FIRSTACTION (829C2280) and the flow +312 native cursor.
      // 8294C170 commits PRIDE to tournament +20. Avoid accepting while that
      // cursor is still moving from UFC to PRIDE underneath the third tile.
      if (below && !pride) b[state+4] &= 0xEF;
      else {
        if (below && !ufc3_vt_gp::Active()) REXLOG_INFO("[vt-gp] Vale Tudo confirmed on PRIDE bracket");
        ufc3_vt_gp::Accept(below);
        if (!below) ufc3_vt_gp::highlight = int(pride);
      }
    }
    return;
  }
  if (buttons&0x2000) pending = -1;
  else if (buttons&0x1000) {
    if (below && !pride) b[state+4] &= 0xEF;
    else if (below) pending = 2;
  }
}
inline const bool install = (previous = ufc3_bk::g_on_pad, ufc3_bk::g_on_pad = &Pad, true);
}  // namespace ufc3_vt
