#pragma once
// Include after tour_arena.h. Card data and corners remain stock. A compact, visible
// suffix travels with the existing UTF-16 event name, including ordinary save/load.
#include "card_belts.h"
REXCVAR_DEFINE_BOOL(ufc3_event_options, false, "ufc3", "Event Settings: native type and venue list");

#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
namespace gp_open {
void onEvent(uint8_t*,uint32_t,const Field&,uint32_t,uint32_t,bool=false);
}
#endif
namespace ufc3_event_classes {inline void Frame(PPCContext&,uint8_t*);}
namespace ufc3_event_ref { inline uint32_t Resolve(uint8_t*,uint32_t); }
namespace ufc3_event {
using ufc3_quick::L16;
using ufc3_quick::L32;
using ufc3_quick::S16;
using ufc3_quick::S32;
namespace v = ufc3_venues;
constexpr uint32_t kEventPtr = 0x8335E8AC, kSet = 0x82113790, kFcs = 0x82113A48, kList = 0x8211D800, kTop = 0x82112438,
                   kMs = 0x821221C0;
constexpr uint32_t kSettings = v::kSettings, kBlock = kSettings + 0x32920, kRef = kSettings + 0xa1d0;
constexpr int kMaxName = 29;  // 60 bytes before the first 12-byte bout
struct Pick {
  int rules = 0, arena = 0;
};  // arena 0 = stock card, 20 = Saitama, otherwise venues.txt
inline const char* Rule(int r) { return r == 1 ? "PRIDE" : r == 2 ? "VALE TUDO" : r == 3 ? "GAME" : "UFC"; }
inline int Index(int id) { return id >= 50 && id <= 99 ? v::VenueIndex(id) : -1; }
inline constexpr int kJapan97 = v::kJapan97;
inline bool Pride(int id) {
  // UFC Japan runs on Saitama geometry, but uses UFC presentation in Event Mode.
  if (id == kJapan97) return false;
  int i = Index(id);
  return id == 20 || (i >= 0 && v::Venues()[i].pride);
}
inline bool Supported(const v::Venue& a) {
  // Exclude the training hall and rings without a tested fight stage.
  return a.id >= 50 && a.id <= 99 &&
         (a.pride || a.id == kJapan97 ? a.base == 20 : a.base >= 0 && a.base < 20);
}
inline std::string Tag(Pick p) {
  if (!p.arena && !p.rules) return {};
  return fmt::format(" [!{}{:02}]", "UPVG"[p.rules], p.arena);
}
inline Pick Parse(const std::u16string& s) {
  if (s.size() < 7) return {};
  auto end = s.substr(s.size() - 7);
  if (end.substr(0, 3) != u" [!" || end[6] != u']' || end[4] < '0' || end[4] > '9' || end[5] < '0' || end[5] > '9')
    return {};
  int rule = end[3] == 'U' ? 0 : end[3] == 'P' ? 1 : end[3] == 'V' ? 2 : end[3] == 'G' ? 3 : -1;
  int id = 10 * (end[4] - '0') + end[5] - '0';
  if (rule < 0 || (id != 0 && id != 20 && id < 50)) return {};
  return {rule, id};
}
inline std::u16string Name(uint8_t* b, uint32_t addr) {
  std::u16string s;
  for (int i = 0; i <= kMaxName; i++) {
    uint16_t ch = L16(b, addr + i * 2);
    if (!ch) break;
    s.push_back(ch);
  }
  return s;
}
inline uint32_t Card(uint8_t* b) {
  uint32_t obj = L32(b, kEventPtr);
  return obj && ufc3_quick::Readable(b, obj, 166) ? obj + 8 : 0;
}
inline Pick selection;
inline uint32_t editor = 0;
inline bool changed = false;
// KeybordIsEnd copies into the card before Continue. Keep the native preview,
// but only undo our own keyboard writes when Settings is abandoned.
inline uint32_t editCard = 0, pendingCard = 0;
struct NamePreview {
  uint32_t card = 0;
  uint8_t before[2*(kMaxName+1)], after[2*(kMaxName+1)];
};
inline NamePreview preview;
inline void LeaveEditor(uint8_t* b, bool gap=false) {
  ufc3_tscreen::SetEventCaption(0);
  editCard = editor = 0;
  if (!preview.card) return;
  auto addr = Card(b);
  if (gap && !addr) return;  // Retry the rollback on the next published scene.
  if (addr == preview.card && !std::memcmp(b+addr,preview.after,sizeof preview.after))
    std::memcpy(b+addr,preview.before,sizeof preview.before);
  preview.card = 0;
}

inline constexpr int arenas[] = {0,0,0,0,0,0,0,51,54,55,60,67,69,70,71,92,20,56,57,58,66,90,91,75,76,78,79,80,77};
inline bool Brazil(int id) {return id>=75 && id<=80;}
inline bool PrideCard(uint8_t* b) {
  const auto card=Card(b);
  if(!card || !REXCVAR_GET(ufc3_event_options) || v::GameMode(b)!=11) return false;
  auto p=Parse(Name(b,card));
  return Pride(p.arena);
}
inline int row=-1;
inline bool manualRules=false;
// Keep STAGE_SELECT indices stable for previews, native scene state and saved cards.
// Japan is the last UFC choice although it uses native row 22.
inline constexpr int kJapanRow = 22;
static_assert(arenas[kJapanRow] == kJapan97);
inline constexpr int kVenueCapacity = 17;
inline int Promotion(int i){return i==kJapanRow ? 0 : i>=23 ? 2 : i>=16 ? 1 : 0;}
inline int StartRow(int p){return p==2 ? 23 : p==1 ? 16 : 0;}
inline int VenueCount(int p){return p==0 ? kVenueCapacity : 6;}
inline int LocalRow(int i){return i==kJapanRow ? kVenueCapacity-1 : i-StartRow(Promotion(i));}
inline int GlobalRow(unsigned i){
  int p=Promotion(row);
  if(i>=unsigned(VenueCount(p)))return -1;
  return p==0 && i==kVenueCapacity-1 ? kJapanRow : StartRow(p)+int(i);
}
inline void Edit(uint8_t* b, uint32_t scene, uint16_t) {
  if(editor!=scene){
    LeaveEditor(b);
    pendingCard=0;
    editCard=Card(b);
    editor=scene; changed=false; row=-1;
    selection=Parse(Name(b,scene+256));manualRules=false;
    if (selection.arena) for (int i=7;i<int(std::size(arenas));++i)
      if(arenas[i]==selection.arena) {S32(b,scene+392,i);break;}
  }
  int n=int(L32(b,scene+392));
  if(n==row || n<0 || n>=int(std::size(arenas))) return;
  if(row>=0 || (!selection.arena && n>=7)){
    int id=arenas[n];
    if(row<0 || Promotion(row)!=Promotion(n))manualRules=false; selection={manualRules?selection.rules:Promotion(n),id};
    changed=true;
  }
  if(row<0) manualRules=selection.rules!=Promotion(n);
  row=n;
  REXLOG_INFO("[event] native venue row {} = {} {}",row,Rule(selection.rules),selection.arena);
}
inline void Commit(uint8_t* b) {
  auto addr = Card(b);
  if (!addr) return;
  auto name = Name(b, addr);
  auto t = Tag(selection);
  const auto stored = Tag(Parse(name));
  // A rename alone has no row change. Leave ordinary stock names alone.
  if (!changed && (t.empty() || t==stored)) return;
  name.resize(name.size() - stored.size());
  if (name.size() + t.size() > kMaxName) {
    // Preserve the seven-unit legacy save tag on custom cards. Do not
    // truncate a UTF-16 pair or write into the first matchup.
    name.resize(kMaxName-t.size());
    if(!name.empty() && (name.back() & 0xfc00)==0xd800) name.pop_back();
    REXLOG_WARN("[event] custom event title shortened for venue tag");
  }
  name.append(t.begin(), t.end());
  for (size_t i = 0; i <= name.size(); ++i) S16(b, addr + 2 * i, name[i]);
  REXLOG_INFO("[event] card {:08X} stored '{}' length {}", addr, t, name.size());
  changed = false;
}

// Only the native NEXT_SCENE handler arms this retry. A null flow poll
// can retire the editor before FCS, so keep the accepted card independently.
inline void FinishPending(uint8_t* b) {
  if (!pendingCard) return;
  auto addr=Card(b);
  if (!addr) return;
  if (addr==pendingCard) Commit(b);
  pendingCard=0;
}

inline void (*on_tick)(uint8_t*) = nullptr;
inline void (*on_defense)(uint8_t*, bool) = nullptr;
// Event setup writes the two exhibition pad defaults before the native side
// picker assigns any humans. Keep those defaults distinct from actual choices.
struct EventPads {
  bool defaultRed=false,defaultPair=false;
  void Owner(unsigned side,unsigned lr,unsigned value){
    if(side==0){
      defaultRed=lr==0x82ED194C && value==0;
      defaultPair=false;
    }else{
      defaultPair=defaultRed && lr==0x82ED1928 && value==1;
      defaultRed=false;
    }
  }
  bool Consume(unsigned red,unsigned blue){
    bool clear=defaultPair && red==0 && blue==1;
    *this={};
    return clear;
  }
};
// Decides, one eligible picker frame at a time, when the solo default may be
// injected. A pad that is still connecting only delays it. Real input ends it.
struct SoloSeed {
  enum Step { Wait, Stop, Inject };
  struct Pad {
    bool known=false,ready=false;
    uint32_t buttons=0,slot=0;
  };
  static constexpr uint32_t kDirections=0xA000A;
  // A second pad lasting this many eligible frames is a player, not a leftover.
  static constexpr unsigned kOverlapFrames=60;
  bool armed=false,waited=false;
  unsigned overlap=0;
  void Arm(bool solo){*this={};armed=solo;}
  Step Next(bool defaults,const Pad (&pads)[4]){
    const Step step=Decide(defaults,pads);
    if(step!=Wait)armed=false;
    waited=true;
    return step;
  }
 private:
  Step Decide(bool defaults,const Pad (&pads)[4]){
    // A native commit rewrites the defaults, including a neutral one.
    if(!defaults)return Stop;
    bool known=true,others=false;
    for(unsigned i=0;i<4;i++){
      const auto& p=pads[i];
      if(p.slot || (p.ready && (p.buttons&kDirections)))return Stop;
      known=known && p.known;
      others=others || (i && p.ready);
    }
    if(!known || !pads[0].ready)return Wait;
    if(others)return ++overlap<kOverlapFrames ? Wait : Stop;
    // Do not add a late move to a frame that may also carry accept.
    if(waited && pads[0].buttons)return Wait;
    return Inject;
  }
};
static_assert(ufc3_belt_choice::kSettings == kSettings);
struct Bout {
  EventPads pads{};
  SoloSeed seed{};
  bool live = false, entered = false;
  int vi = -1, hands = 0;
  Pick pick;
  int belt = ufc3_belt_choice::kAuto;  // the card's own belt choice for this bout
  uint32_t ref = 0, appliedRef = 0;
  uint8_t old[14]{}, applied[14]{};
};
inline Bout bout;
inline thread_local uint32_t weightRow=0, weightScene=0;
inline thread_local bool seenWeight=false;
inline void ResetWeight(){weightRow=weightScene=0;seenWeight=false;}
// Stage can be repeated without a native rewrite. Restore only the
// independent fields still owned by the last Event application.
inline void RestoreApplied(uint8_t* b, bool nativeRefWritten=false) {
  if(!bout.live) return;
  if(!std::memcmp(b+kBlock,bout.applied,14)) std::memcpy(b+kBlock,bout.old,14);
  if(!nativeRefWritten && L32(b,kRef)==bout.appliedRef) S32(b,kRef,bout.ref);
}
inline void ApplyPreset(uint8_t* b, bool title) {
  auto r=b+kBlock;
  const Pick p=bout.pick;
  std::memcpy(bout.old,r,14);
  bout.ref=L32(b,kRef);
  if(Pride(p.arena)) {
    auto preset=b+ufc3_titles::kPresetTable+14*(title ? 5 : 4);
    if(preset[2]==1) {
      std::memcpy(r,preset,14);
      r[3]=bout.old[3];
      r[7]=bout.old[7];
      S32(b,kRef,ufc3_event_ref::Resolve(b,bout.ref));
    }
  }
  r[4]=p.rules==1 ? 3 : p.rules==2 ? 1 : bout.old[4];
  bout.appliedRef=L32(b,kRef);
  std::memcpy(bout.applied,r,14);
}
inline void Release(uint8_t* b, const char* why, bool restaging=false) {
  if (!bout.live) return;
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
  if (!restaging) gp_open::onEvent(b,0,{},0,0);
#endif
  ResetWeight();
  if (on_defense) on_defense(b, false);
  RestoreApplied(b,restaging);
  ufc3_rules::PopFightRules(b, why);
  ufc3_bk::HandsRef() = bout.hands;
  if (v::g_active == bout.vi) v::g_active = -1;
  v::g_event_active = false;
  v::g_event_opening_venue = 0;
  // Online_ticker stays resident between the fight and EVE_TOP. No subsequent
  // stage load is guaranteed to restore the tip logo. Preserve a newer venue
  // and do not unload the same logo between the two native setup passes.
  if (!restaging && bout.vi >= 0 && v::g_active < 0) v::SyncTipBar(b);
  bout = {};
  REXLOG_INFO("[event] release {} preset {}", why, REXCVAR_GET(ufc3_rules));
}
// sub_8234CEB0 rebuilds the bout twice (card launch, then match start).
// Its last SetStage is after corner IDs, rules, title words and referee have been copied.
inline void MenuLogo(uint8_t* b, int promo=0) {
  if(v::g_event_menu_logo==promo)return;
  v::g_event_menu_logo=promo;
  v::SyncTipBar(b);
}
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
// Mirror sub_82232690's sub_8234B938 -> sub_8234B540 lookup. Storage
// order is NOT playback order. Never mutate the booking or advance its cursor.
// Reuse the saved card reader. The presentation alphabet is the same
// uppercase face as the participants. Never write the folded text to guest RAM.
inline gp_open::EventTitle OpeningTitle(std::u16string name) {
  const auto pick=Parse(name);
  if(pick.arena || pick.rules)name.resize(name.size()-7);
  std::string t;
  bool letter=false;
  for(unsigned ch:name){
    if(ch>=0xff01 && ch<=0xff5e)ch-=0xfee0;
    if(ch>='a' && ch<='z')ch-=32;
    if(ch>=0xc0 && ch<=0xff)
      ch="AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTSaaaaaaaceeeeiiiidnoooooxouuuuyty"[ch-0xc0];
    if(ch=='x')ch=' ';
    if(ch>='a' && ch<='z')ch-=32;
    if(ch>=0x300 && ch<=0x36f)continue;
    if(ch==0x2019 || ch==0x2018)ch=39;
    if((ch>=0x2010 && ch<=0x2015) || ch=='/' || ch==':')ch='-';
    if((ch>='A' && ch<='Z') || (ch>='0' && ch<='9'))letter=true;
    else if(ch!='-' && ch!=39){
      if(t.empty() || t.back()==' ')continue;
      ch=' ';
    }
    t+=char(ch);
  }
  if(!t.empty() && t.back()==' ')t.pop_back();
  if(!letter || t=="EVENT NAME" || t=="NEW EVENT")t="OPENING CEREMONY";
  // Two native labels. Prefer a word boundary nearest the midpoint.
  gp_open::EventTitle out{};
  auto pack=[&](unsigned row,size_t start,size_t n){
    auto& words=out.line[row];
    words[3]=uint32_t(n)<<24;
    for(size_t i=0;i<n;i++)words[i/4]|=uint32_t(t[start+i])<<(8*(i%4));
  };
  if(t.size()<=15)pack(0,0,t.size());
  else{
    const int n=int(t.size());
    int mid=n/2,best=99;
    for(int i=n-16;i<=15;i++){
      if(i<1 || t[i]!=' ')continue;
      int diff=std::abs(2*i+1-n);
      if(diff<best){best=diff;mid=i;}
    }
    pack(0,0,mid);
    if(t[mid]==' ')++mid;
    pack(1,mid,n-mid);
  }
  return out;
}
inline gp_open::Field OpeningCard(uint8_t* b,uint32_t card,int arena,uint32_t blue,uint32_t red,bool warm=false) {
  const bool opens=arena==20 || arena==56 || (arena==90 && ufc3_tour_arena::OpeningVenue(Index(arena)));
  if (!card || !opens || (b[kSettings+0x32964]!=0 && !(warm && b[kSettings+0x32964]==0xff)) ||
      b[kBlock+2]!=1 || (!warm && L32(b,kSettings+0x32914)!=20) ||
      !ufc3_quick::Readable(b,card,568)) return {};
  const unsigned n=(L16(b,card+156)>>4)&15;
  if (n<1 || n>8) return {};
  const uint32_t table=0x820119A0+32*(n-1);
  if (!ufc3_quick::Readable(b,table,4*n)) return {};
  gp_open::Field f{};
  f.count=n*2;
  f.title=OpeningTitle(Name(b,card));
  unsigned used=0;
  for (unsigned i=0;i<n;++i) {
    const unsigned slot=b[card+496+8*n+i];
    if (slot>=8) return {};
    unsigned row=0;
    while (row<n && L32(b,table+4*row)!=slot) ++row;
    if (row==n || (used&(1u<<row))) return {};
    used|=1u<<row;
    const uint32_t pair=card+60+12*row;
    f.id[2*i]=L32(b,pair+4); // PRIDE displays blue first
    f.id[2*i+1]=L32(b,pair);
  }
  if (!gp_open::valid(f,f.id[0],f.id[1],true)) return {};
  if (!warm && (f.id[0]!=blue/100 || f.id[1]!=red/100)) return {};
  return f;
}
#endif
inline void Stage(PPCContext& ctx, uint8_t* b) {
  if (!REXCVAR_GET(ufc3_event_options)) return;
  if (v::GameMode(b) != 11) {
    Release(b, "leaving Event");
    return;
  }
  if (uint32_t(ctx.lr) != 0x8234D3E4 || ctx.r3.u32 != kSettings || ctx.r6.u32 != 16) return;
  MenuLogo(b);
  uint32_t card = Card(b);
  // sub_8234CEB0 rewrites kRef (+41424) when r30 points to a card.
  // A newly authored native ref can equal the preceding Event override.
  const bool leavingCustomLogo = bout.live && bout.vi >= 0 && v::g_active == bout.vi && card && ctx.r30.u32;
  Release(b, "next setup", card && ctx.r30.u32);
  if (!card) return;
  auto p = Parse(Name(b, card));
  int vi = Index(p.arena);
  if (p.arena >= 50 && (vi < 0 || !Supported(v::Venues()[vi]))) {
    REXLOG_WARN("[event] venue {} unavailable, using card arena", p.arena);
    vi = -1;
    p.arena = 0;
  }
  bool pr = Pride(p.arena);
  int stage = vi >= 0 ? v::Venues()[vi].base : pr ? 20 : ctx.r4.s32;
  v::g_active = vi;
  v::g_career_active = false;
  v::g_event_active = vi >= 0;
  v::g_event_opening_venue = p.arena;
  if (leavingCustomLogo && vi < 0) v::SyncTipBar(b);
  ctx.r4.s64 = stage;
  bout.vi = vi;
  bout.pick = p;
  bout.belt = ufc3_belt_choice::Playing(b, card, ctx);  // provisional, set again for every bout
  bout.hands = ufc3_bk::Hands();
  bout.live = true;
  auto r = b + kBlock;
  ApplyPreset(b,L32(b,kSettings+0x32978)==2 || L32(b,kSettings+0x3297c)==2);
  auto set = ufc3_rules::StockFightRules({{"ufc3_rules", p.rules == 1   ? "pride"
                                                         : p.rules == 2 ? "valetudo"
                                                         : p.rules == 3 ? "game"
                                                                        : "ufc"},
                                          {"ufc3_rule_rounds", p.rules == 1 ? "3" : "-1"}});
  if (p.rules == 2) {
    set = ufc3_rules::StockFightRules({{"ufc3_rules", "valetudo"},
                                       {"ufc3_rule_round_format", "custom"},
                                       {"ufc3_rule_rounds", "1"},
                                       {"ufc3_rule_round_minutes", "30"},
                                       {"ufc3_rule_first_round_minutes", "30"}});
  }
  ufc3_bk::HandsRef() = p.rules == 2 ? ufc3_bk::kBare : ufc3_bk::kGloves;
  ufc3_rules::PushFightRules(set, "Event card");
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
  // Opportunistic warmup only. The per-fight hook must confirm all rows,
  // the opener, its kits and actual venue before this can ever be shown.
  if(stage==20){
    const auto f=OpeningCard(b,card,p.arena,0,0,true);
    if(f.count)gp_open::onEvent(b,card,f,100*f.id[0],100*f.id[1],true);
  }
#endif
  REXLOG_INFO(
      "[event] setup card {:08X} '{}' {} stage {} venue {} byte {} class {} rounds {} red {} blue {} ref {} hands {}",
      card, Tag(p), Rule(p.rules), stage, p.arena, r[2], r[3], r[4], L32(b, kSettings) / 100,
      L32(b, kSettings + 20712) / 100, L32(b, kRef) / 100, ufc3_bk::Hands());
}
// The Event player loads a fresh preset and ref in sub_82232690 for EACH
// fight, after the opening HUD load. Keep its specific class, energy, corners
// and title designation. This is not the separate simulation setup.
inline void PerBout(uint8_t* b) {
  if (!bout.live || v::GameMode(b) != 11) return;
  // sub_82232690 calls sub_82ED18B0 even for a spectator. Its red=0,
  // blue=1 is a placeholder. Solo Event keeps pad 0 on red and makes blue CPU,
  // until sub_82D3AFF8 commits the real pad choices, including both humans.
  const auto redPad=L32(b,kSettings+4),bluePad=L32(b,kSettings+20716);
  const bool solo=bout.pads.Consume(redPad,bluePad);
  bout.seed.Arm(solo);
  if(solo) S32(b,kSettings+20716,0xffffffffu);
  REXLOG_INFO("[event-pad] pre-picker {}/{} solo {}",int32_t(redPad),int32_t(bluePad),solo);
  bout.entered = true;
  const auto p = bout.pick;
  auto r = b + kBlock;
  // sub_82232690 has just written kRef on both paths before 0x82232AA4.
  RestoreApplied(b,true);
  const bool title = L16(b, kBlock) == 2;
  ApplyPreset(b,title);
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
  const auto card=Card(b), blue=L32(b,kSettings+20712), red=L32(b,kSettings);
  const auto field=OpeningCard(b,card,p.arena,blue,red);
  gp_open::onEvent(b,field.count ? card : 0,field,blue,red);
#endif
  REXLOG_INFO("[event] playing {} presentation {} venue {} class {} title {} rounds {} corners {}/{} ref {}",
              Rule(p.rules), r[2], p.arena, r[3], title, r[4], L32(b, kSettings) / 100, L32(b, kSettings + 20712) / 100,
              L32(b, kRef) / 100);
  v::SyncTaleTitle(b);
  if (on_defense) on_defense(b, title);
}
inline void (*previous)(uint8_t*, uint32_t, uint32_t) = nullptr;
inline void CardRows(PPCContext&,uint8_t*,uint32_t);
inline void ShowRule(PPCContext& ctx,uint8_t* base,uint32_t script,int rules){
      using ufc3_tscreen::Call;
      auto key=ufc3_tscreen::GuestA(base,"INFO_STR");
      auto lid=Call(sub_82921838,ctx,base,script,key);
      auto list=lid<128 ? Call(sub_829218C0,ctx,base,script,lid) : 0;
      if(list && L32(base,list+80)==3){
        auto item=Call(sub_82969588,ctx,base,list,1);
        auto board=Call(sub_82921780,ctx,base,script,0);
        auto ctl=board ? Call(sub_82921030,ctx,base,board,1) : 0;
        if(item && ctl && L32(base,item+32)==1) {
          ufc3_tour_arena::SetItemText(ctx,base,item,fmt::format("VENUE   /   {} RULES",Rule(rules)));
          Call(sub_82920780,ctx,base,ctl);
        }
      }
}
inline int lastHover=-1;
inline unsigned picker=0;
// EVE_SETTING shows four actions, STAGE_SELECT seven venues. Native scroll
// origin (+44, sub_829242A0) is independent of cursor, especially going back up.
inline std::string SettingsCaption(unsigned pos,unsigned first,unsigned total){
  if(total!=6 || pos>=total || first>total-4 || pos<first || pos>=first+4)return {};
  const char* direction=first==0?"DOWN":first+4==total?"UP":"UP / DOWN";
  return fmt::format("EVENT SETTINGS     {}/{}     SCROLL {}",pos+1,total,direction);
}
inline std::string VenueCaption(unsigned pos,unsigned count){
  return count>7 && pos<count ? fmt::format("VENUE   {}/{}",pos+1,count) : "VENUE";
}
inline int shownVenue=-1;
inline void ScrollHints(PPCContext& ctx,uint8_t* b,uint32_t script,uint32_t popup){
  using ufc3_tscreen::Call;
  if(popup && L32(b,popup+100)){
    ufc3_tscreen::SetEventCaption(0);
    if(picker<2 || picker>4)return;
    auto ctl=Call(sub_82921030,ctx,b,popup,0);
    if(!ctl || L32(b,ctl+28)!=kVenueCapacity)return;
    auto pos=L32(b,ctl+20);
    if(pos>=kVenueCapacity || int(pos)==shownVenue)return;
    auto id=Call(sub_82921838,ctx,b,script,ufc3_tscreen::GuestA(b,"STAGE_TITLE"));
    auto list=id<128 ? Call(sub_829218C0,ctx,b,script,id) : 0u;
    auto item=list && L32(b,list+80)==1 ? Call(sub_82969588,ctx,b,list,0) : 0u;
    auto title=Call(sub_82921030,ctx,b,popup,1);
    if(item && title && L32(b,item+32)==1 && L32(b,item+36)){
      ufc3_tour_arena::SetItemText(ctx,b,item,VenueCaption(pos,kVenueCapacity));
      Call(sub_82920780,ctx,b,title);
      shownVenue=int(pos);
    }
    return;
  }
  auto board=Call(sub_82921780,ctx,b,script,0);
  auto ctl=board && L32(b,board+100) ? Call(sub_82921030,ctx,b,board,0) : 0u;
  if(!ctl){ufc3_tscreen::SetEventCaption(0);return;}
  // Preserve the old scroll hint with a four-row mod pack.
  auto marker=Call(sub_82921838,ctx,b,script,ufc3_tscreen::GuestA(b,"ALL_EVENT_ROWS"));
  if(marker<128 && Call(sub_829218C0,ctx,b,script,marker)){
    ufc3_tscreen::SetEventCaption(0);return;
  }
  auto text=SettingsCaption(L32(b,ctl+20),L32(b,ctl+44),L32(b,ctl+28));
  ufc3_tscreen::SetEventCaption(text.empty()?0:ufc3_tscreen::GuestW(b,text));
}
inline bool Populate(PPCContext& ctx,uint8_t* b,uint32_t script,unsigned mode){
  using ufc3_tscreen::Call;
  auto list=[&](const char* name){
    auto id=Call(sub_82921838,ctx,b,script,ufc3_tscreen::GuestA(b,name));
    return id<128 ? Call(sub_829218C0,ctx,b,script,id) : 0u;
  };
  auto board=Call(sub_82921780,ctx,b,script,2);
  if(!board)return false;
  auto ctl=Call(sub_82921030,ctx,b,board,0),title=Call(sub_82921030,ctx,b,board,1);
  auto target=list("EVENT_OPTIONS"),header=list("STAGE_TITLE");
  auto source=list(mode==1?"PROMOS":mode==5?"CARD_RULES":"STAGE_SELECT");
  if(!ctl||!title||!target||!source||!header||L32(b,target+80)!=kVenueCapacity||L32(b,header+80)!=1)return false;
  int p=Promotion(row);
  bool venues=mode!=1 && mode!=5;
  int count=mode==1?3:mode==5?5:VenueCount(p);
  if(L32(b,source+80)<(venues?std::size(arenas):size_t(count)))return false;
  int cursor=mode==1?p:mode==5?(manualRules?selection.rules+1:0):LocalRow(row);
  auto cell=[&](unsigned l,int i){
    auto item=Call(sub_82969588,ctx,b,l,i);
    return item && L32(b,item+32)==1 ? L32(b,item+36) : 0u;
  };
  auto put=[&](uint32_t c,uint32_t ptr){
    if(!c||!ptr)return false;
    Call(sub_82969448,ctx,b,c,ptr);S32(b,c+4,ptr);S32(b,c+112,1);return true;
  };
  for(int i=0;i<kVenueCapacity;i++){
    int sourceRow=venues ? GlobalRow(i) : i;
    auto origin=i<count?cell(source,sourceRow):0;
    auto text=ufc3_tscreen::GuestW(b," ");
    if(origin){
      auto raw=L32(b,origin+4);
      auto key=raw?ufc3_menus::GuestStr(b,raw):std::string{};
      if(mode!=1 && mode!=5 && sourceRow<7) {
        text=L16(b,origin+24)?origin+24:ufc3_tscreen::GuestW(b,ufc3_tour_arena::kStockUfc[sourceRow].name);
      }else text=ufc3_tscreen::GuestW(b,key);

    }
    if(!put(cell(target,i),text))return false;
  }
  if(!put(cell(header,0),ufc3_tscreen::GuestW(b,mode==1?"PRESENTATION":mode==5?"FIGHT RULES":VenueCaption(cursor,count))))return false;
  shownVenue=-1;
  picker=mode;
  S32(b,ctl+28,count);
  Call(sub_82926D10,ctx,b,ctl,cursor>=0&&cursor<count?cursor:0,1);
  Call(sub_82920780,ctx,b,ctl);Call(sub_82920780,ctx,b,title);
  REXLOG_INFO("[event] picker {} size {} cursor {}",mode,count,cursor);
  return true;
}
inline void Preview(PPCContext& ctx,uint8_t* base,uint32_t script,uint32_t index){
      using ufc3_tscreen::Call;
      // The active board is the popup. Target the backing Event Settings board
      // directly, refreshing both bound rows as in guest sub_829F5E28.
      auto board=Call(sub_82921780,ctx,base,script,0);
      if(board && index<std::size(arenas)) {
        int arena=arenas[index];
        ShowRule(ctx,base,script,manualRules || int(index)==row ? selection.rules : Brazil(arena)?2:Pride(arena)?1:0);
        for(int id : {4,2}) {
          auto ctl=Call(sub_82921030,ctx,base,board,id);
          if(!ctl) continue;
          Call(sub_82926D10,ctx,base,ctl,index,0);
          Call(sub_82920780,ctx,base,ctl);
        }
        lastHover=int(index);
        REXLOG_INFO("[event] preview {}",index);
      }
}
// At either end of a scrolling page the same visible item stays selected.
// Its absolute index still changes even though the sel action does not run.
inline void TrackVenue(PPCContext& ctx,uint8_t* b,uint32_t sc){
  using ufc3_tscreen::Call;
  auto script=L32(b,sc+224);
  if(!script || !ufc3_quick::Readable(b,script,40) || !L32(b,script+8) || !L32(b,script+28)) return;
  auto popup=Call(sub_82921780,ctx,b,script,2);
  ScrollHints(ctx,b,script,popup);
  if(picker<2||picker>4)return;
  if(!popup || !L32(b,popup+100)){
    // Do not flash the previous venue during the accept animation.
    if(lastHover<0)return;
    auto main=Call(sub_82921780,ctx,b,script,0);
    if(!main || !L32(b,main+100))return;
    if(row>=0 && row!=lastHover) Preview(ctx,b,script,row);
    lastHover=-1;
    return;
  }
  auto cursor=Call(sub_82921030,ctx,b,popup,0);
  if(!cursor)return;
  auto index=unsigned(GlobalRow(L32(b,cursor+20)));
  if(index<std::size(arenas) && int(index)!=lastHover) Preview(ctx,b,script,index);
}
inline void Pad(uint8_t* b, uint32_t user, uint32_t state) {
  if (previous) previous(b, user, state);
  if (user) return;
  if (!REXCVAR_GET(ufc3_event_options)) {
    MenuLogo(b);if (bout.live) Release(b, "disabled");
    ResetWeight();
    LeaveEditor(b); pendingCard=0;
    return;
  }
  static uint16_t held = 0;
  uint16_t buttons = L16(b, state + 4), press = buttons & ~held;
  held = buttons;
  if (v::GameMode(b) != 11) {
    MenuLogo(b);Release(b, "mode exit");
    ResetWeight();
    LeaveEditor(b); pendingCard=0;
    return;
  }
  if (bout.live && on_tick) on_tick(b);
  auto flow = L32(b, ufc3_quick::kFlowPtr);
  uint32_t sc = flow ? L32(b, flow + 16) : 0;
  // The scene constructor runs before the flow publishes its new pointer.
  // Retire the binding on departure, never in that initial transition.
  if (sc < 0x10000) {if(seenWeight) ResetWeight();MenuLogo(b);LeaveEditor(b,true);picker=0;lastHover=-1;return;}
  auto vt = L32(b, sc);
  if(vt==kMs && sc==weightScene){seenWeight=true;if(ufc3_bk::g_pad_ctx)ufc3_event_classes::Frame(*ufc3_bk::g_pad_ctx,b);}
  else if(seenWeight) ResetWeight();
  if (vt == kSet || vt == kTop || (bout.entered && (vt == kFcs || vt == kList)) || vt == kMs) Release(b, "card menu");
  // Run after the new scene has installed its native lists and on subsequent
  // native updates (e.g. Fill Fight Card). Guest text is pooled.
  static uint32_t shown=0,frames=0;
  if (vt!=kSet) {
    if (editor || preview.card) LeaveEditor(b);
    if (vt==kFcs) FinishPending(b);
    else pendingCard=0;
  }
  if(vt!=kFcs) shown=0;
  else if(ufc3_bk::g_pad_ctx) {
    if(shown!=sc){ shown=sc; frames=0; }
    if(++frames==5 || (frames>5 && (frames%12)==0)) CardRows(*ufc3_bk::g_pad_ctx,b,sc);
  }
  if (vt == kSet) {
    if(editor!=sc){lastHover=-1;picker=0;}
    Edit(b, sc, press);
    MenuLogo(b,Promotion(row));
    if(ufc3_bk::g_pad_ctx)TrackVenue(*ufc3_bk::g_pad_ctx,b,sc);

  } else {
    if(!bout.live && (vt==kFcs || vt==kMs)){
      auto addr=Card(b);
      auto id=addr?Parse(Name(b,addr)).arena:0;
      MenuLogo(b,Brazil(id)?2:Pride(id)?1:0);
    } else MenuLogo(b);
  }
}
inline const bool install = (previous = ufc3_bk::g_on_pad, ufc3_bk::g_on_pad = &Pad, v::g_event_setup = &Stage, true);
}  // namespace ufc3_event

REX_EXTERN(__imp__sub_829F63F8);
extern "C" REX_FUNC(sub_829F63F8) {
  auto scene = ctx.r3.u32;
  if (REXCVAR_GET(ufc3_event_options) && ufc3_venues::GameMode(base)==11) ufc3_event::Edit(base,scene,0);
  // The stock stage lookup has only seven entries. Never index it with our extended rows.
  const bool custom = scene && scene == ufc3_event::editor && ufc3_event::row >= 7;
  if (custom) ufc3_event::S32(base,scene+392,0);
  __imp__sub_829F63F8(ctx, base);
  if (custom) ufc3_event::S32(base,scene+392,ufc3_event::row);
  if (REXCVAR_GET(ufc3_event_options) && ufc3_event::editor == scene && ufc3_venues::GameMode(base) == 11) {
    using namespace ufc3_event;
    preview.card=0;
    const auto obj=L32(base,kEventPtr);
    pendingCard=editCard ? editCard : (obj ? obj+8 : 0);
    FinishPending(base);
  }
}

REX_EXTERN(__imp__sub_829F93E8);
extern "C" REX_FUNC(sub_829F93E8) {
  if (uint32_t(ctx.lr) == 0x82232AA4 && ctx.r3.u32 == ufc3_event::kRef && REXCVAR_GET(ufc3_event_options)) {
    // Before PerBout: its on_defense call reads the belt.
    if (ufc3_event::bout.live)
      ufc3_event::bout.belt = ufc3_belt_choice::Playing(base, ufc3_event::Card(base), ctx);
    ufc3_event::PerBout(base);
  }
  if (ufc3_event::bout.live && (ctx.r3.u32==ufc3_event::kSettings || ctx.r3.u32==ufc3_event::kSettings+20712)) {
    const unsigned side=ctx.r3.u32==ufc3_event::kSettings?0:1;
    ufc3_event::bout.pads.Owner(side,uint32_t(ctx.lr),ctx.r4.u32);
    REXLOG_INFO("[event-pad] side {} pad {} lr {:08X}",side,ctx.r4.s32,uint32_t(ctx.lr));
  }
  __imp__sub_829F93E8(ctx, base);
}

#include "event_ref.h"
#include "event_classes.h"

REX_EXTERN(sub_82920780);
namespace ufc3_event {
inline void CardRows(PPCContext& ctx, uint8_t* b, uint32_t sc) {
  using ufc3_tscreen::Call;
  auto script=L32(b,sc+224), card=Card(b);
  if(!script || !card || !ufc3_quick::Readable(b,script,40) || !L32(b,script+8)) return;
  auto name=Name(b,card);
  auto pick=Parse(name);
  if(!pick.arena && !pick.rules) return;
  auto board=Call(sub_82921780,ctx,b,script,1);
  auto ctl=board ? Call(sub_82921030,ctx,b,board,0) : 0;
  if(!ctl) return;
  auto list=[&](const char* key){
    auto id=Call(sub_82921838,ctx,b,script,ufc3_tscreen::GuestA(b,key));
    return id<128 ? Call(sub_829218C0,ctx,b,script,id) : 0u;
  };
  auto header=list("DATA_INFO_STR_2"), rows=list("INFO_STR");
  if(!header || !rows || L32(b,header+80)!=3 || L32(b,rows+80)>9) return;
  bool dirty=false;
  auto put=[&](uint32_t data,unsigned i,unsigned column,uint32_t text){
    auto item=Call(sub_82969588,ctx,b,data,i);
    if(!text || !item || L32(b,item+32)<=column || !L32(b,item+36)) return;
    auto cell=L32(b,item+36)+column*ufc3_tscreen::kCellBytes;
    if(L32(b,cell+4)==text) return;
    Call(sub_82969448,ctx,b,cell,text);
    S32(b,cell+4,text);
    S32(b,cell+112,1); // Invalidate the native static label as well as cursor rows.
    dirty=true;
  };
  // Keep the compatibility suffix in the saved card only. Use the
  // original UTF-16 code units, including non-ASCII event names.
  const auto suffix = Tag(pick);
  if(!suffix.empty() && name.size() > suffix.size()){
    name.resize(name.size()-suffix.size());
    static uint32_t labels[2]{};
    static unsigned current=0;
    static std::u16string shown;
    if(shown!=name){
      unsigned next=current^1u;
      if(!labels[next]) labels[next]=REX_KERNEL_MEMORY()->SystemHeapAlloc(80);
      if(labels[next]){
        for(size_t i=0;i<=name.size();++i) S16(b,labels[next]+2*i,name[i]);
        current=next;
        shown=name;
      }
    }
    if(shown==name) put(header,0,0,labels[current]);
  }
  auto vi=Index(pick.arena);
  if(vi>=0 || pick.arena==20){
    std::string venue=vi<0 ? "SAITAMA" : v::Venues()[vi].name;
    // The guest static text buffer is 32 UTF-16 units including its NUL.
    auto line=fmt::format("{} / {}",venue,Rule(pick.rules));
    if(line.size()<=25) line+=" RULES";
    if(line.size()>31) line=fmt::format("{} / {}",venue.substr(0,19),Rule(pick.rules));
    put(header,1,0,ufc3_tscreen::GuestW(b,line));
  }
  if(Pride(pick.arena)){
    auto ref=ufc3_tscreen::GuestW(b,fmt::format("REF: {}",ufc3_event_ref::Caption(b)));
    for(unsigned i=0;i<L32(b,rows+80);++i) put(rows,i,2,ref);
  }
  if(dirty) {
    Call(sub_82920780,ctx,b,ctl);
    REXLOG_INFO("[event] summary {} rows {}",Tag(pick),L32(b,rows+80));
  }
}
}

REX_EXTERN(__imp__sub_829F6090);
extern "C" REX_FUNC(sub_829F6090) {
  using namespace ufc3_event;
  using ufc3_tscreen::Call;
  auto owner=ctx.r3.u32;
  if(editor && owner && ctx.r7.u32 && L32(base,owner+396)==editor &&
     REXCVAR_GET(ufc3_event_options) && v::GameMode(base)==11) {
    const auto action=ufc3_menus::GuestStr(base,ctx.r7.u32);
    const auto index=L32(base,owner+400)&65535u;
    auto script=L32(base,editor+224);
    if (action=="KeybordStart") {
      if (!editCard) editCard=Card(base);
      // The keyboard uses scene+256 as both seed and result. Keep the
      // reserved suffix out of editable text, even when appending a word.
      auto name=Name(base,editor+256);
      auto suffix=Tag(Parse(name));
      if (!suffix.empty()) S16(base,editor+256+2*(name.size()-suffix.size()),0);
    }
    if (action=="KeybordIsEnd" && !L32(base,editor+384) && editCard && Card(base)==editCard) {
      if (!preview.card || std::memcmp(base+editCard,preview.after,sizeof preview.after))
        std::memcpy(preview.before,base+editCard,sizeof preview.before);
      __imp__sub_829F6090(ctx,base);
      preview.card=editCard;
      std::memcpy(preview.after,base+editCard,sizeof preview.after);
      return;
    }
    if(action=="PreviewVenue"){
      if(auto actual=GlobalRow(index);picker>=2 && picker<=4 && actual>=0) Preview(ctx,base,script,actual);
      ctx.r3.u64=1;
      return;
    }
    if(action.size()==9 && action.substr(0,8)=="EventRow"){
      auto board=Call(sub_82921780,ctx,base,script,0);
      auto ctl=board?Call(sub_82921030,ctx,base,board,0):0u;
      unsigned pos=ctl?L32(base,ctl+20):index;
      unsigned target=pos==2 ? 2+Promotion(row) : pos>2 ? pos+2 : pos;
      bool match=pos<6 && action[8]=='0'+target;
      if(match && target>=1 && target<=5)match=Populate(ctx,base,script,target);
      ctx.r3.u64=match;
      return;
    }
    if(action=="ChooseArena" && picker>=1 && picker<=4){
      Edit(base,editor,0);
      int next=picker==1 ? (index>2?-1:int(index)==Promotion(row)?row:index==2?28:StartRow(index)) : GlobalRow(index);
      if(next>=0 && next<int(std::size(arenas))){
        if(Promotion(next)!=Promotion(row)) manualRules=false;
        if(!manualRules) selection.rules=Promotion(next);
        row=next; selection.arena=arenas[row];changed=true;
        S32(base,editor+392,row);
        Preview(ctx,base,script,row);
        REXLOG_INFO("[event] accepted {} row {} rules {}",action,row,Rule(selection.rules));
      }
      ctx.r3.u64=1;return;
    }
    if(action=="ChooseArena" && picker==5) {
      Edit(base,editor,0);
      if(index<=4 && row>=0 && row<int(std::size(arenas))) {
        int id=arenas[row];manualRules=index!=0;
        selection={index ? int(index)-1 : Brazil(id)?2:Pride(id)?1:0,id};
        changed=true;ShowRule(ctx,base,script,selection.rules);
        REXLOG_INFO("[event] selected {} rules venue {}",Rule(selection.rules),id);
      }
      ctx.r3.u64=1;
      return;
    }
    if(action=="UpdataInfo"){
      Edit(base,editor,0);
      ShowRule(ctx,base,script,selection.rules);
    }
  }
  __imp__sub_829F6090(ctx,base);
}

// Native Pause Select Corner paints and seeds the left slot as blue for
// presentations 1/2. Its shared screen enter can still bind it to red via
// the UFC Event flow. Keep the icon positions, fix only the stale aliases.
namespace ufc3_event {
inline void BindPauseSides(uint8_t* b, uint32_t child) {
  if (!child || (b[kBlock+2]!=1 && b[kBlock+2]!=2)) return;
  if (L32(b,child+220)!=child+212 || L32(b,child+224)!=child+216) return;
  S32(b,child+220,child+216);
  S32(b,child+224,child+212);
  REXLOG_INFO("[event-pad] pause blue-first aliases repaired");
}
}
REX_EXTERN(__imp__sub_829B5590);
extern "C" REX_FUNC(sub_829B5590) {
  const uint32_t child=ctx.r3.u32;
  __imp__sub_829B5590(ctx,base);
  if (REXCVAR_GET(ufc3_event_options) && ufc3_venues::GameMode(base)==11)
    ufc3_event::BindPauseSides(base,child);
}

// The UFC card player owns a second corner picker. Its commit clears both
// pads and then reapplies only the non-neutral slots. Seed the first active
// frame with a settled pad 0 via the native left action so the icon and the
// slot move together.
// Never force a choice on commit: centre is an intentional spectator.
REX_EXTERN(__imp__sub_82D3A800);
extern "C" REX_FUNC(sub_82D3A800) {
  using namespace ufc3_event;
  const uint32_t view=ctx.r3.u32;
  uint32_t injected=0;
  if (bout.live && bout.entered && bout.seed.armed && v::GameMode(base)==11 &&
      view && ufc3_quick::Readable(base,view,648) && L32(base,view+568)==2 && L32(base,view+596)==0) {
    const bool defaults=L32(base,kSettings+4)==0 && L32(base,kSettings+20716)==0xffffffffu;
    SoloSeed::Pad pads[4]{};
    uint32_t pad=0;
    for(unsigned i=0;i<4 && defaults;i++){
      PPCContext local=ctx;
      local.r3.u64=i;
      sub_8279F778(local,base);
      const uint32_t p=local.r3.u32;
      pads[i].slot=L32(base,view+608+i*12);
      pads[i].known=p && ufc3_quick::Readable(base,p,224);
      if(pads[i].known){
        pads[i].ready=L32(base,p)!=0;
        pads[i].buttons=L32(base,p+220);
      }
      if(!i)pad=p;
    }
    const auto step=bout.seed.Next(defaults,pads);
    if(step==SoloSeed::Inject){injected=pad+220;S32(base,injected,L32(base,injected)|8);}
    if(step!=SoloSeed::Wait) REXLOG_INFO("[event-pad] solo picker seed {}",step==SoloSeed::Inject);
  }
  __imp__sub_82D3A800(ctx,base);
  if(injected){
    S32(base,injected,L32(base,injected)&~8u);
    REXLOG_INFO("[event-pad] solo picker initial slot {}",int32_t(L32(base,view+608)));
  }
}
