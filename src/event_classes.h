#pragma once
REX_EXTERN(__imp__sub_82EF6038);
REX_EXTERN(sub_82920780);
// Implemented separately. row = storage row 0..7, promo -1 = follow the venue.
namespace ufc3_belt_choice {
void Set(uint8_t* b,uint32_t card,int row,int promo);
int Get(uint8_t* b,uint32_t card,int row);
}
// Only EVE_MS changes. Never pass the additional selector index to native code.
// The bout still carries a legal heavyweight class in bits 6..8 for both
// 82232690 (play) and 82232B58 (simulation). Bit 15 records the UI selection.
namespace ufc3_event_classes {
using ufc3_event::L32;
using ufc3_event::S32;
using ufc3_event::weightRow;
constexpr uint16_t kOpen=0x8000;
inline thread_local uint32_t count=0,script=0,titleRow=0,last=~0u,paint=0,age=0;
// Belt of the bout being edited, -1 = follow the venue. Stored only by the native accept.
inline thread_local int belt=-1,painted=-1,previousKind=-1,previousClass=-1;
inline thread_local uint32_t titleCell[2]{},stockRaw[2]{};
inline thread_local uint8_t stockText[2][64]{};
inline std::string titleName[2];
inline bool Bound(uint8_t* b,uint32_t row) {
  if(!row || row!=weightRow) return false;
  auto flow=L32(b,ufc3_quick::kFlowPtr);
  return flow && L32(b,flow+16)==ufc3_event::weightScene &&
         L32(b,ufc3_event::weightScene)==ufc3_event::kMs && L32(b,row+28)==count && ufc3_venues::GameMode(b)==11;
}
inline bool Open(uint8_t* b) {return Bound(b,weightRow)&&L32(b,weightRow+20)==count-1;}
constexpr uint32_t Native(uint32_t i,uint32_t n) {return i==n-1 ? 6 : n==8 ? i : i==3 ? 6 : i+2;}
constexpr uint32_t Compact(uint32_t v,uint32_t n) {return n==8 ? v : v<=2 ? 0 : v>=5 ? 3 : v-2;}
constexpr uint16_t Mark(uint16_t flags,bool ow) {return ow ? ((flags&~0x1c7u)|kOpen) : flags&~kOpen;}
constexpr uint32_t Restore(uint32_t v,uint32_t n,uint16_t flags,bool vale,bool empty){
 return ((flags&kOpen)||(vale&&empty&&!(flags&7))) ? n-1 : Compact(v<=6?v:6,n);
}
inline uint32_t Pair(uint8_t* b,uint32_t scene){
 auto card=ufc3_event::Card(b),i=L32(b,scene+304);
 return card&&i<8 ? card+60+i*12 : 0;
}
// Class of the weight row as in titles.h (0 = HW), -1 = open weight.
inline int Class(uint8_t* b){
 auto v=L32(b,weightRow+20);
 return v+1<count ? 6-int(Native(v,count)) : -1;
}
inline bool Eligible(int promo,int cls){return ufc3_titles::ValidBelt(promo,cls);}
// Only the settings board is active, not the fighter picker or ratings (boards as in sub_829217B8).
inline bool Editing(uint8_t* b){
 auto t=L32(b,script+8),boards=L32(b,script+28),n=t?L32(b,t+28):0;
 if(!boards||n<2||n>16)return false;
 for(uint32_t i=1;i<n;++i){
   auto board=L32(b,boards+4*i);
   if((board&&L32(b,board+100)!=0)!=(i==1))return false;
 }
 return true;
}
// The two native title entries carry the belt name. Auto restores their stock text.
inline void PaintBelt(PPCContext& c,uint8_t* b){
 if(!titleCell[0]||painted==belt)return;
 uint32_t text[2]{};
 if(belt>=0)for(unsigned i=0;i<2;++i){
   auto s=i?std::string("INTERIM TITLE"):ufc3_titles::ShortBelt(belt,Class(b),c,b);
   if(s.size()>31)s.resize(31);
   if(!(text[i]=ufc3_tscreen::GuestW(b,s)))return;
 }
 for(unsigned i=0;i<2;++i){
   auto cell=titleCell[i];
   if(belt<0){
     std::memcpy(b+cell+24,stockText[i],64);
     S32(b,cell+4,stockRaw[i]);
   }else{
     ufc3_tscreen::Call(sub_82969448,c,b,cell,text[i]);
     S32(b,cell+4,text[i]);
   }
   S32(b,cell+112,1);
 }
 ufc3_tscreen::Call(sub_82920780,c,b,titleRow);
 painted=belt;
}
inline void BindBelt(PPCContext& c,uint8_t* b,uint32_t scene,uint16_t flags){
 using ufc3_tscreen::Call;
 // Load before the labels: accept must keep the choice even if they can't be bound.
 belt=(flags&7)&&!(flags&kOpen) ? ufc3_belt_choice::Get(b,ufc3_event::Card(b),int(L32(b,scene+304))) : -1;
 if(!Eligible(belt,(flags>>6)&7))belt=-1;
 // The row's own list link, as in sub_82924078.
 auto list=Call(sub_829218C0,c,b,script,L32(b,titleRow+60));
 uint32_t cells[2]{};
 if(list&&L32(b,list+80)==3)for(unsigned i=0;i<2;++i){
   auto item=Call(sub_82969588,c,b,list,i+1);
   if(item&&L32(b,item+32)==1)cells[i]=L32(b,item+36);
 }
 if(cells[0]<0x10000||cells[1]<0x10000){
   REXLOG_WARN("[event-belt] title list not recognised, belt choice off");return;
 }
 auto usable=[](const std::string& s){
   if(s.empty()||s.size()>31)return false;
   for(unsigned char ch:s)if(ch<0x20||ch>0x7e||ch=='_'||ch=='$'||ch=='?')return false;
   return true;
 };
 for(unsigned i=0;i<2;++i){
   auto cell=titleCell[i]=cells[i],raw=stockRaw[i]=L32(b,cell+4);
   std::memcpy(stockText[i],b+cell+24,64);
   auto s=ufc3_tscreen::ReadW(b,cell+24,32);
   if(s.empty()&&raw>=0x10000)s=b[raw]?ufc3_menus::GuestStr(b,raw):ufc3_tscreen::ReadW(b,raw,32);
   REXLOG_INFO("[event-belt] title {} stock text '{}'",i+1,s);
   titleName[i]=s;
 }
 // Never show a text key, and never let the two native title types look the same.
 if(!usable(titleName[0])||!usable(titleName[1])||titleName[0]==titleName[1])
   for(unsigned i=0;i<2;++i)titleName[i]=fmt::format("TITLE TYPE {}",i+1);
 REXLOG_INFO("[event-belt] bout {} belt {}",L32(b,scene+304),belt);
 PaintBelt(c,b);
}
inline void Init(PPCContext& c,uint8_t* b,uint32_t scene) {
  using ufc3_tscreen::Call;
  ufc3_event::ResetWeight();
  belt=painted=previousKind=previousClass=-1;titleCell[0]=titleCell[1]=0;
  script=L32(b,scene+224);
  auto board=script ? Call(sub_82921780,c,b,script,1) : 0;
  auto row=board ? Call(sub_82921030,c,b,board,1) : 0;
  titleRow=board?Call(sub_82921030,c,b,board,2):0;
  auto pair=Pair(b,scene);
  if(!row || !titleRow || !pair || L32(b,row)!=ufc3_tour_ow::kRowCtlVt || L32(b,titleRow)!=ufc3_tour_ow::kRowCtlVt) return;
  const auto id=Call(sub_82921838,c,b,script,ufc3_tscreen::GuestA(b,"WEIGHT_LIST"));
  auto list=id<128 ? Call(sub_829218C0,c,b,script,id) : 0;
  if(!list || L32(b,list+80)!=7) return;
  auto pick=ufc3_event::Parse(ufc3_event::Name(b,ufc3_event::Card(b)));
  bool ring=ufc3_event::PrideCard(b),vale=ufc3_event::Brazil(pick.arena);
  constexpr const char* names[]={"PRIDE LIGHTWEIGHT","PRIDE WELTERWEIGHT","PRIDE MIDDLEWEIGHT","PRIDE HEAVYWEIGHT","OPEN WEIGHT"};
  constexpr const char* brasil[]={"LIGHTWEIGHT","WELTERWEIGHT","MIDDLEWEIGHT","HEAVYWEIGHT","OPEN WEIGHT"};
  auto captions=vale?brasil:names;
  if(ring){
    uint32_t items[5]{};
    for(unsigned i=0;i<5;i++) {
      auto item=items[i]=Call(sub_82969588,c,b,list,i);
      if(!item || L32(b,item+32)!=1 || !L32(b,item+36) || !ufc3_tscreen::GuestW(b,captions[i])) return;
    }
    for(unsigned i=0;i<5;i++) ufc3_tour_arena::SetItemText(c,b,items[i],captions[i]);
  }else{
    auto t=L32(b,script+ufc3_tscreen::kCtlTemplates);
    auto tmpl=t ? L32(b,t+40)+16*id : 0;
    if(!tmpl || !ufc3_tour_ow::Guest(L32(b,tmpl)) || std::strncmp(reinterpret_cast<const char*>(b+L32(b,tmpl)),"WEIGHT_LIST",12) ||
       !ufc3_tscreen::GuestW(b,"OPEN WEIGHT")) return;
    auto item=ufc3_tscreen::CallVt(c,b,list,4);
    if(item<0x10000) return;
    Call(sub_82AD8B28,c,b,script,item,tmpl,6);
    ufc3_tour_arena::SetItemText(c,b,item,"OPEN WEIGHT");
    S32(b,item+12,1);
  }
  count=ring?5:8;
  auto value=Restore(L32(b,row+20),count,ufc3_event::L16(b,pair+8),vale,!L32(b,pair)&&!L32(b,pair+4));
  S32(b,row+28,count);
  weightRow=row;
  ufc3_event::weightScene=scene;
  last=~0u;paint=age=0;
  Call(sub_82926D10,c,b,row,value,1);
  REXLOG_INFO("[event-classes] {} positions, initial {} bout {}",count,value,L32(b,scene+304));
  BindBelt(c,b,scene,ufc3_event::L16(b,pair+8));
}
inline void Frame(PPCContext& c,uint8_t* b){
 using ufc3_tscreen::Call;
 if(!Bound(b,weightRow))return;
 auto value=L32(b,weightRow+20);
 if(value>=count)return;
 if(value==count-1 && L32(b,titleRow+20))Call(sub_82926D10,c,b,titleRow,0,1);
 const int cls=Class(b);
 if(titleCell[0]){
   const auto card=ufc3_event::Card(b);
   const auto pick=ufc3_event::Parse(ufc3_event::Name(b,card));
   const int first=ufc3_championship::Suggested(pick.arena,ufc3_event::PrideCard(b));
   int kind=int(L32(b,titleRow+20)), requested=kind;
   if(previousClass!=cls){
     if(previousKind!=-1 && !Eligible(belt,cls))kind=0;
     previousKind=-1;painted=-2;
   }
   if(cls<0)kind=0;
   else if(previousKind==1 && kind!=1 && Eligible(belt,cls)){
     // Scroll across the available belts before leaving the native championship position.
     int next=ufc3_championship::Step(belt,cls,kind==2?1:-1,first);
     if(next>=0){belt=next;kind=1;}
   }else if(kind==1 && (previousKind==0||previousKind==2||!Eligible(belt,cls))){
     belt=ufc3_championship::Step(-1,cls,previousKind==2?-1:1,first);
   }
   if(kind!=1)belt=-1;
   if(kind!=requested)Call(sub_82926D10,c,b,titleRow,kind,1);
   if(previousKind!=kind||painted!=belt)REXLOG_INFO("[event-belt] class {} kind {} promo {}",cls,kind,belt);
   previousKind=kind;previousClass=cls;
 }
 PaintBelt(c,b);
 // UFC appends a real list entry so the native count is already correct.
 if(count==8)return;
 // The scene's entrance animation replays the original seven bars after
 // the first update. Reapply the actual layout while that animation settles.
 if(age<90){
   ++age;
   if(age==6||age==15||age==30||age==55||age==90)last=~0u;
 }
 if(last==value&&paint>=3)return;
 if(last!=value)paint=0;
 auto layout=Call(sub_8295C228,c,b,script,ufc3_tscreen::GuestA(b,"EVE_MS"));
 auto widget=layout ? Call(sub_82B31250,c,b,layout,0,ufc3_tscreen::GuestA(b,"SelectCtrl_0044")):~0u;
 if(widget==~0u){last=value;paint=3;return;}
 auto play=[&](unsigned i,const char* action){
   PPCContext local=c;
   local.r1.u64=ufc3_tscreen::Sp(c);
   local.r3.u64=script;
   local.r4.u64=ufc3_tscreen::GuestA(b,fmt::format("{:02d}gra{}",i,action));
   if(!local.r4.u32)return false;
   local.r5.u64=layout;local.r6.u64=widget;local.r9.u64=0;
   auto bits=L32(b,0x8217AB68);float f;std::memcpy(&f,&bits,4);
   local.f1.f64=local.f2.f64=f;
   sub_82921A28(local,b);return local.r3.u32!=0;
 };
 if(last==~0u || paint==2){
   play(count-1,""); // Already playing clips can return zero.
   for(unsigned i=0;i<8;++i)play(i,i<count?"_on":"_off");
 }
 for(unsigned i=0;i<count;++i)play(i,i==value?"_sel":"_notsel");
 if(!paint)REXLOG_INFO("[event-classes] {} segments, active {}",count,value);
 ++paint;last=value;
}

inline const bool installed=(ufc3_event_ref::afterInit=&Init,true);

// Native EVE_MS consumes a temporary, fully built list before creating any
// cursors. Move entire fighter records, preserving PRIDE, CAF and Random.
inline void Merge(uint8_t* b,uint32_t list) {
  if(!ufc3_quick::Readable(b,list,44) || L32(b,list+8)!=63) return;
  const auto arr=L32(b,list),n=L32(b,list+12),u=L32(b,list+16),p=L32(b,list+20),d=L32(b,list+24);
  REXLOG_INFO("[event-classes] build {} u {} p {} d {}",n,u,p,d);
  if(!n || n>150 || d>80 || uint64_t(u)+p+d+L32(b,list+28)+L32(b,list+32)+1!=n ||
     !arr || !ufc3_quick::Readable(b,arr,n*416)) return;
  auto id=[&](uint32_t i){return L32(b,arr+i*416+396);};
  if(id(n-1)!=9999) return;
  for(uint32_t i=u+p;i<u+p+d;++i){
    if(id(i)-1300u>=80u) return;
    for(uint32_t j=0;j<i;++j) if(id(j)==id(i)) return;
  }
  // Same native rows as Exhibition and GP. Compact both bins before DLC rotation.
  const ufc3_ow::BarnettRows barnett(b,arr,u+p,ufc3_event::L16(b,list+4));
  uint32_t kept=0,pride=0;
  for(uint32_t i=0;i<u+p;++i){
    if(barnett.Target(i)!=i) continue;
    const auto dst=kept+pride;
    if(dst!=i) std::memcpy(b+arr+dst*416,b+arr+i*416,416);
    if(i<u) ++kept; else ++pride;
  }
  if(kept+pride<u+p) {
    std::memmove(b+arr+(kept+pride)*416,b+arr+(u+p)*416,(n-u-p)*416);
    S32(b,list+12,n-(u+p-kept-pride));
    S32(b,list+16,kept);
    S32(b,list+20,pride);
  }
  if(d && REXCVAR_GET(ufc3_exhibition_unified_dlc)){
    auto first=b+arr+kept*416;
    std::rotate(first,first+pride*416,first+(pride+d)*416);
    S32(b,list+16,kept+d);
    S32(b,list+24,0);
    REXLOG_INFO("[event-classes] merged {} DLC into UFC, PRIDE {}",d,pride);
  }
  if(REXCVAR_GET(ufc3_menus_trace)){
    std::string ids;
    for(uint32_t i=0;i<L32(b,list+12);i++) ids+=fmt::format(" {}",id(i));
    REXLOG_INFO("[event-classes] class {} ring {} UFC {} PRIDE {} IDs{}",ufc3_event::L16(b,list+4),L32(b,list+40),L32(b,list+16),pride,ids);
  }
}

// Accumulate each source bin separately. EVE_MS uses 512 string slots per
// category with two strings per fighter. Preserve native CAF slots at HW
// only, since their validation takes the class stored on the card.
struct Pool{
 std::vector<uint8_t> bins[5];
 std::vector<uint32_t> seen;
 bool Add(uint8_t* b,uint32_t list,bool hw){
   uint32_t a=L32(b,list),n=L32(b,list+12);
   if(!a||!n||n>512||!ufc3_quick::Readable(b,a,416*n)||L32(b,a+416*(n-1)+396)!=9999)return false;
   uint32_t pos=0;
   for(unsigned j=0;j<5;++j){
     auto num=L32(b,list+16+j*4);
     if(num>n-1-pos)return false;
     auto& bin=bins[j];
     for(unsigned i=0;i<num;++i,++pos){
       if(!hw && j>=3)continue;
       auto p=a+pos*416,id=L32(b,p+396);
       if(!id||id==9999||std::find(seen.begin(),seen.end(),id)!=seen.end())continue;
       if(bin.size()>=256*416)return false;
       seen.push_back(id);
       bin.insert(bin.end(),b+p,b+p+416);
     }
   }
   return pos+1==n;
 }
};
inline void Expand(PPCContext args,uint8_t* b,uint32_t list){
 Pool pool;
 const bool ring=L32(b,list+40)!=0;
 bool ok=pool.Add(b,list,true);
 auto build=[&](uint32_t cls){
   PPCContext local=args;
   local.r5.u64=cls;
   S32(b,list+40,ring);
   __imp__sub_82EF6038(local,b);
   Merge(b,list);
 };
 for(unsigned cls=1;ok&&cls<=6;++cls){
   if(ring&&(cls==1||cls>4))continue;
   build(cls);ok=pool.Add(b,list,false);
 }
 build(0);
 const uint32_t a=L32(b,list),n=L32(b,list+12),total=uint32_t(pool.seen.size()+1);
 if(!ok||!a||!n||n>512||!ufc3_quick::Readable(b,a,n*416)||L32(b,a+(n-1)*416+396)!=9999||total<=n){
   REXLOG_WARN("[event-classes] incomplete open list, retained heavyweight");return;
 }
 auto out=ufc3_tscreen::Call(sub_827A9DF0,args,b,total*416);
 if(!out)return;
 auto dst=out;
 for(unsigned j=0;j<5;++j){
   auto& bin=pool.bins[j];
   if(!bin.empty())std::memcpy(b+dst,bin.data(),bin.size());
   dst+=uint32_t(bin.size());
   S32(b,list+16+4*j,uint32_t(bin.size()/416));
 }
 std::memcpy(b+dst,b+a+(n-1)*416,416);
 S32(b,list,out);S32(b,list+12,total);
 ufc3_tscreen::Call(sub_8279DFD0,args,b,a,2);
 REXLOG_INFO("[event-classes] open {} unique fighters, UFC {} PRIDE {} DLC {}",total-1,L32(b,list+16),L32(b,list+20),L32(b,list+24));
}
}
REX_EXTERN(__imp__sub_82A696F8);
extern "C" REX_FUNC(sub_82A696F8){
 using namespace ufc3_event_classes;
 auto scene=ctx.r3.u32;
 auto p=scene&&scene==ufc3_event::weightScene&&Bound(base,weightRow)?Pair(base,scene):0;
 bool ow=p&&Open(base);
 if(ow)S32(base,scene+336,~0u);
 const auto card=p?ufc3_event::Card(base):0u,index=p?L32(base,scene+304):0u;
 uint16_t before[8]{};
 if(p)for(uint32_t i=0;i<8;++i)before[i]=ufc3_event::L16(base,card+68+12*i);
 __imp__sub_82A696F8(ctx,base);
 if(p){
   ufc3_event::S16(base,p+8,Mark(ufc3_event::L16(base,p+8),ow));
   // Native allows one title per class and clears the other bout's title.
   for(uint32_t i=0;i<8;++i)
     if(i!=index&&(before[i]&7)&&!(ufc3_event::L16(base,card+68+12*i)&7))ufc3_belt_choice::Set(base,card,int(i),-1);
   const auto flags=ufc3_event::L16(base,p+8);
   const int promo=!ow&&(flags&7)&&Eligible(belt,(flags>>6)&7)?belt:-1;
   ufc3_belt_choice::Set(base,card,int(index),promo);
   REXLOG_INFO("[event-belt] accept bout {} title {} belt {}",index,flags&7,promo);
 }
}
REX_EXTERN(__imp__sub_829741B0);
extern "C" REX_FUNC(sub_829741B0) {
  using namespace ufc3_event_classes;
  auto row=ctx.r3.u32;
  auto lr=uint32_t(ctx.lr);
  __imp__sub_829741B0(ctx,base);
  if(row && row==titleRow && Open(base)){ctx.r3.u64=0;return;}
  // A promotion step is still a full title match when the preview polls it mid-frame.
  if(row && row==titleRow && titleCell[0] && previousKind==1 && ctx.r3.u32!=1 && Bound(base,weightRow)){
    const int cls=Class(base);
    const auto card=ufc3_event::Card(base);
    const auto pick=ufc3_event::Parse(ufc3_event::Name(base,card));
    if(Eligible(belt,cls) && ufc3_championship::Step(belt,cls,ctx.r3.u32==2?1:-1,
        ufc3_championship::Suggested(pick.arena,ufc3_event::PrideCard(base)))>=0)ctx.r3.u64=1;
  }
  if(!row || row!=weightRow || ctx.r3.u32>=count) return;
  switch(lr) {
    case 0x82A697B0: case 0x82A699CC: case 0x82A69B40:
    case 0x82A69D28: case 0x82A6A150: case 0x82A6A514:
      if(Bound(base,row))ctx.r3.u64=Native(ctx.r3.u32,count);
  }
}

extern "C" REX_FUNC(sub_82EF6038) {
  auto list=ctx.r3.u32;
  auto lr=uint32_t(ctx.lr);
  const bool event = (lr==0x82A6A544 || lr==0x82A6A17C) && ufc3_venues::GameMode(base)==11;
  // EVE_MS creates both lists as UFC. Select the native PRIDE class field
  // before filtering, including the DLC pass. Keep native eligibility checks.
  if(event && list && ufc3_event::PrideCard(base)) ufc3_event::S32(base,list+40,1);
  const auto args=ctx;
  __imp__sub_82EF6038(ctx,base);
  if(event && (REXCVAR_GET(ufc3_event_options) || REXCVAR_GET(ufc3_exhibition_unified_dlc))) ufc3_event_classes::Merge(base,list);
  if(event && list && args.r5.u32==0 && ufc3_event_classes::Open(base))ufc3_event_classes::Expand(args,base,list);
}

// Keep the binding for drawing. Limit only the cursor calculation.
REX_EXTERN(__imp__sub_82924078);
extern "C" REX_FUNC(sub_82924078){
  using namespace ufc3_event_classes;
  const auto row=ctx.r3.u32;
  if(row && row==titleRow && Open(base)){ctx.r3.u64=0;return;}
  if(row&&row==titleRow&&Bound(base,weightRow)&&titleCell[0]){
    const PPCContext saved=ctx;
    __imp__sub_82924078(ctx,base);
    // Synchronize before EVE_MS reads the title kind for its belt preview.
    if(previousKind==1&&L32(base,row+20)!=1){
      auto local=saved;
      Frame(local,base);
    }
    return;
  }
  if(Bound(base,row)){
    auto link=L32(base,row+60);
    S32(base,row+60,0xffffffffu);
    __imp__sub_82924078(ctx,base);
    S32(base,row+60,link);
  }else __imp__sub_82924078(ctx,base);
}
