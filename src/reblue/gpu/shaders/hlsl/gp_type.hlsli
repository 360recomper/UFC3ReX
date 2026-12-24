// Cut block lettering for the scoreboard and TV key. The 10 x 15 cap grid
// keeps a solid vertical stem at the smaller fighter-card size.
float gpBox(float2 p, float2 r) {
    float2 d=abs(p)-r;
    return max(d.x,d.y);
}
float gpCut(float2 p,float2 r,float bevel){
    float2 d=abs(p)-r;
    return max(max(d.x,d.y),(d.x+d.y+bevel)*.7071);
}
float gpGlyph(float2 p,uint c) {
    float x=p.x,y=p.y,u=abs(x),v=abs(y);
    float b=gpBox(p,float2(5,7.5));
    float o=gpCut(p,float2(5,7.5),1.64);
    float rim=max(o,-gpCut(p,float2(1.92,4.76),.45));
    float l=x+1.95,r=1.95-x,mid=v-1.34,rails=4.77-v;
    float leftBar=max(b,l);
    float rightBar=max(b,r);
    float2 bowl=p-float2(0,-2.86);
    float top=max(gpCut(bowl,float2(5,4.64),1.48),-gpCut(bowl,float2(1.92,1.98),.33));
    float s=max(o,min(rails,min(mid,min(max(l,y),max(r,-y)))));
    switch(c){
      case 65: return max(b,min(min(abs(u-(2.61+.14*y))-1.55,max(y+5.4,u-2.8)), max(abs(y-2.31)-1.25,u-2.9)));
      case 66: return min(leftBar,max(gpCut(float2(x,v-3.74),float2(5,3.76),1.52),-gpCut(float2(x,v-3.10),float2(1.89,1.65),.34)));
      case 67: return max(rim,min(2.63-v,x));
      case 68: return min(leftBar,rim);
      case 69: return max(b,min(l,min(rails,max(mid,x-3.4))));
      case 70: return max(b,min(l,min(y+4.73,max(mid,x-3.58))));
      case 71: return min(max(rim,min(min(y+2.5,-.26-y),x)),max(abs(y-.67)-1.25,abs(x-2.48)-2.5));
      case 72: return max(b,min(1.96-u,mid));
      case 73: return max(b,min(u-1.6,max(rails,u-3.56)));
      case 74: return max(o,min(r,min(4.75-y,max(l,.94-y))));
      case 75: return max(b,min(l,min(max(abs(x+.62*y+1)-1.76,y-.45),max(abs(x-.57*y+1)-1.89,-y-1.88))));
      case 76: return max(b,min(l,4.69-y));
      case 77: return max(b,min(2.34-u,max(abs(u-.48+.33*y)-1.39,y-2.44)));
      case 78: return max(b,min(2.16-u,abs(x-.474*y)-1.48));
      case 79: case 48:return rim;
      case 80: return min(leftBar,top);
      case 81: return min(rim,gpBox(float2(x-.81*y+1.18,y-5.95),float2(1.7,2.03)));
      case 82: return min(min(leftBar,top),max(b,max(abs(x-.45*y-.73)-1.64,-y)));
      case 83: case 53:return s;
      case 84: return max(b,min(y+4.61,u-1.565));
      case 85: return max(o,min(1.96-u,4.74-y));
      case 86: return max(b,abs(u-2.39+.196*y)-1.54);
      case 87: return max(b,min(2.34-u,max(abs(u-.48-.33*y)-1.35,-y-2.44)));
      case 88: return max(b,abs(u-.5*v)-1.69);
      case 89: return max(b,min(max(abs(u+.48*y-.23)-1.57,y),max(u-1.53,-.48-y)));
      case 90: return max(b,min(rails,abs(x+.59*y)-1.78));
      case 49: return max(b,min(u-1.65,max(abs(x+1.6)-2.1,abs(y+5.1)-1.44)));
      case 50: return max(o,min(rails,min(mid,min(max(r,y),max(l,-y)))));
      case 51: return max(o,min(r,min(rails,max(mid,-x-2.1))));
      case 52: return max(b,min(r,min(abs(y-1.38)-1.42,max(l,y))));
      case 54: return min(s,leftBar);
      case 55: return max(b,min(y+4.8,abs(x+.375*y-.69)-1.54));
      case 56: return min(rim,max(mid,u-3.12));
      case 57: return min(s,rightBar);
      case 45: return gpBox(p,float2(3.7,1.29));
      case 39: return gpBox(p+float2(0,5.38),float2(1.48,2.12));
      default:return 20;
    }
}
float gpTextHalf(uint n,float w,float h){return min(w,n*.362*h);}
float gpType(float2 p,uint4 label,float halfWidth,float height,float slant) {
    uint n=min(15u,label.w>>24);
    if(!n || abs(p.y)>height*.55)return 0;
    float stride=2*gpTextHalf(n,halfWidth,height)/n;
    float x=(p.x+slant*p.y)/stride+.5*n;
    if(x<0 || x>=n)return 0;
    uint i=uint(x);
    uint c=(label[i/4]>>((i%4)*8))&255;
    float2 q=float2((frac(x)-.5)*11.78,p.y*15./height);
    return saturate(.5-gpGlyph(q,c)*min(stride/11.78,height/15.)*1.12);
}
