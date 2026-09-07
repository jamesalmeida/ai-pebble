#include <cassert>
#include <array>
#include <iostream>
#include <vector>
#include "ui_talking_tiles.h"
namespace talk=pebble_talking;
namespace ui=pebble_ui;
struct Canvas {
  std::vector<uint16_t> p=std::vector<uint16_t>(466*466);
  void fillScreen(uint16_t c){std::fill(p.begin(),p.end(),c);}
  void drawFastHLine(int x,int y,int w,uint16_t c){
    for(int i=x;i<x+w;++i){assert(i>=0&&i<466&&y>=0&&y<466);p[y*466+i]=c;}
  }
  void fillRect(int x,int y,int w,int h,uint16_t c){for(int row=y;row<y+h;++row)drawFastHLine(x,row,w,c);}
};
int main() {
  size_t bytes=0,frames=0;
  for(int rot=0;rot<4;++rot) {
    Canvas display,full;
    pebble_motion::Motion motion;motion.settle(pebble_motion::State::Thinking);
    motion.phase=rot*47;motion.seconds=rot*2.3f;
    ui::energy(display,motion);
    talk::Tiles tiles;tiles.reset(motion);motion.request(pebble_motion::State::Talking);
    for(int frame=0;frame<40;++frame) {
      motion.advance(125);tiles.begin(motion);
      while(tiles.next()<talk::Tiles::count) {
        std::array<uint16_t,514> scratch;scratch.fill(0xabcd);
        const int index=tiles.cursor;
        bool changed=tiles.render(scratch.data()+1,scratch.data()+257,rot);
        assert(scratch.front()==0xabcd && scratch.back()==0xabcd);
        if(changed) {
          talk::Patch patch(scratch.data()+257,talk::Tiles::x(index),talk::Tiles::y(index),16,16,rot);
          assert(!(patch.nx&1)&&!(patch.ny&1));
          for(int y=0;y<16;++y)for(int x=0;x<16;++x) {
            const int nx=patch.nx+x,ny=patch.ny+y;
            const int lx=rot==1?ny:rot==2?465-nx:rot==3?465-ny:nx;
            const int ly=rot==1?465-nx:rot==2?465-ny:rot==3?nx:ny;
            display.p[ly*466+lx]=patch.pixels[y*16+x];
          }
          bytes+=512;
        }
        // Simulate yielding/retrying before committing this tile. The tile and
        // frame must remain identical until caller explicitly accepts it.
        const auto saved=scratch;
        auto attempted=motion;attempted.advance(125);tiles.begin(attempted);
        assert(tiles.cursor==index);
        assert(tiles.render(scratch.data()+1,scratch.data()+257,rot)==changed);
        assert(scratch==saved);
        tiles.accept();
      }
      tiles.finish();full.fillScreen(0);ui::energy(full,motion);
      assert(display.p==full.p);++frames;
    }
  }
  std::cout<<"Talking tiles: exact full-render equality across "<<frames
    <<" moving frames/all rotations, retried tiles, no stale trails or buffer overwrite; mean "
    <<bytes/frames<<" transferred bytes/frame, cache "<<sizeof(talk::Tiles)<<" bytes\n";
}
