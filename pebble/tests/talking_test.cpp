#include <array>
#include <cassert>
#include <iostream>
#include <thread>
#include <vector>
#include "ui_talking.h"
#include "session_view.h"
namespace talk=pebble_talking;
struct Canvas {
  std::vector<uint16_t> p=std::vector<uint16_t>(466*466);
  void fillScreen(uint16_t c){std::fill(p.begin(),p.end(),c);}
  void drawFastHLine(int x,int y,int w,uint16_t c){
    for(int i=x;i<x+w;++i){assert(i>=0&&i<466&&y>=0&&y<466);p[y*466+i]=c;}
  }
  void fillRect(int x,int y,int w,int h,uint16_t c){for(int row=y;row<y+h;++row)drawFastHLine(x,row,w,c);}
};
int main(){
  assert(!talk::allowed(0,65536,false));
  assert(!talk::allowed(512,7999,false));
  assert(talk::allowed(512,8000,false));
  assert(!talk::allowed(512,65536,true));
  // fw 60 / #142: Talking ribbon policy.
  using RS=talk::RibbonStep;
  assert(talk::ribbonStep(0,524288,false,false,0,0)==RS::Hold);       // not audible yet
  assert(talk::ribbonStep(512,524288,false,true,0,0)==RS::Hold);      // stopped / canceled
  assert(talk::ribbonStep(512,15999,false,false,0,0)==RS::Hold);      // network behind
  assert(talk::ribbonStep(512,16000,false,false,0,0)==RS::Draw);
  assert(talk::ribbonStep(512,100,true,false,0,0)==RS::Draw);         // all arrived: drain freely
  assert(talk::ribbonStep(512,0,true,false,0,0)==RS::Draw);
  assert(talk::ribbonStep(512,524288,false,false,1,0)==RS::Fallback); // speaker ran dry
  assert(talk::ribbonStep(512,524288,true,false,3,0)==RS::Fallback);
  assert(talk::ribbonStep(512,524288,false,false,0,150001)==RS::Fallback);
  assert(talk::ribbonStep(512,524288,false,false,0,150000)==RS::Draw);
  assert(talk::ribbonStep(512,524288,false,true,5,999999)==RS::Hold); // stop wins
  std::array<uint16_t,4098> memory;
  Canvas expected;
  for(int rot=0;rot<4;++rot)for(int kind=0;kind<6;++kind){
    const bool caption=kind>=2;
    const int x=caption?talk::captionX:talk::coreX,
        y=caption?talk::captionY+(kind-2)*talk::stripHeight:talk::coreY+kind*talk::coreStripHeight,
        w=caption?talk::captionWidth:talk::coreWidth,h=caption?talk::stripHeight:talk::coreStripHeight;
    for(uint32_t ms:{0u,125u,1750u,0xffffffffu}){
      memory.fill(0xabcd);expected.fillScreen(0);
      talk::Patch patch(memory.data()+1,x,y,w,h,rot);
      patch.fillScreen(0);
      if(caption){talk::caption(expected);talk::caption(patch);}
      else {talk::core(expected,ms);talk::core(patch,ms);}
      assert(memory.front()==0xabcd&&memory.back()==0xabcd);
      assert(!(patch.nx&1)&&!(patch.ny&1)&&!(patch.nw&1)&&!(patch.nh&1));
      assert(patch.nw*patch.nh==w*h);
      for(size_t i=1+w*h;i<memory.size();++i)assert(memory[i]==0xabcd);
      // Invert native coordinates independently, like the actual touch mapping.
      for(int row=0;row<patch.nh;++row)for(int col=0;col<patch.nw;++col){
        const int nx=patch.nx+col,ny=patch.ny+row;
        const int lx=rot==1?ny:rot==2?465-nx:rot==3?465-ny:nx;
        const int ly=rot==1?465-nx:rot==2?465-ny:rot==3?nx:ny;
        assert(lx>=x&&lx<x+w&&ly>=y&&ly<y+h);
        assert(patch.pixels[row*patch.nw+col]==expected.p[ly*466+lx]);
      }
    }
  }
  // Patching must match a full render of the same frozen orbit: no rectangular
  // erasure of the outer ribbons/halo near the center, at every orbital phase.
  for(int phase=0;phase<192;phase+=3) {
    pebble_motion::Motion m;m.settle(pebble_motion::State::Thinking);
    m.phase=phase;m.seconds=phase/4.0f;
    Canvas patched,full;pebble_ui::orbital(patched,m);
    m.activity=1;pebble_ui::orbital(full,m);
    for(int row=0;row<talk::coreHeight;row+=talk::coreStripHeight) {
      talk::Patch patch(memory.data(),talk::coreX,talk::coreY+row,talk::coreWidth,talk::coreStripHeight,0);
      talk::core(patch,m);
      for(int y=0;y<patch.h;++y)for(int x=0;x<patch.w;++x)
        patched.p[(patch.y+y)*466+patch.x+x]=patch.pixels[y*patch.w+x];
    }
    assert(patched.p==full.p);
  }
  // Owner repeatedly frees sessions while the sole observer takes snapshots.
  // ASan checks lifetime: a snapshot may never retain a deleted session.
  struct Session{uint32_t a,b;};
  SessionView<Session> view;
  std::atomic<bool> done{false};std::atomic<unsigned> reads{0};
  std::thread observer([&]{while(!done.load())view.read([&](const Session &s){assert(s.a==s.b);++reads;});});
  for(uint32_t i=0;i<20000;++i){
    auto *s=new Session{i,i};view.publish(s);
    if((i&127)==0)std::this_thread::yield();
    view.clear();while(view.busy())std::this_thread::yield();delete s;
  }
  done=true;observer.join();assert(reads.load()>0);
  std::cout<<"Talking: audio gate, all patch rotations/bounds and concurrent session lifetime passed\n";
}
