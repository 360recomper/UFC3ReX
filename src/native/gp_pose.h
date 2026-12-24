#pragma once
#include "gp_reader.h"
namespace gp_reader {
struct Vec {
 double x=0,y=0,z=0;
 Vec operator+(Vec v)const{return {x+v.x,y+v.y,z+v.z};}
 Vec operator-(Vec v)const{return {x-v.x,y-v.y,z-v.z};}
 Vec operator*(double a)const{return {x*a,y*a,z*a};}
 double dot(Vec v)const{return x*v.x+y*v.y+z*v.z;}
 Vec cross(Vec v)const{return {y*v.z-z*v.y,z*v.x-x*v.z,x*v.y-y*v.x};}
 Vec unit()const{return *this*(1/std::max(1.e-8,std::sqrt(dot(*this))));}
};
inline Vec xyz(View d,size_t k){return {d.f(k),d.f(k+4),d.f(k+8)};}
struct Mat {
 Vec x{1,0,0},y{0,1,0},z{0,0,1};
 Vec operator*(Vec v)const{return x*v.x+y*v.y+z*v.z;}
 Mat operator*(Mat m)const{return {*this*m.x,*this*m.y,*this*m.z};}
 Mat transpose()const{return {{x.x,y.x,z.x},{x.y,y.y,z.y},{x.z,y.z,z.z}};}
};
struct Transform {
 Mat r;Vec p;
 Vec operator*(Vec v)const{return p+r*v;}
 Transform operator*(Transform q)const{return {r*q.r,*this*q.p};}
 Transform inv()const{auto t=r.transpose();return {t,t*(p*-1)};}
};
constexpr Vec X{1,0,0},Y{0,1,0},Z{0,0,1};
constexpr double rad=.017453292519943295;
inline Mat rotate(Vec v,double theta){
 v=v.unit();double c=std::cos(theta),s=std::sin(theta);
 auto turn=[&](Vec a){return a*c+v.cross(a)*s+v*((1-c)*v.dot(a));};
 return {turn(X),turn(Y),turn(Z)};
}
inline Mat aim(Vec a,Vec b){
 a=a.unit();b=b.unit();auto v=a.cross(b);
 if(v.dot(v)<1.e-14)return {};
 return rotate(v,std::acos(std::clamp(a.dot(b),-1.,1.)));
}
inline Mat frame(Vec a,Vec b){
 a=a.unit();Vec n=a.cross(b).unit();return {a,n,a.cross(n)};
}
struct Joint {std::string name;int parent;Transform rest;};
inline std::vector<Joint> skeleton(View m){
 std::vector<Joint> bones;U count=m.be(32);require(count<=2048);
 for(U i=0;i<count;i++){
   size_t k=8ull+m.be(40)+80*i;
   int parent=int(m.be(k+48));require(parent<int(i),"bone parent");
   Vec e=xyz(m,k+32);
   Transform t{rotate(Z,e.z)*rotate(Y,e.y)*rotate(X,e.x),xyz(m,k+16)};
   bones.push_back({m.str(k),parent,parent<0?t:bones[parent].rest*t});
 }
 return bones;
}
using Pose=std::map<std::string,Mat>;
inline Pose stance(const std::vector<Joint>& bones,U slot){
 std::map<std::string,Vec> joints;
 for(auto& b:bones)joints[b.name]=b.rest.p;
 struct Arm{Vec up,fore;double grip;};
 static constexpr Arm arms[]={
  {{.34,.97,.05},{.048,.97,-.18},.79},{{.36,.96,.05},{.015,.92,-.31},.88},
  {{.30,.93,-.13},{-.03,.89,-.44},.80},{{.31,.95,-.04},{-.08,.84,-.47},.75},
  {{.37,.94,.08},{.04,.96,-.25},.82},{{.33,.96,-.02},{-.15,.87,-.43},.78},
  {{.34,.94,-.11},{-.06,.92,-.34},.72},{{.37,.92,.06},{-.12,.94,-.26},.81}};
 struct Look{int left,right;double yaw,twist,chin,tilt;};
 static constexpr Look looks[]={{3,4,11,6,6,-2},{0,1,-5,-4,0,2},{6,2,-8,-6,3,-2},{7,6,9,4,4,1},
  {1,0,7,4,-2,-1},{0,5,-10,-4,-2,1},{4,3,-12,-6,6,2},{2,1,4,3,1,-2}};
 auto [left,right,yaw,twist,chin,tilt]=looks[slot%8];
 if(slot>=8){std::swap(left,right);yaw=-yaw;twist=-twist;tilt=-tilt;}
 Pose pose{{"Bip",rotate(Y,yaw*rad)},{"Bip Spine",rotate(Y,twist*.46*rad)},
  {"Bip Spine1",rotate(Y,twist*.54*rad)},
  {"Bip Neck",rotate(X,.48*chin*rad)*rotate(Y,-.45*(yaw+twist)*rad)},
  {"Bip Head",rotate(Z,tilt*rad)*rotate(X,.52*chin*rad)*rotate(Y,-.43*(yaw+twist)*rad)}};
 for(double s:{1.,-1.}){
   std::string prefix=s>0?"Bip L ":"Bip R ";
   auto joint=[&](std::string n){return joints.at(prefix+n);};
   auto [u,f,grip]=arms[s>0?left:right];u.x*=s;f.x*=s;
   Vec sh=joint("UpperArm"),el=joint("Forearm"),wrist=joint("Hand");
   Mat upper=aim(el-sh,u),fore=aim(wrist-el,upper.transpose()*f);
   pose[prefix+"UpperArm"]=upper;pose[prefix+"Forearm"]=fore;
   Vec hip=joint("Thigh"),leg=joint("Foot")-hip;
   double desired=(s*(std::abs(yaw)>=9?21:19)-hip.x)/std::hypot(leg.x,leg.y);
   double turn=std::atan2(leg.x,leg.y)-std::asin(std::clamp(desired,-.5,.5));
   require(std::abs(turn)<30*rad,"leg stance");
   pose[prefix+"Thigh"]=rotate(Z,turn);pose[prefix+"Foot"]=rotate(Y,(-yaw*.38-s*4)*rad)*rotate(Z,-turn);
   if(!joints.count(prefix+"Finger4"))continue;
   Vec along=((joint("Finger2")+joint("Finger3"))*.5-wrist).unit();
   Vec axis=(joint("Finger1")-joint("Finger4")).unit();
   Vec palm=(along.cross(axis)*s).unit();
   Vec direction=f.y<0?Vec{-.5*s,.12,1}:Vec{-.88*s,0,.81};
   Vec hand=f.unit()*.74+(f.y<0?Vec{-.12*s,-1,-.14}:Y).unit()*.26;
   pose[prefix+"Hand"]=(upper*fore).transpose()*frame(hand,direction)*frame(along,palm).transpose();
   Vec bend=along.cross(palm).unit();
   for(int k=1;k<=4;k++){
     std::string n="Finger"+std::to_string(k);
     if(!joints.count(prefix+n+"1"))continue;
     Vec finger=(joint(n+"1")-joint(n)).unit();
     pose[prefix+n]=rotate(bend,grip*(60+k*2)*rad)*aim(finger,along*.84+finger*.16);
     pose[prefix+n+"1"]=rotate(bend,81*grip*rad);
     pose[prefix+n+"2"]=rotate(bend,46*grip*rad);
   }
   if(joints.count(prefix+"Finger01")){
     Vec thumb=(joint("Finger01")-joint("Finger0")).unit(),tip=(along*.76+palm*.61+axis*.22).unit();
     double curl=.5+.5*grip;
     pose[prefix+"Finger0"]=aim(thumb,thumb*(1-curl)+tip*curl);
     pose[prefix+"Finger01"]=rotate(tip.cross(axis*-1),43*grip*rad);
     pose[prefix+"Finger02"]=rotate(tip.cross(axis*-1),28*grip*rad);
   }
 }
 return pose;
}
inline std::vector<Transform> skin(const std::vector<Joint>& bones,const Pose& pose){
 std::vector<Transform> result;
 for(auto& b:bones){
   Transform t=b.parent<0?Transform{}:result[b.parent];
   auto it=pose.find(b.name);
   if(it!=pose.end()){
     t.r=t.r*it->second;
     t.p=(b.parent<0?b.rest.p:result[b.parent]*b.rest.p)-t.r*b.rest.p;
   }
   result.push_back(t);
 }
 return result;
}
} // gp_reader
