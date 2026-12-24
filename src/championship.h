#pragma once
// Pure booking rules. -1 is non-title. Only a legacy title may inherit its venue.
namespace ufc3_championship {
constexpr int None=-1, Legacy=-2;
constexpr int Suggested(int arena,bool pride) {
 return pride?1:arena==69?2:arena==60?3:0;
}
constexpr bool Supported(int promo,int cls) {
 return promo>=0 && promo<ufc3_titles::kPromos && cls>=0 && cls<ufc3_titles::kClasses && ufc3_titles::kPromoClass[promo][cls];
}
constexpr int Step(int value,int cls,int dir,int first=0) {
 int options[5]={None};int n=1,sel=0;
 for(int i=-1;i<4;i++){
   const int p=i<0?first:i;
   if((i>=0&&p==first)||!Supported(p,cls))continue;
   if(value==p)sel=n;
   options[n++]=p;
 }
 return options[(sel+n+(dir>0?1:dir<0?-1:0))%n];
}
constexpr int Resolve(int choice,int cls,int arena,bool pride) {
 const int promo=choice==Legacy?Suggested(arena,pride):choice;
 return Supported(promo,cls)?promo:None;
}
enum class Intent { None, Play, Simulate };
struct Ticket {
 int mode, card, row, promo, cls, red, blue, champion;
 unsigned revision;
 Intent intent;
 bool operator==(const Ticket&) const=default;
};
struct Consent {
 Ticket accepted{};
 bool valid=false;
 void Reset(){valid=false;}
 bool Confirm(const Ticket& t) {
   valid=Supported(t.promo,t.cls)&&t.intent!=Intent::None&&t.red>0&&t.blue>0&&t.red!=t.blue;
   if(valid)accepted=t;
   return valid;
 }
 bool Consume(const Ticket& t) {
   const bool ok=valid&&accepted==t;
   Reset();
   return ok;
 }
};
constexpr const char* Prop(int promo) {
 switch(promo) {
 case 0:return "object/020.pac";
 case 1:return "object/400.pac";
 case 2:return "object/v69/020.pac";
 case 3:return "object/v60/020.pac";
 default:return nullptr;
 }
}
}

