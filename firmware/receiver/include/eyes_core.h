#pragma once
// "Robot glow" eyes for the jar creature: drawing and behaviour, no hardware access.
// Each eye is one glowing rounded shape on black with two small highlight dots. Black lids
// cut into it to make expressions. Drawn on two GC9A01 displays; one works too.
#include <stdint.h>
#include <math.h>
#include <string.h>

// Fast floating point for the eye code only (no NaN or errno handling, inlined maths). The
// listening code included before this header is compiled normally.
#if defined(__GNUC__)&&!defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize("O3","fast-math")
#endif
namespace eye {
constexpr int Size=240;              // GC9A01: 240 x 240 pixels
constexpr int Left=0,Right=1;        // as seen by the viewer, looking at the jar

// ---------- look: tune these on the real displays ----------
struct Look {
  float w=62,h=74,r=36;              // half-width, half-height, corner radius of the shape (px)
  float glow=12,glowGain=.35f;       // halo outside the shape: width and strength
  uint8_t cr=40,cg=215,cb=255;       // normal colour
  uint8_t ar=255,ag=36,ab=28;        // angry and alarm colour
  float hl1x=-24,hl1y=-34,hl1r=11;   // highlight dots, relative to the shape centre
  float hl2x=-6,hl2y=-44,hl2r=5;
  float lookDx=40;                   // sideways shift for "look left/right"
  float ringR=112,ringW=8;           // alarm ring around the screen edge
  // Eyebrows: a glowing bar above each eye. Off in the plain look.
  bool brows=false;
  float browHalf=44,browR=7,browGap=20;  // half-length, half-thickness, gap above the eye
  float eyeDy=0;                     // whole face moved down to make room for the brows
};
// Look with eyebrows: a slightly smaller eye, moved down, so the brows fit on the round screen.
inline Look browLook(){
  Look L;L.brows=true;L.w=56;L.h=64;L.r=31;L.eyeDy=14;
  L.hl1x=-21;L.hl1y=-29;L.hl1r=10;L.hl2x=-5;L.hl2y=-38;L.hl2r=5;
  return L;
}

// ---------- pose: everything that animates ----------
struct Pose {
  float dx=0,dy=0;     // shape offset from the screen centre
  float sx=1,sy=1;     // shape scale
  float top=0;         // upper lid, 0 open .. 1 closed
  float bottom=0;      // lower lid, 0 open .. 1 closed
  float tilt=0;        // upper lid slant, + = inner corner lower (angry)
  float smile=0;       // happy: round dome cut from below, 0..1
  float red=0;         // 0 normal colour .. 1 red
  float bright=1;      // brightness 0..1
  float ring=0;        // alarm ring 0..1
  float browY=0;       // eyebrow height offset, + = lower
  float browTilt=0;    // eyebrow slant, + = inner end lower (angry), - = inner end higher (sad)
};
inline float lerp(float a,float b,float t){return a+(b-a)*t;}
inline Pose lerp(const Pose& a,const Pose& b,float t){
  Pose p;p.dx=lerp(a.dx,b.dx,t);p.dy=lerp(a.dy,b.dy,t);p.sx=lerp(a.sx,b.sx,t);p.sy=lerp(a.sy,b.sy,t);
  p.top=lerp(a.top,b.top,t);p.bottom=lerp(a.bottom,b.bottom,t);p.tilt=lerp(a.tilt,b.tilt,t);
  p.smile=lerp(a.smile,b.smile,t);p.red=lerp(a.red,b.red,t);p.bright=lerp(a.bright,b.bright,t);p.ring=lerp(a.ring,b.ring,t);
  p.browY=lerp(a.browY,b.browY,t);p.browTilt=lerp(a.browTilt,b.browTilt,t);
  return p;
}
inline bool same(const Pose& a,const Pose& b){
  const float* x=&a.dx;const float* y=&b.dx;
  for(unsigned i=0;i<sizeof(Pose)/sizeof(float);++i)if(fabsf(x[i]-y[i])>.004f)return false;
  return true;
}
inline float clamp01(float v){return v<0?0:v>1?1:v;}
inline uint16_t rgb565(float r,float g,float b){
  auto c=[](float v){return v<0?0u:v>255?255u:unsigned(v);};
  return uint16_t(((c(r)>>3)<<11)|((c(g)>>2)<<5)|(c(b)>>3));
}

// Halo strength table: the halo is drawn out to HaloSpan glow widths from the shape.
constexpr float HaloSpan=3;constexpr int HaloSteps=48;

// Draws one pose. Everything constant for the pose is prepared once, so most pixels cost a
// few multiplications; square roots only at rounded corners, highlight edges and the dome.
class Painter {
 public:
  Painter(const Pose& p,const Look& L,int side):p_(p),L_(L){
    cx_=Size*.5f+p.dx;cy_=Size*.5f+L.eyeDy+p.dy;isx_=1/p.sx;isy_=1/p.sy;smin_=fminf(p.sx,p.sy);
    ax_=L.w-L.r;ay_=L.h-L.r;
    // Lids travel over the whole shape including its halo (H), so an open lid cuts nothing.
    // The left eye's inner corner is on its right (+u).
    const float inner=side==Left?1.f:-1.f,H=L.h+HaloSpan*L.glow;
    topBase_=-H+2*H*p.top;tiltK_=p.tilt*L.h*.6f*inner/L.w;botEdge_=H-2*H*p.bottom;
    // Happy: a wide, flat black dome rises from below and leaves an arched band at the top.
    smile_=p.smile>.001f;sr_=L.w*2.1f;scy_=L.h*.05f+sr_+(1-p.smile)*2*H;   // wide, flat dome; top near the eye centre
    const float b=p.bright;cR_=lerp(L.cr,L.ar,p.red)*b;cG_=lerp(L.cg,L.ag,p.red)*b;cB_=lerp(L.cb,L.ab,p.red)*b;hw_=255*b;
    haloEnd_=HaloSpan*L.glow;haloScale_=HaloSteps/haloEnd_;
    for(int i=0;i<HaloSteps;++i)halo_[i]=L.glowGain*expf(-(i+.5f)/haloScale_/L.glow);
    brows_=L.brows;bcy_=cy_-(L.h*p.sy+L.browGap)+p.browY;browHalf_=L.browHalf;   // brows keep their size when the eye grows
    const float a=p.browTilt*inner;bc_=cosf(a);bs_=sinf(a);
    // Screen areas where anything can be lit, so rows and pixels outside them cost nothing.
    const float bm=browHalf_*fabsf(bs_)+L.browR+haloEnd_+1;
    browY0_=bcy_-bm;browY1_=bcy_+bm;browX_=browHalf_+L.browR+haloEnd_+1;
    eyeY_=(ay_+L.r)*p.sy+haloEnd_+1;eyeX_=(ax_+L.r)*p.sx+haloEnd_+1;
  }
  uint16_t pixel(int x,int y)const{
    const float px=x+.5f,py=y+.5f;
    float R=0,G=0,B=0;
    const float u=(px-cx_)*isx_,v=(py-cy_)*isy_;
    const float qx=fabsf(u)-ax_,qy=fabsf(v)-ay_;
    const float d=((qx>0&&qy>0)?sqrtf(qx*qx+qy*qy):(qx>qy?qx:qy))*smin_-L_.r*smin_;  // signed distance, px
    if(d<haloEnd_){
      const float inside=clamp01(.5f-d);
      float I=inside;if(d>0)I+=(1-I)*halo_[int(d*haloScale_)];
      const float ct=clamp01((topBase_+tiltK_*u-v)*p_.sy+.5f),cb=clamp01((v-botEdge_)*p_.sy+.5f);
      float cs=0;
      if(smile_){const float dv=v-scy_,s2=u*u+dv*dv,lo=sr_-1,hi=sr_+1;
        cs=s2<lo*lo?1.f:s2>hi*hi?0.f:clamp01((sr_-sqrtf(s2))*p_.sy+.5f);}
      const float open=(1-ct)*(1-cb)*(1-cs);
      if(open>0){
        float hl=0;
        if(inside>0){hl=fmaxf(dot(u,v,L_.hl1x,L_.hl1y,L_.hl1r),dot(u,v,L_.hl2x,L_.hl2y,L_.hl2r))*inside;}
        I*=open;hl*=open;
        R=cR_*I+hw_*hl;G=cG_*I+hw_*hl;B=cB_*I+hw_*hl;
      }
    }
    // Eyebrows are drawn over the lids, so they stay visible while the eye blinks.
    if(brows_&&py>browY0_&&py<browY1_){
      const float dx=px-cx_,dy=py-bcy_,rx=dx*bc_+dy*bs_,ry=-dx*bs_+dy*bc_,qx=fabsf(rx)-browHalf_;
      const float d=(qx>0?sqrtf(qx*qx+ry*ry):fabsf(ry))-L_.browR;
      if(d<haloEnd_){float I=clamp01(.5f-d);if(d>0)I+=(1-I)*halo_[int(d*haloScale_)];
        R=fmaxf(R,cR_*I);G=fmaxf(G,cG_*I);B=fmaxf(B,cB_*I);}
    }
    if(p_.ring>0){
      const float rx=px-Size*.5f,ry=py-Size*.5f,r2=rx*rx+ry*ry,lo=L_.ringR-L_.ringW*.5f-1,hi=L_.ringR+L_.ringW*.5f+1;
      if(r2>lo*lo&&r2<hi*hi){const float ra=clamp01(L_.ringW*.5f-fabsf(sqrtf(r2)-L_.ringR)+.5f)*p_.ring;
        R=lerp(R,L_.ar,ra);G=lerp(G,L_.ag,ra);B=lerp(B,L_.ab,ra);}
    }
    return rgb565(R,G,B);
  }
  // One row segment. A row wholly under a straight lid is black without per-pixel work.
  void row(int y,int x0,int w,uint16_t* out)const{
    const float py=y+.5f;
    const bool browRow=brows_&&py>browY0_&&py<browY1_;
    bool eyeRow=fabsf(py-cy_)<eyeY_;
    // A row wholly under a straight lid has no lit eye pixels.
    if(eyeRow&&tiltK_==0){const float v=(py-cy_)*isy_;if((topBase_-v)*p_.sy>=.5f||(v-botEdge_)*p_.sy>=.5f)eyeRow=false;}
    if(p_.ring>0){for(int i=0;i<w;++i)out[i]=pixel(x0+i,y);return;}
    if(!eyeRow&&!browRow){for(int i=0;i<w;++i)out[i]=0;return;}
    const float reach=eyeRow&&browRow?fmaxf(eyeX_,browX_):eyeRow?eyeX_:browX_;
    const int lo=int(floorf(cx_-reach)),hi=int(ceilf(cx_+reach));
    // Plain inside of the eye: in the straight middle band of the shape, with a straight lid,
    // no dome and no eyebrow halo in this row, every pixel away from the edges and the
    // highlight dots has the same colour. Those pixels are filled without per-pixel maths.
    int fa=1,fb=0;uint16_t fill=0;float hx0[2]={0,0},hx1[2]={-1,-1};
    if(eyeRow&&!browRow&&tiltK_==0&&!smile_){
      const float v=(py-cy_)*isy_;
      if(fabsf(v)<ay_){
        const float open=(1-clamp01((topBase_-v)*p_.sy+.5f))*(1-clamp01((v-botEdge_)*p_.sy+.5f));
        fill=rgb565(cR_*open,cG_*open,cB_*open);
        fa=int(ceilf(cx_-(L_.w-1.5f)*p_.sx));fb=int(floorf(cx_+(L_.w-1.5f)*p_.sx));
        const float hx[2]={L_.hl1x,L_.hl2x},hy[2]={L_.hl1y,L_.hl2y},hr[2]={L_.hl1r,L_.hl2r};
        for(int k=0;k<2;++k)if(open>0&&fabsf(v-hy[k])<hr[k]+1){hx0[k]=cx_+(hx[k]-hr[k]-2)*p_.sx;hx1[k]=cx_+(hx[k]+hr[k]+2)*p_.sx;}
      }
    }
    for(int i=0;i<w;++i){const int x=x0+i;
      if(x<lo||x>hi){out[i]=0;continue;}
      if(x>=fa&&x<=fb&&!(x>=hx0[0]&&x<=hx1[0])&&!(x>=hx0[1]&&x<=hx1[1])){out[i]=fill;continue;}
      out[i]=pixel(x,y);}
  }
 private:
  const Pose p_;const Look& L_;
  float cx_,cy_,isx_,isy_,smin_,ax_,ay_,topBase_,tiltK_,botEdge_,scy_,sr_,cR_,cG_,cB_,hw_,haloEnd_,haloScale_;
  bool smile_,brows_;float halo_[HaloSteps],bcy_,browHalf_,bc_,bs_,browY0_,browY1_,browX_,eyeY_,eyeX_;
  static float dot(float u,float v,float x,float y,float r){
    const float du=u-x,dv=v-y,d2=du*du+dv*dv;if(d2>=(r+1)*(r+1))return 0;
    return clamp01(r-sqrtf(d2)+.5f);
  }
};
// Single pixel, for tests (prepares the painter each time).
inline uint16_t shade(const Pose& p,const Look& L,int side,int x,int y){return Painter(p,L,side).pixel(x,y);}

// Screen rectangle that contains every non-black pixel of a pose (clipped to the screen).
struct Rect {int x0=0,y0=0,x1=0,y1=0;
  Rect(){} Rect(int a,int b,int c,int d):x0(a),y0(b),x1(c),y1(d){}
  bool empty()const{return x1<=x0||y1<=y0;}};
inline Rect bounds(const Pose& p,const Look& L){
  if(p.ring>0)return {0,0,Size,Size};
  const float m=HaloSpan*L.glow+2;
  const float hw=L.w*p.sx+m,hh=L.h*p.sy+m;
  const float cx=Size*.5f+p.dx,cy=Size*.5f+L.eyeDy+p.dy;
  Rect r;r.x0=int(floorf(cx-hw));r.x1=int(ceilf(cx+hw));r.y0=int(floorf(cy-hh));r.y1=int(ceilf(cy+hh));
  if(L.brows){
    const float bw=L.browHalf,top=cy-(L.h*p.sy+L.browGap)+p.browY-bw*fabsf(sinf(p.browTilt))-L.browR-m;
    if(top<r.y0)r.y0=int(floorf(top));
    if(cx-bw-m<r.x0)r.x0=int(floorf(cx-bw-m));if(cx+bw+m>r.x1)r.x1=int(ceilf(cx+bw+m));
  }
  if(r.x0<0)r.x0=0;if(r.y0<0)r.y0=0;if(r.x1>Size)r.x1=Size;if(r.y1>Size)r.y1=Size;
  return r;
}
inline Rect unite(const Rect& a,const Rect& b){
  if(a.empty())return b;if(b.empty())return a;
  return {a.x0<b.x0?a.x0:b.x0,a.y0<b.y0?a.y0:b.y0,a.x1>b.x1?a.x1:b.x1,a.y1>b.y1?a.y1:b.y1};
}

// ---------- behaviour ----------
// Commands sent from the phone (wireless.h maps them to acoustic payloads). Some are short
// performances (scripts): one frame, several moves.
enum Cmd:uint8_t {WakeUp=0,Sleep,LookLeft,LookRight,Blink,Happy,Angry,Sleepy,
                  Surprised,Sad,Confused,Search,Yes,No,DelayedWake,CmdCount};
// DelayedWake: fall asleep now, wake up by itself after DelayedWakeMs. Any other accepted
// command cancels the pending wake-up. The countdown runs on the receiver, so the
// transmitter can be taken out of the water right after sending.
constexpr uint32_t DelayedWakeMs=5000;
inline const char* cmdName(int c){
  static const char* const n[]={"WAKE_UP","SLEEP","LOOK_LEFT","LOOK_RIGHT","BLINK","HAPPY","ANGRY","SLEEPY",
                                "SURPRISED","SAD","CONFUSED","WHERE","YES","NO","DELAYED_WAKE"};
  return c>=0&&c<CmdCount?n[c]:"?";
}
// Poses used only inside scripts.
enum Glance:uint8_t {GlanceUp=CmdCount,GlanceDown,GlanceLeft,GlanceRight,Neutral};
struct Step {uint8_t expr;uint16_t holdMs,moveMs;};
struct Script {const Step* steps;uint8_t count;};
inline Script script(int c){
  // Single expressions: one step, held for a while, then back to neutral.
  static const Step lookL[]={{LookLeft,2500,220}},lookR[]={{LookRight,2500,220}},happy[]={{Happy,3000,220}},
    angry[]={{Angry,3000,220}},sleepy[]={{Sleepy,5000,400}},surprised[]={{Surprised,2000,120}},
    sad[]={{Sad,3500,500}},confused[]={{Confused,3000,250}};
  // Where: look left, look right, back, puzzled (enum name Search).
  static const Step search[]={{LookLeft,900,250},{LookRight,900,350},{Neutral,300,250},{Confused,2200,250}};
  static const Step yes[]={{GlanceUp,180,120},{GlanceDown,180,120},{GlanceUp,180,120},{GlanceDown,180,120},{Neutral,300,150}};
  static const Step no[]={{GlanceLeft,170,110},{GlanceRight,170,110},{GlanceLeft,170,110},{GlanceRight,170,110},{Neutral,300,150}};
  switch(c){
    case LookLeft:return {lookL,1};case LookRight:return {lookR,1};case Happy:return {happy,1};
    case Angry:return {angry,1};case Sleepy:return {sleepy,1};case Surprised:return {surprised,1};
    case Sad:return {sad,1};case Confused:return {confused,1};case Search:return {search,4};
    case Yes:return {yes,5};case No:return {no,5};default:return {nullptr,0};
  }
}
// Mood set by the firmware: asleep, awake (listening), calibrating, or the latched leak alarm.
enum Mood:uint8_t {Asleep=0,Awake,Calib,Alarm};

struct Rng {uint32_t s=1; uint32_t next(){s^=s<<13;s^=s>>17;s^=s<<5;return s;}
  float uni(float a,float b){return a+(b-a)*float(next()%10001)/10000.f;}};

class Controller {
 public:
  Look look;
  void begin(uint32_t now,uint32_t seed){
    rng_.s=seed?seed:1;mood_=Asleep;stop();driftX_=driftY_=0;blinkStart_=0;blinkCount_=0;
    for(int s=0;s<2;++s){from_[s]=to_[s]=target(s);}t0_=now;dur_=1;scheduleIdle(now);
  }
  Mood mood()const{return mood_;}
  // Current step of the running script (an eye::Cmd or eye::Glance), -1 when neutral.
  int expression()const{return expr_;}
  // Alarm is latched: once set, nothing else changes the eyes until power-off.
  void setMood(Mood m,uint32_t now){
    if(mood_==Alarm||m==mood_)return;
    if(m!=Asleep)wakePending_=false;
    const Mood was=mood_;mood_=m;stop();driftX_=driftY_=0;
    retarget(now,m==Asleep?1000:m==Awake&&was==Asleep?700:m==Alarm?150:350);
    if(m==Awake&&was==Asleep){blink(now+750,2);}
    scheduleIdle(now);
  }
  void command(int c,uint32_t now){
    if(mood_==Alarm||mood_==Calib||c<0||c>=CmdCount)return;
    wakePending_=false;
    if(c==DelayedWake){setMood(Asleep,now);wakePending_=true;wakeAt_=now+DelayedWakeMs;return;}
    if(c==Sleep){setMood(Asleep,now);return;}
    if(c==WakeUp){if(mood_==Asleep)setMood(Awake,now);else blink(now,2);return;}
    if(mood_==Asleep)setMood(Awake,now);
    if(c==Blink){blink(now,1);return;}
    const Script sc=script(c);if(!sc.count)return;
    script_=sc;step_=0;driftX_=driftY_=0;startStep(now);scheduleIdle(now);
  }
  // allowIdle=false postpones new idle blinks and drifts (e.g. while a frame is arriving).
  void tick(uint32_t now,bool allowIdle){
    if(wakePending_&&int32_t(now-wakeAt_)>=0){wakePending_=false;if(mood_==Asleep)setMood(Awake,now);}
    if(expr_>=0&&int32_t(now-stepUntil_)>=0){
      if(++step_<script_.count)startStep(now);
      else{stop();retarget(now,350);scheduleIdle(now);}
    }
    if(mood_==Awake&&expr_<0&&!blinking(now)){
      if(int32_t(now-nextBlink_)>=0){
        if(allowIdle){blink(now,rng_.next()%10==0?2:1);nextBlink_=now+uint32_t(rng_.uni(2500,6500));}
        else nextBlink_=now+300;
      }
      if(int32_t(now-nextDrift_)>=0){
        if(allowIdle){driftX_=rng_.uni(-10,10);driftY_=rng_.uni(-6,6);retarget(now,400);}
        nextDrift_=now+(allowIdle?uint32_t(rng_.uni(1500,4000)):300);
      }
    }
  }
  // Pose to draw now, including transitions, blinks and the flashing alarm ring.
  Pose pose(int side,uint32_t now)const{
    Pose p=basePose(side,now);
    const float b=blinkAmount(now);
    if(b>0)p.top=p.top+(1-p.top)*b;
    if(mood_==Alarm)p.ring=(now/300)%2?1.f:0.f;
    return p;
  }
  bool wakePending()const{return wakePending_;}
  // True while something moves on its own (transition, blink, script or alarm flashing).
  bool animating(uint32_t now)const{return int32_t(now-t0_)<int32_t(dur_)||blinkAmount(now)>0||blinking(now)||expr_>=0||mood_==Alarm;}
 private:
  Rng rng_;Mood mood_=Asleep;int expr_=-1;uint32_t stepUntil_=0;Script script_={nullptr,0};uint8_t step_=0;
  Pose from_[2],to_[2];uint32_t t0_=0,dur_=1;
  float driftX_=0,driftY_=0;uint32_t nextBlink_=0,nextDrift_=0;
  uint32_t blinkStart_=0;unsigned blinkCount_=0;
  bool wakePending_=false;uint32_t wakeAt_=0;
  static constexpr uint32_t BlinkMs=260,BlinkGap=140;
  void stop(){expr_=-1;script_={nullptr,0};step_=0;}
  void startStep(uint32_t now){const Step& st=script_.steps[step_];expr_=st.expr;stepUntil_=now+st.holdMs;retarget(now,st.moveMs);}
  void blink(uint32_t at,unsigned n){blinkStart_=at;blinkCount_=n;}
  // Transition only, without blink or ring.
  Pose basePose(int side,uint32_t now)const{
    const float t=dur_?clamp01(float(now-t0_)/float(dur_)):1.f;
    return lerp(from_[side],to_[side],t*t*(3-2*t));
  }
  bool blinking(uint32_t now)const{return blinkCount_&&int32_t(now-blinkStart_)<int32_t(blinkCount_*(BlinkMs+BlinkGap));}
  float blinkAmount(uint32_t now)const{
    if(!blinkCount_||int32_t(now-blinkStart_)<0)return 0;
    const uint32_t e=now-blinkStart_;if(e>=blinkCount_*(BlinkMs+BlinkGap))return 0;
    const uint32_t k=e%(BlinkMs+BlinkGap);
    if(k<90)return k/90.f;if(k<130)return 1;if(k<BlinkMs)return 1-(k-130)/130.f;return 0;
  }
  void scheduleIdle(uint32_t now){nextBlink_=now+uint32_t(rng_.uni(2500,6500));nextDrift_=now+uint32_t(rng_.uni(1500,4000));}
  Pose target(int side)const{
    Pose p;
    switch(mood_){
      case Asleep:p.top=.74f;p.bright=.35f;p.browY=92;return p;      // a thin dim line at the bottom
      case Calib:p.top=.42f;p.bright=.6f;p.browY=14;return p;
      case Alarm:p.red=1;p.sx=1.08f;p.sy=1.12f;p.browY=-10;p.browTilt=-.3f;return p;
      default:break;
    }
    if(expr_<0){p.dx=driftX_;p.dy=driftY_;}
    switch(expr_){
      case LookLeft:p.dx=-look.lookDx;break;
      case LookRight:p.dx=look.lookDx;break;
      case Happy:p.smile=1;p.dy=-6;p.browY=-6;break;   // level brows: both eyes drawn from one computation
      case Angry:p.red=1;p.tilt=.9f;p.top=.33f;p.browY=8;p.browTilt=.45f;break;
      case Sleepy:p.top=.53f;p.bright=.75f;p.browY=20;break;
      case Surprised:p.sx=1.3f;p.sy=1.3f;p.browY=-10;break;   // eyes grow; brows stop at the top, same size
      case Sad:p.tilt=-.7f;p.top=.24f;p.dy=6;p.bright=.85f;p.browY=-2;p.browTilt=-.4f;break;
      // Puzzled: one eye squints, the other opens wide and rises (viewer's left squints).
      case Confused:if(side==Left){p.top=.45f;p.tilt=.3f;p.browY=6;p.browTilt=.25f;}
                    else{p.sx=1.04f;p.sy=1.08f;p.dy=-6;p.browY=-12;p.browTilt=-.15f;}break;
      case GlanceUp:p.dy=-16;p.browY=-4;break;
      case GlanceDown:p.dy=12;p.browY=3;break;
      case GlanceLeft:p.dx=-20;break;
      case GlanceRight:p.dx=20;break;
      default:break;
    }
    return p;
  }
  void retarget(uint32_t now,uint32_t dur){
    for(int s=0;s<2;++s){from_[s]=basePose(s,now);to_[s]=target(s);}
    blinkCount_=blinking(now)?blinkCount_:0;t0_=now;dur_=dur?dur:1;
  }
};
}
#if defined(__GNUC__)&&!defined(__clang__)
#pragma GCC pop_options
#endif
