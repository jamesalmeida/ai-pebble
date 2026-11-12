#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include "ui_font_data.h"
#include "ui_motion.h"

// Stateless drawing into the existing canvas. Never call from the PCM worker.
// Font coverage is precomputed in flash; horizontal runs draw into PSRAM only.
namespace pebble_ui {
constexpr uint16_t rgb(int r, int g, int b) {
  return ((r & 248) << 8) | ((g & 252) << 3) | (b >> 3);
}
constexpr uint16_t black = 0, ink = rgb(232, 239, 239), muted = rgb(146, 163, 168);
constexpr uint16_t accent = rgb(119, 215, 215), surface = rgb(13, 19, 21);
constexpr uint16_t amber = rgb(233, 188, 119), edge = rgb(36, 49, 53);

// Decode one UTF-8 codepoint, consuming a malformed byte as one replacement.
inline uint32_t next(const char *&s) {
  const uint8_t c = static_cast<uint8_t>(*s++);
  if (c < 128) return c;
  const int n = c >= 0xC2 && c <= 0xDF ? 1 : c <= 0xEF && c >= 0xE0 ? 2 : c >= 0xF0 && c <= 0xF4 ? 3 : 0;
  if (!n) return '?';
  uint32_t code = c & ((1u << (6-n))-1);
  for (int i = 0; i < n; ++i) {
    const uint8_t b = static_cast<uint8_t>(*s);
    if ((b & 0xC0) != 0x80) return '?';
    ++s;
    code = (code << 6) | (b & 63);
  }
  if ((n == 1 && code < 128) || (n == 2 && code < 2048) ||
      (n == 3 && code < 65536) || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return '?';
  return code;
}
inline const Glyph &glyph(const Font &f, uint32_t code) {
  unsigned lo = 0, hi = f.count;
  while (lo < hi) {
    unsigned mid = (lo + hi) / 2;
    if (f.glyphs[mid].code < code) lo = mid+1; else hi = mid;
  }
  return f.glyphs[lo < f.count && f.glyphs[lo].code == code ? lo : '?' - 32];
}
inline int width(const char *s, const Font &f = label) {
  int w = 0;
  while (*s) w += glyph(f, next(s)).advance;
  return w;
}
inline uint16_t blend(uint16_t fg, uint16_t bg, int alpha) {
  const int r = (((fg >> 11)*alpha + (bg >> 11)*(3-alpha))+1)/3;
  const int g = ((((fg >> 5)&63)*alpha + ((bg >> 5)&63)*(3-alpha))+1)/3;
  const int b = (((fg&31)*alpha + (bg&31)*(3-alpha))+1)/3;
  return (r << 11) | (g << 5) | b;
}
template<class Canvas> void text(Canvas &c, const char *s, int x, int y,
    const Font &f = label, uint16_t fg = ink, uint16_t bg = black) {
  const uint16_t colors[4] = {bg, blend(fg, bg, 1), blend(fg, bg, 2), fg};
  while (*s) {
    const auto &g = glyph(f, next(s));
    for (int row = 0; row < g.h; ++row) {
      int run = 0, previous = 0;
      for (int col = 0; col <= g.w; ++col) {
        const unsigned pos = row*g.w + col;
        const int a = col == g.w ? 0 : (f.pixels[g.offset + pos/4] >> (6 - 2*(pos%4))) & 3;
        if (a != previous) {
          if (previous) c.drawFastHLine(x+g.x+run, y+g.y+row, col-run, colors[previous]);
          run = col; previous = a;
        }
      }
    }
    x += g.advance;
  }
}
template<class Canvas> void center(Canvas &c, const char *s, int y,
    const Font &f = label, uint16_t fg = ink, uint16_t bg = black, int cx = 232) {
  text(c, s, cx-width(s,f)/2, y, f, fg, bg);
}
template<class Canvas> void fit(Canvas &c, const char *s, int x, int y, int maxWidth,
    const Font &f = label, uint16_t fg = ink, uint16_t bg = black, bool right = false) {
  if (width(s,f) <= maxWidth) { text(c,s,right ? x+maxWidth-width(s,f) : x,y,f,fg,bg); return; }
  char clipped[160]; size_t used = 0; int w = 0;
  const int dots = width("...",f);
  while (*s) {
    const char *start = s;
    const int advance = glyph(f,next(s)).advance;
    const size_t len = s-start;
    if (w+advance+dots > maxWidth || used+len+4 > sizeof(clipped)) break;
    for (size_t i=0;i<len;++i) clipped[used++] = start[i];
    w += advance;
  }
  clipped[used++]='.'; clipped[used++]='.'; clipped[used++]='.'; clipped[used]=0;
  text(c,clipped,right ? x+maxWidth-width(clipped,f) : x,y,f,fg,bg);
}
template<class Canvas> void rect(Canvas &c, int x, int y, int w, int h, uint16_t color) {
  if (w < 2 || h < 2) return;
  c.fillRect(x&~1,y&~1,w&~1,h&~1,color);
}
template<class Canvas> void disc(Canvas &c, int cx, int cy, int r, uint16_t color) {
  cx &= ~1; cy &= ~1; r &= ~1;
  for (int dy=-r;dy<r;dy+=2) {
    const int mid=dy+1;
    int half=static_cast<int>(std::sqrt(static_cast<float>(r*r-mid*mid)))&~1;
    if (half) rect(c,cx-half,cy+dy,half*2,2,color);
  }
}
template<class Canvas> void pill(Canvas &c, int x, int y, int w, int h, uint16_t color) {
  const int r=((w<h?w:h)/2)&~1;
  if(w>=h) {
    disc(c,x+r,y+r,r,color); disc(c,x+w-r,y+r,r,color);
    rect(c,x+r,y,w-2*r,h,color);
  } else {
    disc(c,x+r,y+r,r,color); disc(c,x+r,y+h-r,r,color);
    rect(c,x,y+r,w,h-2*r,color);
  }
}
template<class Canvas> void chevron(Canvas &c, int x, int y, int direction, uint16_t color) {
  for(int dy=-8;dy<8;dy+=2) {
    const int dx=(8-std::abs(dy+1))&~1;
    rect(c,x+direction*dx-2,y+dy,4,2,color);
  }
}
// Shared orbital states, enabled in firmware 44; only while awake and outside live playback.
// Fixed trigonometry table: the orbit geometry needs no per-point sin/cos.
static const int16_t wave[192] = {0,34,67,100,134,167,200,233,265,297,329,361,392,423,453,483,512,541,569,596,623,650,675,700,724,747,770,792,812,832,851,870,887,903,918,933,946,958,970,980,989,997,1004,1010,1015,1019,1022,1023,1024,1023,1022,1019,1015,1010,1004,997,989,980,970,958,946,933,918,903,887,870,851,832,812,792,770,747,724,700,675,650,623,596,569,541,512,483,453,423,392,361,329,297,265,233,200,167,134,100,67,34,0,-34,-67,-100,-134,-167,-200,-233,-265,-297,-329,-361,-392,-423,-453,-483,-512,-541,-569,-596,-623,-650,-675,-700,-724,-747,-770,-792,-812,-832,-851,-870,-887,-903,-918,-933,-946,-958,-970,-980,-989,-997,-1004,-1010,-1015,-1019,-1022,-1023,-1024,-1023,-1022,-1019,-1015,-1010,-1004,-997,-989,-980,-970,-958,-946,-933,-918,-903,-887,-870,-851,-832,-812,-792,-770,-747,-724,-700,-675,-650,-623,-596,-569,-541,-512,-483,-453,-423,-392,-361,-329,-297,-265,-233,-200,-167,-134,-100,-67,-34};
inline int sine(int phase) { return wave[(phase%192+192)%192]; }
inline uint16_t orbitColor(int i,int phase) {
  const int t=(sine(i+phase)+1024)/2;
  return rgb(96+t*35/1024,125+t*99/1024,246-t*24/1024);
}
inline uint16_t fade(uint16_t color,float opacity) {
  const int a=int(std::max(0.0f,std::min(1.0f,opacity))*256);
  return (((color>>11)*a/256)<<11) | ((((color>>5)&63)*a/256)<<5) | ((color&31)*a/256);
}
inline float sinfTable(float phase) {
  phase=std::fmod(phase,192.0f); if(phase<0) phase+=192;
  const int i=int(phase); const float t=phase-i;
  return (sine(i)+(sine(i+1)-sine(i))*t)/1024.0f;
}
// Three flowing voice traces, confined to the central 88x44 patch. Both
// Listening and Talking use exactly this helper; it never samples the audio.
template<class Canvas> void voice(Canvas &c,float seconds,float activity,float scale=1) {
  for(int trace=0;trace<3;++trace) {
    const int phase=int(seconds*152.78875f)+trace*43;
    const float energy=0.7f+0.3f*sine(int(seconds*70.28282f)+trace*31)/1024.0f;
    const uint16_t color=fade(trace==1?ink:trace==0?accent:rgb(119,156,245),activity);
    int prevX=0,prevY=0;
    for(int i=0;i<=46;++i) {
      const float u=i/46.0f;
      const float envelope=sine(i*96/46)/1024.0f; // zero at the ends, strongest at center
      const int x=233+int((u-0.5f)*80*scale);
      const int y=233+int((sine(i*576/46-phase)/1024.0f)*envelope*(trace==1?17:14)*energy*scale);
      if(i) {
        const int steps=std::max(std::abs(x-prevX),std::abs(y-prevY));
        for(int j=0;j<=steps;++j) rect(c,prevX+(x-prevX)*j/(steps?steps:1)-1,
            prevY+(y-prevY)*j/(steps?steps:1)-1,2,2,color);
      }
      prevX=x; prevY=y;
    }
  }
}
template<class Canvas> void energyCore(Canvas &c,const pebble_motion::Motion &m) {
  disc(c,233,233,32,rgb(3,9,15));
  disc(c,233,233,16,rgb(5,16,23));
  disc(c,233,233,6,fade(accent,1-m.activity));
  disc(c,233,233,4,fade(ink,1-m.activity));
  if(m.activity>0.001f) voice(c,m.seconds,m.activity*m.reveal(),m.scale);
}
struct EnergyGeometry {
  pebble_motion::Motion motion;
  int16_t px[3][192],py[3][192];
  uint16_t ink[3][192],halo;
};
inline bool prepareEnergy(EnergyGeometry &g,const pebble_motion::Motion &m,bool (*running)()=nullptr) {
  const float phase=m.phase, breathe=sinfTable(m.seconds*27.50197f)*5;
  const float reveal=m.reveal();
  g.motion=m; g.halo=fade(rgb(8,22,33),reveal);
  for(int band=0;band<3;++band) {
    const float rotation=phase+band*64;
    const float co=sinfTable(rotation+48),si=sinfTable(rotation);
    const float tilt=0.635f+band*0.069f;
    for(int i=0;i<192;++i) {
      if((i&31)==0 && running && !running()) return false;
      const float radius=98+band*8+breathe+sine(i*3+int(phase*2)+band*31)*5.0f/1024;
      const float x=sine(i+48)*radius/1024, y=sine(i)*radius*tilt/1024;
      g.px[band][i]=233+int((x*co-y*si)*m.scale);
      g.py[band][i]=233+int((x*si+y*co)*m.scale);
      g.ink[band][i]=fade(orbitColor(i,int(phase)+band*20),reveal);
    }
  }
  return !running || running();
}
// Region rendering uses the exact same geometry and layer order as full frames.
// Tile playback can cull off-tile stamps without a full framebuffer or PSRAM.
template<class Canvas> bool paintEnergy(Canvas &c,const EnergyGeometry &g,int left=0,int top=0,int width=466,int height=466,bool (*running)()=nullptr) {
  for(int pass=0;pass<2;++pass) for(int band=0;band<3;++band) for(int i=0;i<192;++i) {
    if((i&31)==0 && running && !running()) return false;
    const int r=pass?2:4,x=(g.px[band][i]-r)&~1,y=(g.py[band][i]-r)&~1;
    if(x+r*2<=left || y+r*2<=top || x>=left+width || y>=top+height) continue;
    rect(c,x,y,r*2,r*2,pass?g.ink[band][i]:g.halo);
  }
  if(left<278 && left+width>188 && top<266 && top+height>200) energyCore(c,g.motion);
  return !running || running();
}
template<class Canvas> bool energy(Canvas &c,const pebble_motion::Motion &m,bool (*running)()=nullptr) {
  EnergyGeometry geometry;
  return prepareEnergy(geometry,m,running) && paintEnergy(c,geometry,0,0,466,466,running);
}
// Captions under the artwork. Shared by the orbit and the fw 59 ribbon.
template<class Canvas> bool orbitalCaptions(Canvas &c,const pebble_motion::Motion &m,bool (*running)()=nullptr) {
  const char *labels[]={"Hold to talk","Listening","Let's find out","Speaking"};
  for(int i=0;i<4;++i) if(m.labels[i]>0.005f)
    center(c,labels[i],372,label,fade(muted,m.labels[i]*m.reveal()));
  if(m.labels[1]>0.005f)
    center(c,"Release to send",408,small,fade(muted,m.labels[1]*m.reveal()));
  return !running || running();
}
template<class Canvas> bool orbital(Canvas &c,const pebble_motion::Motion &m,bool (*running)()=nullptr) {
  c.fillScreen(black);
  if(!energy(c,m,running)) return false;
  return orbitalCaptions(c,m,running);
}
// Stateless sample wrappers for gallery/tests. Firmware owns a persistent Motion
// and calls orbital directly, so state changes never restart rotation or fades.
template<class Canvas> bool sampleOrbital(Canvas &c,uint32_t ms,pebble_motion::State s,bool (*running)()) {
  pebble_motion::Motion m; m.settle(s); m.seconds=(ms%1920000u)/1000.0f;
  m.phase=std::fmod(m.seconds*pebble_motion::speed(s)*30.557749f,192.0f);
  return orbital(c,m,running);
}
template<class Canvas> bool idle(Canvas &c,uint32_t ms,bool (*running)()=nullptr) {
  return sampleOrbital(c,ms,pebble_motion::State::Idle,running);
}
template<class Canvas> bool listening(Canvas &c,uint32_t ms,bool (*running)()=nullptr) {
  return sampleOrbital(c,ms,pebble_motion::State::Listening,running);
}
template<class Canvas> bool thinking(Canvas &c,uint32_t ms,bool (*running)()=nullptr) {
  return sampleOrbital(c,ms,pebble_motion::State::Thinking,running);
}
constexpr int replyLeft=80, replyWidth=306, replyTop=88, replyLineH=36, replyVisible=7;
constexpr int buttonX=232, buttonY=396, buttonR=32;
enum class SettingsPage { Home, Sound, Display, Sleep, Device };
constexpr int backX=92, backY=98, backR=28;
constexpr int minusX=128, plusX=336, controlR=28;
inline bool hit(int x,int y,int cx,int cy,int radius) {
  return (x-cx)*(x-cx)+(y-cy)*(y-cy)<=radius*radius;
}
inline int homeTarget(int x,int y) {
  if(y>=134 && y<256 && x>=96 && x<214) return 0;
  if(y>=134 && y<256 && x>=250 && x<368) return 1;
  if(y>=268 && y<402 && x>=96 && x<214) return 2;
  if(y>=268 && y<402 && x>=250 && x<368) return 3;
  return -1;
}
inline int stepTarget(int x,int y,int cy) {
  if(hit(x,y,minusX,cy,36)) return -1;
  if(hit(x,y,plusX,cy,36)) return 1;
  return 0;
}
inline bool wifiRetryTarget(int x,int y) { return x>=82 && x<226 && y>=228 && y<272; }
inline bool wifiAddTarget(int x,int y) { return x>=238 && x<382 && y>=228 && y<272; }
inline bool valueTarget(int x,int y) { return x>=144 && x<322 && y>=310 && y<382; }
template<class Canvas> void backButton(Canvas &c) {
  disc(c,backX,backY,24,surface);
  chevron(c,backX-4,backY,-1,accent);
  rect(c,backX-4,backY-2,16,4,accent);
}
template<class Canvas> void iconLine(Canvas &c,int x0,int y0,int x1,int y1,uint16_t color) {
  const int steps=std::max(std::abs(x1-x0),std::abs(y1-y0))/2;
  for(int i=0;i<=steps;++i)
    rect(c,(x0+(x1-x0)*i/steps)&~1,(y0+(y1-y0)*i/steps)&~1,4,2,color);
}
template<class Canvas> void wifiIcon(Canvas &c,int x,int y,uint16_t color) {
  rect(c,x-2,y+20,4,4,color);
  for(int r:{11,20}) for(int i=124;i<=164;++i)
    rect(c,(x-2+sine(i+48)*r/1024)&~1,(y+22+sine(i)*r/1024)&~1,4,4,color);
}
template<class Canvas> void bluetoothIcon(Canvas &c,int x,int y,uint16_t color) {
  rect(c,x-2,y,4,26,color);
  iconLine(c,x,y,x+8,y+6,color); iconLine(c,x+8,y+6,x-10,y+20,color);
  iconLine(c,x,y+24,x+8,y+18,color); iconLine(c,x+8,y+18,x-10,y+4,color);
}
// Lit only for a working link: an IP address, and a phone that proved its key.
template<class Canvas> void batteryHeader(Canvas &c,int pct,bool charging,const char *value,bool wifi=false,bool phone=false) {
  rect(c,120,80,246,32,black);
  const uint16_t color=pct>=0 && pct<=15 ? amber : muted;
  rect(c,130,88,36,18,color); rect(c,166,94,4,6,color);
  rect(c,134,92,28,10,black);
  if(pct>=0) rect(c,134,92,(pct*28/100)&~1,10,charging?accent:color);
  text(c,value,184,80,label,charging?accent:muted);
  const uint16_t off=fade(muted,0.5f);
  wifiIcon(c,320,84,wifi?accent:off);
  bluetoothIcon(c,354,84,phone?accent:off);
}
template<class Canvas> void settingsIcon(Canvas &c,int x,int y,int kind) {
  disc(c,x,y,44,surface);
  if(kind==0) {
    rect(c,x-20,y-8,12,16,accent);
    for(int dy=-18;dy<18;dy+=2) rect(c,x-12+std::abs(dy)/2,y+dy,12-std::abs(dy)/2,2,accent);
    for(int r:{20,28}) for(int i=-20;i<=20;i+=2)
      rect(c,x+sine(i+48)*r/1024,y+sine(i)*r/1024,2,2,accent);
  } else if(kind==1) {
    disc(c,x,y,14,accent);disc(c,x,y,8,surface);
    for(int i=0;i<192;i+=24) rect(c,x+sine(i+48)*26/1024-2,y+sine(i)*26/1024-2,4,4,accent);
  } else if(kind==2) {
    disc(c,x,y,24,accent); disc(c,x+12,y-10,22,surface);
  } else {
    disc(c,x,y,26,accent);disc(c,x,y,22,surface);
    rect(c,x-10,y-10,20,16,accent); rect(c,x-4,y+10,8,4,accent);
  }
}
template<class Canvas> void stepControl(Canvas &c,const char *name,const char *value,int cy,bool down,bool up) {
  center(c,name,cy-64,label,muted);
  disc(c,minusX,cy,controlR,surface);disc(c,plusX,cy,controlR,surface);
  rect(c,minusX-8,cy-2,16,4,down?accent:edge);
  rect(c,plusX-8,cy-2,16,4,up?accent:edge);rect(c,plusX-2,cy-8,4,16,up?accent:edge);
  center(c,value,cy-22,title);
}
template<class Canvas> void valueControl(Canvas &c,const char *name,const char *value) {
  center(c,name,274,label,muted);
  pill(c,162,316,140,56,surface);
  center(c,value,323,body,accent,surface);
}
struct SettingsValues {
  const char *volume, *brightness, *idle, *rotation, *wifi, *firmware;
  bool mute, volumeDown, volumeUp, brightnessDown, brightnessUp, idleDown, idleUp;
  const char *wifiDetail = "Connected";
  bool wifiRetryEnabled = false;
};
template<class Canvas> void settings(Canvas &c,SettingsPage page,const SettingsValues &v) {
  c.fillScreen(black);
  const char *heading=page==SettingsPage::Home?"Settings":page==SettingsPage::Sound?"Sound":page==SettingsPage::Display?"Display":page==SettingsPage::Sleep?"Sleep":"Device";
  center(c,heading,38,title);
  backButton(c);
  if(page==SettingsPage::Home) {
    const char *labels[]={"Sound","Display","Sleep","Device"};
    for(int i=0;i<4;++i) {
      const int x=i%2?310:154, y=i<2?174:312;
      settingsIcon(c,x,y,i);
      center(c,labels[i],y+50,label,ink,black,x);
    }
  } else if(page==SettingsPage::Sound) {
    stepControl(c,"Volume",v.volume,212,v.volumeDown,v.volumeUp);
    valueControl(c,"Mute",v.mute?"On":"Off");
    center(c,"Tap to change",392,small,muted);
  } else if(page==SettingsPage::Display) {
    stepControl(c,"Brightness",v.brightness,212,v.brightnessDown,v.brightnessUp);
    valueControl(c,"Rotation",v.rotation);
    center(c,"Tap to rotate",392,small,muted);
  } else if(page==SettingsPage::Sleep) {
    stepControl(c,"Sleep after",v.idle,242,v.idleDown,v.idleUp);
    center(c,"When you're not using me",330,small,muted);
  } else {
    center(c,"Wi-Fi",136,label,muted);
    const int w=width(v.wifi,label);
    if(w<=300) center(c,v.wifi,164,label);
    else fit(c,v.wifi,82,164,300,label);
    if(width(v.wifiDetail,small)<=300) center(c,v.wifiDetail,198,small,muted);
    else fit(c,v.wifiDetail,82,198,300,small,muted);
    pill(c,82,228,144,44,surface);
    center(c,"Retry",238,small,v.wifiRetryEnabled?accent:muted,surface,154);
    pill(c,238,228,144,44,surface);
    center(c,"Bluetooth",238,small,accent,surface,310);
    center(c,"Firmware",284,label,muted);
    pill(c,162,316,140,56,surface);
    center(c,v.firmware,323,body,accent,surface);
    center(c,"Tap for updates",392,small,muted);
  }
}
// fw 57: the phone's way in. A code appears only once a phone asks to pair.
struct WifiSetupValues {
  const char *code, *line, *detail, *name;
};
template<class Canvas> void wifiSetup(Canvas &c,const WifiSetupValues &v) {
  c.fillScreen(black);
  center(c,"Bluetooth",38,title);
  backButton(c);
  if(v.code) {
    center(c,"Pairing code",136,label,muted);
    center(c,v.code,170,title,accent);
  }
  const int y=v.code?248:190;
  if(width(v.line,label)<=320) center(c,v.line,y,label);
  else fit(c,v.line,72,y,320,label);
  if(width(v.detail,small)<=320) center(c,v.detail,y+36,small,muted);
  else fit(c,v.detail,72,y+36,320,small,muted);
  if(v.name) center(c,v.name,346,small,muted);
}
// Gallery reply prototype; firmware 41 keeps its original reply renderer.
template<class Canvas> void replyChrome(Canvas &c,bool moreAbove,bool moreBelow,int transport,bool lowBattery=false) {
  if(!lowBattery) center(c,moreAbove?"Answer continued":"Answer",42,label,muted);
  if(moreBelow) center(c,"Swipe for more",346,small,muted);
  if(!transport) return;
  disc(c,buttonX,buttonY,buttonR,surface);
  if(transport==2) rect(c,buttonX-10,buttonY-10,20,20,amber);
  else {
    for(int dy=-12;dy<12;dy+=2) {
      const int w=(20*(12-std::abs(dy+1))/12)&~1;
      rect(c,buttonX-8,buttonY+dy,w,2,accent);
    }
  }
  center(c,transport==2?"Stop":"Replay",428,small,muted);
}
} // namespace pebble_ui
