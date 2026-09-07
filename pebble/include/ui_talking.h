#pragma once
#include <algorithm>
#include "ui_draw.h"

namespace pebble_talking {
namespace ui = pebble_ui;
constexpr int coreX=188, coreY=210, coreWidth=88, coreHeight=44, coreStripHeight=22;
constexpr int captionX=136, captionY=372, captionWidth=192, stripHeight=16;
static_assert(coreWidth*coreStripHeight<=4096 && captionWidth*stripHeight<=4096,"Patch must fit the existing 8KiB scratch");
constexpr size_t reserveBytes=8000;
inline bool allowed(uint32_t written,size_t queued,bool stopped) {
  return written>0 && queued>=reserveBytes && !stopped;
}

// Clipped logical-coordinate canvas backed by one 8 KiB INTERNAL-RAM buffer.
// Pixels are stored in native panel order, matching Arduino_Canvas rotation.
struct Patch {
  uint16_t *pixels;
  int x,y,w,h,rot,nx,ny,nw,nh;
  Patch(uint16_t *p,int left,int top,int width,int height,int rotation)
      : pixels(p),x(left),y(top),w(width),h(height),rot(rotation&3) {
    nw=(rot&1)?h:w; nh=(rot&1)?w:h;
    nx=rot==1?466-y-h:rot==2?466-x-w:rot==3?y:x;
    ny=rot==1?x:rot==2?466-y-h:rot==3?466-x-w:y;
  }
  void fillScreen(uint16_t c) { std::fill(pixels,pixels+w*h,c); }
  void drawFastHLine(int left,int top,int width,uint16_t c) {
    if(top<y || top>=y+h) return;
    for(int px=std::max(left,x);px<std::min(left+width,x+w);++px) {
      const int a=px-x,b=top-y;
      const int xx=rot==1?h-1-b:rot==2?w-1-a:rot==3?b:a;
      const int yy=rot==1?a:rot==2?h-1-b:rot==3?w-1-a:b;
      pixels[yy*nw+xx]=c;
    }
  }
  void fillRect(int left,int top,int width,int height,uint16_t c) {
    for(int row=std::max(top,y);row<std::min(top+height,y+h);++row)
      drawFastHLine(left,row,width,c);
  }
};

// Same waveform as Listening, with no audio analysis or PSRAM canvas work.
template<class Canvas> void core(Canvas &c,const pebble_motion::Motion &m) {
  ui::rect(c,coreX,coreY,coreWidth,coreHeight,ui::black);
  ui::energyCore(c,m);
}
template<class Canvas> void core(Canvas &c,uint32_t ms) {
  pebble_motion::Motion m; m.settle(pebble_motion::State::Talking);
  m.seconds=(ms%1920000u)/1000.0f; core(c,m);
}
template<class Canvas> void caption(Canvas &c) {
  ui::rect(c,captionX,captionY,captionWidth,64,ui::black);
  ui::center(c,"Speaking",372,ui::label,ui::muted);
}
} // namespace pebble_talking
