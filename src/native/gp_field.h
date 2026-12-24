#pragma once
#include "gp_pose.h"
#include <sstream>
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib,"bcrypt.lib")
namespace gp_reader {
struct Vertex{float x,y,z;U normal;float u,v;U slot,material;};
static_assert(sizeof(Vertex)==32);
struct ClassicHead {
 Transform pose,raised,rest;
 U id{},kit{};
 float bottom{},scale{};
 U height{};
};
struct FieldData{
 ClassicHead heads[16]{};
 std::vector<Vertex> vertices;
 std::vector<U> indices;
 Bytes atlas;
 bool hasDetail[16]{};
 U gear[16]{},failed[16]{};
};
inline std::vector<float> heights(const Roots& roots){
 auto bytes=roots.read("DAT/static_x.mpc");View d(bytes);
 for(size_t i=0;i<d.be(0)/40;i++){
   size_t k=d.be(8)+i*40;
   if(d.str(k+4,32)!="fhei" || d.at(k)!=255)continue;
   auto table=d.cut(size_t(d.be(12))+d.be(k+36),(d.be(k)&0xffffff)*32);
   U n=table.be(0);require(n<=10000 && table.n>=4+n*8);
   std::vector<float> result(n);
   for(U j=0;j<n;j++){
     float a=table.f(4+4*j),b=table.f(4+4*(n+j));
     result[j]=(a>140 && a<221 && b>140 && b<221)?b/a:1.f;
   }return result;
 }
 return {};
}
// Like attire_shoes.h, these rules address the body only and use one-based looks.
using Looks=std::map<std::string,U>;
inline Looks bodyLooks(const Roots& roots,U id,U& kit){
 Looks looks;
 U count=2;
 if(roots.mods.empty())return looks;
 std::ifstream in(pt6::input(roots.mods/"DAT/chara/attire_counts.txt"));
 for(std::string line;std::getline(in,line);){
   std::istringstream row(line);
   U who,k,mask=0;std::string kind,name;
   if(!(row>>who>>kind) || who!=id)continue;
   if(kind.size()==1 && kind[0]>='2' && kind[0]<='9'){count=kind[0]-'0';continue;}
   if(kind=="shoes"){
     if(!(row>>k) || k<1 || k>9)continue;
     if(!(row>>name))name="obj_00";
     mask=1u<<(k-1);
   }else if(kind=="gear"){
     if(!(row>>name))continue;
     while(row>>k){
       if(k<1 || k>9){mask=0;break;}
       mask|=1u<<(k-1);
     }
     if(!row.eof() || !mask)continue;
   }else continue;
   if(name.size()<=15)looks[name]|=mask;
 }
 if(kit>=count && !looks.empty())kit=0;
 return looks;
}
inline void emit(FieldData& out,U slot,U material,Vec point,Vec dir,Vec raised,Vec settled,float u,float v){
     dir=dir.unit();require(std::isfinite(dir.x+dir.y+dir.z),"normal");
     auto pack=[](double f){return U(std::clamp(std::nearbyint(127.5+127.5*f),0.,255.));};
     Vec delta=raised-point;
     auto qa=[](double v){require(std::isfinite(v),"pose delta");return U(int(std::clamp(std::round(v*4.),-127.,127.))&255);};
     // Signed half-centimetres in the spare upper 16 bits. Preserve the
     // 32-byte stride and full 16-fighter buffer budget.
     Vec d=settled-point;
     auto q=[](double f,int bits){
       require(std::isfinite(f),"rest pose");
       int limit=(1<<(bits-1))-1;
       return U(int(std::clamp(std::round(f*2.),-double(limit),double(limit))))&U(2*limit+1);
     };
     U motion=(q(d.x,5)<<16)|(q(-d.y,5)<<21)|(q(-d.z,6)<<26);
     U packed=material|(qa(delta.x)<<8)|(qa(-delta.y)<<16)|(qa(-delta.z)<<24);
     out.vertices.push_back({float(point.x),float(-point.y),float(-point.z),pack(dir.x)|(pack(-dir.y)<<8)|(pack(-dir.z)<<16),
                             u,v,slot|motion,packed});
}
inline void mesh(FieldData& out,View m,const Pose& pose,const std::string& suffix,U slot,bool& hair,U bodyId=0,U kit=0,const Looks& looks={}){
 auto rig=skeleton(m);
 auto bones=skin(rig,pose);
 // A second skeletal pose shared by the skin, gloves, clothing and headwear.
 auto response=pose;
 const unsigned style=(slot*5+slot/3)%7;
 const double side=(slot%2)?-1.:1.;
 const auto arm=side>0?"Bip L ":"Bip R ";
 auto turn=[&](std::string name,Vec axis,double degrees){
   response[name]=rotate(axis,degrees*rad)*response[name];
 };
 turn("Bip Spine1",Y,side*(style==3?10:5));
 turn("Bip Neck",Y,-side*(style==3?16:7));
 turn("Bip Head",X,style==1?-10:style==4?9:-4);
 if(style!=1 && style!=3){
   turn(std::string(arm)+"UpperArm",X,style==4?-7:-12);
   turn(std::string(arm)+"Forearm",X,style==2?8:-9);
 }else{
   for(auto prefix:{"Bip L ","Bip R "})turn(std::string(prefix)+"UpperArm",X,-5);
 }
 auto other=skin(rig,response);
 // Independent shoulder release and forearm adjustment on the same bind rig.
 // Use identical joint rotations for the body, gloves and every clothing mesh.
 auto relaxed=pose;
 auto offset=[&](std::string name,Vec axis,double degrees){
   relaxed[name]=rotate(axis,degrees*rad)*relaxed[name];
 };
 offset("Bip Spine1",Y,-side*2.8);
 offset("Bip Neck",Y,side*2.2);
 for(double sign:{1.,-1.}){
   const std::string prefix=sign>0?"Bip L ":"Bip R ";
   const bool lead=sign==(style%2?side:-side);
   offset(prefix+"UpperArm",X,lead?-4.5:2.0);
   offset(prefix+"UpperArm",Z,-sign*(lead?2.3:.65));
   offset(prefix+"Forearm",X,lead?-(5.+style*.63):-2.);
   offset(prefix+"Hand",Y,sign*(lead?8.:3.));
 }
 auto rest=skin(rig,relaxed);
 U count=m.be(24);require(count<=512 && m.be(28)==72,"JBOY layout");
 // The 335 walkout pack stacks hair above the hood in a doubled atlas.
 // The field uses the original hair atlas and has no walkout visibility hook.
 const bool hoodPack=bodyId==335 && suffix=="_t" && count==11 &&
   m.be(80+184)==1010 && m.be(80+184*6)==1170 &&
   m.be(80+184*7)==924 && m.be(80+184*8)==924 &&
   m.be(80+184*9)==924 && m.be(80+184*10)==924;
 for(U i=0;i<count;i++){
   if(hoodPack && i>=7)break;
   if(suffix=="_g" && i>3)break;
   size_t h=80+184*i;
   if(suffix.empty() && !looks.empty() && kit<9){
     const U group=m.be(h+96);
     if(group<m.be(52)){
       const auto it=looks.find(m.str(8ull+m.be(48)+32ull*group));
       if(it!=looks.end() && !(it->second&(1u<<kit)))continue;
     }
   }
   std::string s=m.str(h+124);
   U material=s=="yVFighterSkin"?0:s=="yVFighterTrunks"?1:s=="yVFighterHair"?2:s=="yVFighterEye"?3:
              s=="yVFighterGlove"?(suffix.empty()?5:4):s=="yVMouthpiece"?5:6;
   // Gi2 jackets and trousers are in the body PAC, not in walkout gear.
   // Their color uses the primary trunks atlas. Keep other fur surfaces out.
   if(suffix.empty() && (bodyId==346 || bodyId==270 || bodyId==289 || bodyId==338 || bodyId==345) && s=="yVFurSurface"){
     const U group=m.be(h+96);
     if(group<m.be(52)){
       const auto name=m.str(8ull+m.be(48)+32ull*group);
       if(name=="gi" || name=="gi_pants")material=1;
     }
   }
   if(suffix=="shirt" || suffix=="cap"){
     if(s!="yVFurSurface")continue;
     material=suffix=="shirt"?6:7;
   }else if(material==6)continue;
   U start=U(out.vertices.size()),n=m.be(h),groups=m.be(h+4),palette=m.be(h+8),weights=m.be(h+92);
   require(n<=65535 && n+start<=650000 && groups<=4096 && weights<=16 && palette<=20,"mesh limits");
   for(U j=0;j<groups;j++){
     size_t group=8ull+m.be(h+156)+12*j;U type=m.be(group),len=m.be(group+4);
     require((type==4||type==6) && len<=500000,"primitive");
     auto q=m.cut(8ull+m.be(group+8),2*len);
     for(U l=0;l+2<len;l+=type==4?3:1){
       U a=q.half(2*l),b=q.half(2*l+2),c=q.half(2*l+4);
       require(a<n && b<n && c<n && out.indices.size()<2400000,"index");
       if(type==6 && (a==b||a==c||b==c))continue;
       if(type==6 && l%2)std::swap(b,c);
       out.indices.insert(out.indices.end(),{start+a,start+b,start+c});
     }
   }
   if(!n)continue;
   hair|=material==2;
   size_t positions=8ull+m.be(8ull+m.be(h+104)),uv=8ull+m.be(h+112),w=8ull+m.be(h+108);
   if((bodyId==340 || bodyId==280) && suffix=="_t" && i==1 && n==979 && material==2 &&
      kit<3 && weights && m.at(w)<palette && m.f(w+4)==1.f){
     const U joint=m.be(h+12+4*m.at(w));
     if(joint && joint<=rig.size() && rig[joint-1].name=="Bip Head")
       out.heads[slot]={bones[joint-1],other[joint-1],rest[joint-1],bodyId,kit};
   }
   for(U j=0;j<n;j++){
     Vec p=xyz(m,positions+j*28),normal=xyz(m,positions+j*28+12),point{},dir{},raised{},settled{};
     double total=0;
     for(U l=0;l<weights;l++){
       size_t at=w+8*(j*weights+l);U b=m.at(at);double weight=m.f(at+4);
       if(b>=palette || !(weight>0))continue;
       U id=m.be(h+12+4*b);require(id && id<=bones.size(),"skin index");
       settled=settled+(rest[id-1]*p)*weight;
       raised=raised+(other[id-1]*p)*weight;point=point+(bones[id-1]*p)*weight;dir=dir+(bones[id-1].r*normal)*weight;total+=weight;
     }
     if(total<1.e-8){point=p;dir=normal;}else point=point*(1/total);
     emit(out,slot,material,point,dir,total<1.e-8?point:raised*(1/total),
          total<1.e-8?point:settled*(1/total),m.f(uv+8*j),m.f(uv+8*j+4)*(hoodPack && i>0?2.f:1.f));
   }
 }
}
// Index the small MPC directory, then read only the selected accessory.
inline Bytes gearPart(const Path& file,const std::string& folder,const std::string& name) {
 std::ifstream stream(file,std::ios::binary|std::ios::ate);
 const auto length=stream.tellg();
 auto take=[&](size_t pos,size_t n) {
   require(length>=32 && n<=16u*1024*1024 && pos+n<=size_t(length),"gear range");
   Bytes bytes(n);stream.seekg(pos);require(bool(stream.read((char*)bytes.data(),n)),"gear read");return bytes;
 };
 if(!stream)return {};
 auto header=take(0,32);
 View h(header);
 U bytes=h.be(0);require(bytes%40==0 && bytes<=1024*1024,"gear index");
 auto directory=take(h.be(8),bytes);
 View index(directory);
 U start=0,end=bytes/40;
 if(!folder.empty()){
   bool found=false;
   for(U i=0;i<end;i++){
     size_t r=40*i;
     if(index.at(r)==255 || index.str(r+4)!=folder)continue;
     start=index.be(r+36);
     U count=index.be(r)&0xffffff;
     require(start<=end && count<=end-start,"gear folder");
     end=start+count;found=true;break;
   }
   if(!found)return {};
 }
 for(U i=start;i<end;i++){
   size_t r=40*i;
   if(index.at(r)==255 && index.str(r+4)==name){
     auto data=take(size_t(h.be(12))+index.be(r+36),32ull*(index.be(r)&0xffffff));
     return View(data).unpack();
   }
 }
 return {};
}
// Legacy imports may carry the stock body donor's cap. Retain custom replacements.
inline bool inheritedCap(const Roots& roots,const std::string& key,const Bytes& meshBytes){
 struct Entry { const char* id; const char* body; };
 static constexpr Entry entries[]={
   {"018","095"},
   {"037","127"},
   {"041","013"},
   {"049","089"},
   {"051","067"},
   {"053","122"},
   {"055","036"},
   {"056","103"},
   {"059","028"},
   {"065","167"},
   {"070","164"},
   {"071","074"},
   {"075","084"},
   {"076","162"},
   {"078","011"},
   {"080","166"},
   {"082","079"},
   {"083","032"},
   {"088","102"},
   {"091","110"},
   {"093","063"},
   {"094","007"},
   {"096","024"},
   {"097","119"},
   {"099","003"},
   {"106","012"},
   {"107","116"},
   {"112","003"},
   {"114","034"},
   {"125","003"},
   {"141","016"},
   {"142","054"},
   {"161","036"},
   {"175","003"},
   {"190","081"},
   {"191","081"},
   {"192","003"},
   {"195","004"},
   {"201","110"},
 };
 for(const auto& row:entries) if(key==row.id){
   const std::string body=row.body;
   return meshBytes==gearPart(roots.stock/"DAT/chara"/body/(body+"_acce.mpc"),"","h_md.ymx");
 }
 return false;
}
// A compact, monochrome EA SPORTS MMA chest print with a red EA roundel.
// Authored directly in shirt UV space. No change to the shared figacce archive.
inline void melvinPrint(Bytes& pixels){
 const auto start=pixels.size();
 pixels.resize(start+256*256*4);
 static constexpr unsigned char letters[][7]={
   {31,16,16,31,1,1,31},{30,17,17,30,16,16,16},{14,17,17,17,17,17,14},
   {30,17,17,30,20,18,17},{31,4,4,4,4,4,4},{31,16,16,31,1,1,31}};
 for(int y=0;y<256;y++)for(int x=0;x<256;x++){
   auto p=start+4*(256*y+x);
   pixels[p]=24;pixels[p+1]=26;pixels[p+2]=31;pixels[p+3]=255;
   if(x<94||x>=162||y<43||y>96)continue;
   int red=0,white=0;
   for(int sy=0;sy<4;sy++)for(int sx=0;sx<4;sx++){
     float u=x-128+(sx+.5f)*.25f,v=y-58+(sy+.5f)*.25f;
     float r=u*u+v*v;
     float a=u+.42f*v;
     if(r<196){
       bool ea=(v>=-8 && v<-5 && a>=-10 && a<1) ||
               (v>=-3 && v<0 && a>=-10 && a<0) ||
               (v>=0 && v<5 && a>=-8 && a<-5) ||
               (v>=2 && v<5 && a>=-8 && a<4) ||
               (v>=-8 && v<5 && a>=1 && a<4) ||
               (v>=-8 && v<5 && a>=1+.77f*(v+8) && a<4+.77f*(v+8));
       if(ea)red++;
       else if(v>=6 && v<9.5f){
         int i=int((u+9)*2);
         if(u < -9 || i>=36 || i%6==5 || !(letters[i/6][int((v-6)*2)]&(16>>(i%6))))white++;
       }else white++;
     }
     if(v>=17 && v<33){
       float b=u+.22f*(v-25)+30,t=v-17;
       if(b>=0 && b<40){
         float z=b>=20?b-20:b;
         if(z<18 && (z<4 || z>=14 || std::abs(std::abs(z-9)-6+.54f*t)<2.7f && t<12))white++;
       }else if(b>=40 && b<60 && std::abs(b-50)<4+.37f*t &&
                (std::abs(b-50)>-1+.37f*t || (t>9 && t<12)))white++;
     }
     if(v>=35 && v<37 && std::abs(u)<30)red++;
   }
   int dark=16-red-white;
   pixels[p]=(24*dark+239*white+212*red)/16;
   pixels[p+1]=(26*dark+238*white+32*red)/16;
   pixels[p+2]=(31*dark+232*white+36*red)/16;
 }
}
inline void dress(FieldData& out,const Roots& roots,const Path& dlc,const std::string& key,
                  const Pose& pose,U slot,bool hair,float bottom,float scale,float top) {
 auto resolve=[&](const std::string& name){
   Path path="DAT/chara";path/=name;
   return !roots.mods.empty() && pt6::exists(roots.mods/path)?pt6::input(roots.mods/path):roots.stock/path;
 };
 const auto model=dlc.empty()?resolve(key+"/"+key+"_acce.mpc"):dlc/("chara_"+key+"_acce.mpc");
 const auto prints=dlc.empty()?resolve("figacce.mpc"):dlc/("DLC_figacce_"+key+".mpc");
 for(bool cap:{false,true}){
   size_t begin=out.vertices.size(),first=out.indices.size(),offset=out.atlas.size();
   U size=cap?128:256;
   try{
     // Both Fedor and Arlovski slots retain incompatible donor caps.
     // Keep the shirt print and the fixed atlas layout even when omitting the hat.
     // Full hair intersects these caps in the ceremony reader only
     // on Condit, Munoz, Henderson and UFC Gomi. Aliases use model keys.
     // Paulo Thiago (087) and Bowles (149) also go bareheaded.
     const bool bareHead=key=="334" || key=="260" || key=="091" || key=="201" ||
                         key=="079" || key=="121" || key=="126" || key=="164" ||
                         key=="087" || key=="149";
     // Presentation only. 343 has no short-sleeve mesh. Use the native 340 shell
     // on his own pose with a dedicated print, never the donor hat or texture.
     const bool melvin=key=="343";
     if(melvin && cap){out.atlas.resize(offset+4*size*size);continue;}
     const auto shell=melvin?resolve("340/340_acce.mpc"):model;
     // The jacket is already part of Rickson gi geometry.
     auto garment=((cap && bareHead) || (!cap && (key=="346" || key=="345" || key=="289")))?Bytes{}:gearPart(shell,"",cap?"h_md.ymx":"ssmd.ymx");
     if(cap && !garment.empty() && inheritedCap(roots,key,garment)) garment.clear();
     if(!garment.empty()){
       auto print=melvin?Bytes{}:gearPart(prints,(cap?"9":"6")+key,cap?"cad.dds":"shd.dds");
       require(melvin || !print.empty(),"missing print");
       View m(garment);require(m.str(0,4)=="JBOY","gear magic");
       mesh(out,m,pose,cap?"cap":"shirt",slot,hair);
       require(out.indices.size()>first,"empty gear");
       for(size_t j=begin;j<out.vertices.size();j++){
         auto& v=out.vertices[j];
         v.x*=scale;v.y=(v.y-bottom)*scale;v.z*=scale;
         require(std::abs(v.x)<55 && v.y>=0 && v.y<222 && std::abs(v.z)<100 &&
                 std::abs(v.u)<128 && std::abs(v.v)<128,"gear bounds");
         // A posed shirt is a separate shell. Give the deltoids room while
         // tapering the extra clearance away at the collar and lower hem.
         if(!cap){
           auto ramp=[](float a,float b,float x){
             float u=std::clamp((x-a)/(b-a),0.f,1.f);return u*u*(3.f-2.f*u);
           };
           float h=v.y/top;
           float sleeve=ramp(12,24,std::abs(v.x))*ramp(.58f,.74f,h);
           float bib=ramp(.47f,.57f,h)*(1-ramp(.78f,.86f,h));
           v.x+=std::copysign(1.4f*sleeve,v.x);
           v.y+=.65f*sleeve;
           if(key=="340" || key=="341"){
             // Clear the high trapezius without lifting the hem or sleeve cuffs.
             float collar=ramp(.715f,.835f,h)*(1-ramp(19,29,std::abs(v.x)));
             v.y+=4.35f*collar;
             v.z+=.55f*collar*ramp(-3,6,v.z);
           }
           if(melvin){
             const float upper=ramp(.715f,.82f,h);
             v.y+=1.65f*upper*(1-ramp(12,25,std::abs(v.x)));
             v.z+=1.25f*upper*ramp(-1,6,v.z);
             // Room for the rear deltoid down to the sleeve edge.
             v.z+=.75f*sleeve*(2*ramp(-6,6,v.z)-1);
           }
           v.z+=ramp(-6,4,v.z)*.95f*(bib+sleeve);
         }
         v.normal|=U(top+.5f)<<24;
       }
       if(melvin)melvinPrint(out.atlas);else texture(print,size,out.atlas);
       out.gear[slot]|=cap?2:1;
     }
   }catch(const std::exception&){
     out.vertices.resize(begin);out.indices.resize(first);out.atlas.resize(offset);
     out.failed[slot]|=cap?2:1;
   }
   out.atlas.resize(offset+4*size*size);
 }
}
// Bake broad, soft visibility in the posed mesh. Only the current slot casts.
inline void visibility(FieldData& out,size_t begin,size_t first) {
 constexpr int W=256,H=448;
 struct Point{float x,y,z;};
 std::vector<Point> screen(out.vertices.size()-begin);
 std::vector<float> depth(W*H),shade(screen.size());
 for(float side:{-.62f,-.19f,.38f}){
   std::fill(depth.begin(),depth.end(),-1000.f);
   Vec light=Vec{side,1.,.83}.unit(),right=Y.cross(light).unit(),up=light.cross(right);
   for(size_t j=0;j<screen.size();++j){
     auto& v=out.vertices[begin+j];Vec p{v.x,v.y-100.,v.z};
     screen[j]={128.f+2*float(p.dot(right)),224.f+2*float(p.dot(up)),float(p.dot(light))};
   }
   for(size_t j=first;j+2<out.indices.size();j+=3){
     auto a=screen[out.indices[j]-begin],b=screen[out.indices[j+1]-begin],c=screen[out.indices[j+2]-begin];
     float bx=b.x-a.x,by=b.y-a.y,cx=c.x-a.x,cy=c.y-a.y,d=bx*cy-by*cx;
     if(std::abs(d)<.0001f)continue;
     int x0=std::max(0,int(std::min({a.x,b.x,c.x}))),x1=std::min(W-1,int(std::max({a.x,b.x,c.x})));
     int y0=std::max(0,int(std::min({a.y,b.y,c.y}))),y1=std::min(H-1,int(std::max({a.y,b.y,c.y})));
     for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){
       float u=((x-a.x)*cy-(y-a.y)*cx)/d,v=((y-a.y)*bx-(x-a.x)*by)/d;
       if(u>=0 && v>=0 && u+v<=1){
         auto& z=depth[y*W+x];z=std::max(z,a.z+u*(b.z-a.z)+v*(c.z-a.z));
       }
     }
   }
   for(size_t j=0;j<screen.size();j++){
     auto p=screen[j];int u=int(p.x+.5f),v=int(p.y+.5f);
     if(u<1||u>=W-1||v<1||v>=H-1)continue;
     for(int y=v-1;y<=v+1;y++)for(int x=u-1;x<=u+1;x++)
       shade[j]+=std::clamp((depth[y*W+x]-p.z-.68f)/1.6f,0.f,1.f)/27.f;
   }
 }
 for(size_t j=0;j<shade.size();j++)out.vertices[begin+j].slot|=U(shade[j]*255.f+.5f)<<8;
}
// This LOD is specific to the approved classic two-sided strip layout.
// Verify the exact bytes consumed. A missing, modern or revised file leaves
// the existing PAC hair in place. No access to live gameplay kit lanes.
inline bool classicHash(View data,const char* hash){
 BCRYPT_ALG_HANDLE alg{};
 if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
 B digest[32];
 auto result=BCryptHash(alg,nullptr,0,const_cast<B*>(data.p),U(data.n),digest,sizeof digest);
 BCryptCloseAlgorithmProvider(alg,0);
 if(result<0)return false;
 constexpr char hex[]="0123456789abcdef";
 for(U i=0;i<32;i++)if(hex[digest[i]>>4]!=hash[2*i] || hex[digest[i]&15]!=hash[2*i+1])return false;
 return true;
}
inline Bytes classicFile(const Path& file,U size,const char* hash){
 std::ifstream in(pt6::input(file),std::ios::binary|std::ios::ate);
 require(in.tellg()==size,"groom size");
 Bytes b(size);in.seekg(0);
 require(in.read((char*)b.data(),size) && classicHash(b,hash),"groom pin");
 return b;
}
// Append after attire and all 16 bodies. Budget the entire optional layer
// before allocating. The PAC already includes the first 1,854 vertices.
inline U strands(FieldData& out,const Roots& roots,U slot){
 if(slot>=16)return 0;
 auto& h=out.heads[slot];
 if(!h.id || out.atlas.size()<(slot+1)*7012352u || roots.mods.empty() || (out.gear[slot]&2))return 0;
 size_t start=out.vertices.size(),first=out.indices.size();
 constexpr U locks=1443+1360+268, nv=1443*6+1360*18+268*10, ni=3*nv-6*locks;
 if(start+nv>650000 || first+ni>2400000 ||
    (start+nv)*32+(first+ni)*4+out.atlas.size()>(144u<<20)-256)return 0;
 try{
   auto dir=roots.mods/"DAT/chara"/std::to_string(h.id)/"pc"/std::to_string(h.kit);
   auto vb=classicFile(dir/"finish.vb",16408448,"00eebc5e5c40255692d0487a64da2ffc9ce4fc53b31dcee83a02f440624950f5");
   auto ib=classicFile(dir/"sweep.ib",2800472,"2eb00cee8fab4794000eda15dabf692736778772f223b85a3865db235d3067ea");
   View v(vb),idx(ib);
   auto pos=[&](U j){
     float p[3];std::memcpy(p,v.cut(j*56,12).p,12);return Vec{p[0],p[1],p[2]};
   };
   U base=1854,off=32496;
   for(U strip=0;strip<14219;strip++){
     U n=2;
     while(n<32 && idx.le((off+1+n)*4)==base+n)++n;
     require(n==14 || n==18 || n==24 || n==32,"classic strip");
     // Each of 680 sweep guides has seven layers. Keep a broad lock
     // and a fine tip per guide, with more sections than short fuzz.
     // One winding suffices because the ceremony PSO disables culling.
     const U layer=n==32?(strip-8655)%7:0;
     const bool keep=n==32?(layer==1 || layer==5):strip%(n==14?6:3)==0;
     if(keep){
       const U steps=n==32?8:n==14?2:4;
       for(U t=0;t<=steps;t++){
         U j=base+2*((t*(n/2-1)+steps/2)/steps);
         Vec a=pos(j),b=pos(j+1),mid=(a+b)*.5;
         for(U side=0;side<2;side++){
           U k=j+side,packed=v.le(k*56+40);
           Vec normal{double(int32_t(packed<<22)>>22)/511.,
                      double(int32_t(packed<<11)>>21)/1023.,double(int32_t(packed)>>21)/1023.};
           U half=v.le(k*56+52)&65535;
           float tone=std::bit_cast<float>((half<<13)+(112u<<23));
           const double width=n==32?(layer==1?1.60:1.45):n==14?2.45:1.8;
           Vec p=mid+((side?b:a)-mid)*width;
           emit(out,slot,8,h.pose*p,h.pose.r*normal,h.raised*p,h.rest*p,float(side),tone);
           auto& q=out.vertices.back();
           q.x*=h.scale;q.y=(q.y-h.bottom)*h.scale;q.z*=h.scale;q.normal|=h.height<<24;
           require(std::abs(q.x)<55 && q.y>=0 && q.y<222 && std::abs(q.z)<100 && tone>0 && tone<1,"strand bounds");
         }
         if(t){U i=U(out.vertices.size())-4;out.indices.insert(out.indices.end(),{i,i+1,i+2,i+2,i+1,i+3});}
       }
     }
     base+=n;off+=2*n+6;
   }
   require(base==293008 && off==700118 && out.vertices.size()==start+nv && out.indices.size()==first+ni,"groom layout");
   // Only after successful submission preparation, apply the classic
   // mode12 underlayer tint to this slot's own PAC hair, preserving alpha.
   const size_t hair=size_t(slot)*7012352+4456448;
   for(size_t i=hair;i<hair+128*128*4;i+=4){
     out.atlas[i]=B(out.atlas[i]*.55f+.5f);
     out.atlas[i+1]=B(out.atlas[i+1]*.56f+.5f);
     out.atlas[i+2]=B(out.atlas[i+2]*.59f+.5f);
   }
   return locks;
 }catch(const std::exception&){
   out.vertices.resize(start);out.indices.resize(first);return 0;
 }
}
inline void add(FieldData& out,const Roots& roots,const std::vector<float>& height,U slot,U id,U kit=0){
 // Read the presentation model only. Field IDs, labels and bracket remain native.
 require(slot<16 && id,"record");
 if(id>=1000 && id<1200){
   auto bytes=roots.read("DAT/static_x.mpc");View d(bytes);
   U model=0;
   for(U i=0;i<d.be(0)/40;i++){
     size_t k=d.be(8)+i*40;
     if(d.at(k)!=255 || d.str(k+4,32)!="plpm")continue;
     auto table=d.cut(size_t(d.be(12))+d.be(k+36),(d.be(k)&0xffffff)*32);
     U n=table.be(0);require(n<=4096 && table.n>=16+n*276,"roster size");
     for(U row=0;row<n;row++){
       size_t r=16+row*276;
       if(table.half(r)==id){model=table.half(r+4);break;}
     }
     break;
   }
   require(model && model<1000,"alternate model");
   id=model;
 }
 require(id<1000 || (id>=1300 && id<=1314),"record");
 auto k=std::to_string(id+1000).substr(1);
 Path dlc;
 Bytes raw;
 if(id>=1300){
   // Same ordered ID-to-look mapping as the DLC menu pack, including the 174/175 gap.
   static constexpr U looks[]={173,176,177,178,179,180,181,182,183,184,185,186,187,188,189};
   k=std::to_string(looks[id-1300]);
   require(!roots.user.empty(),"missing DLC root");
   const auto marker="PlayerParamDLC"+std::to_string(id)+".bin";
   const auto pac="chara_"+k+".pac";
   for(const auto& dir:std::filesystem::directory_iterator(roots.user/"0000000000000000/5451087D/00000002")){
     if(!dir.is_directory() || !std::filesystem::is_regular_file(dir.path()/marker) ||
        !std::filesystem::is_regular_file(dir.path()/pac)) continue;
     require(raw.empty(),"ambiguous DLC");
     dlc=dir.path();
     raw=Roots{{},dir.path(),{}}.read(pac);
   }
   require(!raw.empty(),"missing DLC model");
 }else raw=roots.read("DAT/chara/"+k+"/"+k+".pac");
 auto entries=View(raw).entries();
 size_t begin=out.vertices.size(),first=out.indices.size();
 bool hair=false;
 Pose pose;
 const auto looks=bodyLooks(roots,id,kit);
 for(std::string suffix:{"","_s","_g","_t","_e"}){
   auto it=entries.find(k+suffix);
   if(it==entries.end() && (suffix=="_t"||suffix=="_e"))continue;
   require(it!=entries.end(),"missing model");
   auto bytes=it->second.unpack();View m(bytes);require(m.str(0,4)=="JBOY","model magic");
   if(suffix.empty())pose=stance(skeleton(m),slot);
   mesh(out,m,pose,suffix,slot,hair,(suffix.empty() || (suffix=="_t" && (id==335 || id==340 || id==280)))?id:0,kit,looks);
 }
 require(out.indices.size()>first,"empty model");
 float bottom=1000,top=0,scale=id<height.size()?height[id]:1;
 for(size_t i=begin;i<out.vertices.size();i++)bottom=std::min(bottom,out.vertices[i].y);
 for(size_t i=begin;i<out.vertices.size();i++){
   auto& v=out.vertices[i];v.x*=scale;v.y=(v.y-bottom)*scale;v.z*=scale;top=std::max(top,v.y);
   require(std::abs(v.x)<55 && v.y>=0 && v.y<222 && std::abs(v.z)<100 && std::abs(v.u)<128 && std::abs(v.v)<128,"posed bounds");
 }
 require(top>145,"height");
 auto& head=out.heads[slot];
 if(head.id){
   head.bottom=bottom;head.scale=scale;head.height=U(top+.5f);
   // Bind only the PAC that supplied these actual posed vertices.
   if(!classicHash(raw,head.id==340?"e0fac0c902b839637a02b1930b571c48ffa10b6799e309d3604461dac4a1c46f":
                                   "74720b8b783cea2668e63b9c782f537e54e70f9165295115cf5407a4b277fa50"))head.id=0;
 }
 // Store standing height in the unused byte above the three normal channels.
 for(size_t i=begin;i<out.vertices.size();++i)out.vertices[i].normal|=U(top+.5f)<<24;
 auto all=entries.at("all").unpack();auto tex=View(all).entries();
 U size=1024;
 for(std::string key:{"skin","trunks_c","hair_00","eye"}){
   auto it=tex.find(k+"_"+key);
   if(kit && key=="trunks_c"){
     auto alt=tex.find(k+"_trunks_c"+std::to_string(kit+1));
     if(alt!=tex.end())it=alt;
   }
   if(key=="hair_00"&&hair&&it==tex.end()){
     it=std::find_if(tex.begin(),tex.end(),[&](auto& e){return e.first.starts_with(k+"_hair")&&!e.first.ends_with("_n");});
   }
   if(key=="hair_00"&&!hair)out.atlas.resize(out.atlas.size()+size*size*4);
   else {require(it!=tex.end(),"missing texture");auto bytes=it->second.unpack();texture(bytes,size,out.atlas);}
   size=size==1024?256:128;
 }
 dress(out,roots,dlc,k,pose,slot,hair,bottom,scale,top);
 // Preserve the native DXT5 normal channels. Store surface response in unused skin alpha.
 const size_t base=size_t(slot)*7012352u;
 require(out.atlas.size()==base+4915200u,"base atlas");
 visibility(out,begin,first);
 Bytes detail;
 try {
   auto n=tex.find(k+"_skin_n");
   if(n!=tex.end()){
     auto rawNormal=n->second.unpack();
     texture(rawNormal,1024,detail);
     out.hasDetail[slot]=true;
   }
 }catch(const std::exception&){detail.clear();}
 out.atlas.resize(base+7012352u,128);
 for(size_t i=0;i<1024*1024;i++){
   // Skin color, gloss and tangent-space normals use the same uniform 1024 atlas.
   out.atlas[base+4*i+3]=detail.empty()?24:detail[4*i];
   if(!detail.empty()){
     out.atlas[base+4915200+2*i]=detail[4*i+3];
     out.atlas[base+4915201+2*i]=detail[4*i+1];
   }
 }

}
} // gp_reader
