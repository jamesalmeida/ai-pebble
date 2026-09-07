#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include "ui_font_data.h"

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
template<class Canvas> bool energy(Canvas &c,uint32_t ms,int mode,bool (*running)()=nullptr) {
  const int phase=(ms/(mode==0?50:mode==1?22:16))%192;
  const int breathe=sine((ms/35)%192);
  // A dim core holds the composition together; almost all of the panel is off.
  disc(c,232,212,54,rgb(3,9,15));
  disc(c,232,212,32,rgb(5,16,23));
  int16_t px[3][192],py[3][192];
  for(int band=0;band<3;++band) {
    const int rotation=phase*(mode==2?2:1)+band*64;
    const int co=sine(rotation+48), si=sine(rotation);
    const int tilt=mode==2 ? 430+band*120 : 650+band*70;
    for(int i=0;i<192;++i) {
      if((i&31)==0 && running && !running()) return false;
      // Thinking has three sweeping open arcs; idle/listening are fluid ribbons.
      int radius=98+band*8+breathe/160;
      radius+=sine(i*3+phase*2+band*32)*(mode==1?14:5)/1024;
      const int x=sine(i+48)*radius/1024;
      const int y=sine(i)*radius*tilt/(1024*1024);
      px[band][i]=232+(x*co-y*si)/1024;
      py[band][i]=212+(x*si+y*co)/1024;
    }
  }
  // All halos first: interleaving glow and ink erases the previous sample and
  // makes a continuous ribbon look like a dotted ring.
  for(int pass=0;pass<2;++pass) for(int band=0;band<3;++band) for(int i=0;i<192;++i) {
    if((i&31)==0 && running && !running()) return false;
    if(mode==2 && (i+phase*2+band*36)%192>142) continue;
    const int r=pass?2:4;
    rect(c,px[band][i]-r,py[band][i]-r,r*2,r*2,pass?orbitColor(i,phase+band*20):rgb(8,22,33));
  }
  if(mode==1) {
    // A compact signal at the center, deliberately not presented as a mic meter.
    for(int i=0;i<5;++i) {
      const int h=(14+(sine(phase*3+i*26)+1024)*30/2048)&~1;
      pill(c,198+i*16,212-h/2,8,h,accent);
    }
  } else {
    disc(c,232,212,8,accent);
    disc(c,232,212,4,ink);
  }
  return !running || running();
}
template<class Canvas> bool idle(Canvas &c, uint32_t ms,bool (*running)()=nullptr) {
  c.fillScreen(black);
  if(!energy(c,ms,0,running)) return false;
  center(c,"Hold to talk",350,label,muted);
  return !running || running();
}
template<class Canvas> bool listening(Canvas &c, uint32_t ms,bool (*running)()=nullptr) {
  c.fillScreen(black);
  if(!energy(c,ms,1,running)) return false;
  center(c,"Listening",342,body);
  center(c,"Release to send",380,small,muted);
  return !running || running();
}
template<class Canvas> bool thinking(Canvas &c, uint32_t ms,bool (*running)()=nullptr) {
  c.fillScreen(black);
  if(!energy(c,ms,2,running)) return false;
  // Remains meaningful when fw39 freezes this frame during live audio.
  center(c,"Let's find out",350,label,muted);
  return !running || running();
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
inline bool valueTarget(int x,int y) { return x>=144 && x<322 && y>=310 && y<382; }
template<class Canvas> void backButton(Canvas &c) {
  disc(c,backX,backY,24,surface);
  chevron(c,backX-4,backY,-1,accent);
  rect(c,backX-4,backY-2,16,4,accent);
}
template<class Canvas> void batteryHeader(Canvas &c,int pct,bool charging,const char *value) {
  rect(c,158,80,218,32,black);
  const uint16_t color=pct>=0 && pct<=15 ? amber : muted;
  rect(c,174,88,36,18,color); rect(c,210,94,4,6,color);
  rect(c,178,92,28,10,black);
  if(pct>=0) rect(c,178,92,(pct*28/100)&~1,10,charging?accent:color);
  text(c,value,228,80,label,charging?accent:muted);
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
    center(c,"Wi-Fi",152,label,muted);
    const int w=width(v.wifi,label);
    if(w<=300) center(c,v.wifi,184,label);
    else fit(c,v.wifi,82,184,300,label);
    valueControl(c,"Firmware",v.firmware);
    center(c,"Tap for updates",392,small,muted);
  }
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
