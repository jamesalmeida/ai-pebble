#include <algorithm>
#include <cassert>
#include <iostream>
#include <vector>
#include "ui_draw.h"
#include "ui_startup.h"
#include "ui_update.h"
namespace ui=pebble_ui;
static int checkpoints=0,stopAfter=5;
static bool stopDuringFrame() { return ++checkpoints<stopAfter; }
struct Canvas {
  std::vector<uint16_t> pixels=std::vector<uint16_t>(466*466);
  void fillScreen(uint16_t c) { std::fill(pixels.begin(),pixels.end(),c); }
  void drawFastHLine(int x,int y,int w,uint16_t c) {
    assert(w>=0);
    for(int i=x;i<x+w;++i) {
      assert(i>=0 && i<466 && y>=0 && y<466);
      pixels[y*466+i]=c;
    }
  }
  void fillRect(int x,int y,int w,int h,uint16_t c) {
    assert(!(x&1) && !(y&1) && !(w&1) && !(h&1));
    for(int row=y;row<y+h;++row) drawFastHLine(x,row,w,c);
  }
  void roundSafe() const {
    for(int y=0;y<466;++y) for(int x=0;x<466;++x)
      if(pixels[y*466+x]) assert((x-233)*(x-233)+(y-233)*(y-233)<=233*233);
  }
};
int main() {
  // Navigation areas and adjustments must not overlap with Back or one another.
  for(int y=0;y<466;++y) for(int x=0;x<466;++x) {
    const bool back=ui::hit(x,y,ui::backX,ui::backY,ui::backR+6);
    if(back) assert(ui::homeTarget(x,y)==-1 && ui::stepTarget(x,y,212)==0 && !ui::valueTarget(x,y));
    if(ui::stepTarget(x,y,212)) assert(!ui::valueTarget(x,y));
  }
  assert(ui::homeTarget(154,174)==0 && ui::homeTarget(310,174)==1);
  assert(ui::homeTarget(154,312)==2 && ui::homeTarget(310,312)==3);
  assert(ui::homeTarget(232,242)==-1);
  assert(ui::stepTarget(128,212,212)==-1 && ui::stepTarget(336,212,212)==1);
  assert(ui::stepTarget(232,212,212)==0);
  assert(ui::stepTarget(128,242,242)==-1 && ui::stepTarget(336,242,242)==1);
  assert(ui::valueTarget(232,344));

  Canvas c;
  // Stop early in geometry, during halo/ink drawing, or just before completion.
  // Each renderer must propagate cancellation so firmware can skip the flush.
  for(int at:{1,5,20,40,54,55,56}) {
    stopAfter=at;
    checkpoints=0;assert(!ui::idle(c,100,stopDuringFrame));
    checkpoints=0;assert(!ui::listening(c,100,stopDuringFrame));
    checkpoints=0;assert(!ui::thinking(c,100,stopDuringFrame));
  }
  for(unsigned ms=0;ms<10000;ms+=40) {
    ui::idle(c,ms); c.roundSafe();
    ui::listening(c,ms); c.roundSafe();
    ui::thinking(c,ms); c.roundSafe();
  }
  for(uint32_t ms:{0u,10000u,0xffffffffu}) {
    ui::listening(c,ms);ui::center(c,"12345.6s",48,ui::small,ui::muted);c.roundSafe();
    ui::thinking(c,ms);ui::center(c,"12345.6s",48,ui::small,ui::muted);c.roundSafe();
  }
  // Startup stays on the round glass, including a prolonged connection attempt.
  // Time alone must never change Starting up to the gallery's ready caption.
  pebble_startup::ignition(c,0,false);
  const auto startupPixels=c.pixels;
  for(uint32_t ms:{0u,40u,400u,800u,1200u,1280u,5000u,60000u,0xffffffffu}) {
    pebble_startup::ignition(c,ms,false); c.roundSafe();
    assert(std::equal(c.pixels.begin()+370*466,c.pixels.end(),
                      startupPixels.begin()+370*466));
    pebble_startup::ignition(c,ms,true); c.roundSafe();
    assert(!std::equal(c.pixels.begin()+370*466,c.pixels.end(),
                       startupPixels.begin()+370*466));
  }
  // All OTA percentages and stages must fit the round panel; out-of-range
  // input clamps, and Writing at 100 must remain distinct from verified Ready.
  for(auto stage:{pebble_update::Stage::Writing,pebble_update::Stage::Checking,
                 pebble_update::Stage::Restarting,pebble_update::Stage::Failed}) {
    for(int pct=-1;pct<=101;++pct) { pebble_update::draw(c,pct,stage); c.roundSafe(); }
    pebble_update::draw(c,0,stage); const auto zero=c.pixels;
    pebble_update::draw(c,-1,stage); assert(zero==c.pixels);
    pebble_update::draw(c,100,stage); const auto full=c.pixels;
    pebble_update::draw(c,101,stage); assert(full==c.pixels);
  }
  pebble_update::draw(c,100,pebble_update::Stage::Writing); const auto writing=c.pixels;
  pebble_update::draw(c,100,pebble_update::Stage::Restarting); assert(writing!=c.pixels);
  // Long SSIDs, charging label, Auto, and every stepped value stay on the glass.
  for(const char *level:{"0%","10%","100%"}) for(const char *idle:{"off","30s","1m","2m","5m","10m","15m"}) {
    const ui::SettingsValues v{level,level,idle,"auto","WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW","41",true,true,true,true,true,true,true};
    for(auto page:{ui::SettingsPage::Home,ui::SettingsPage::Sound,ui::SettingsPage::Display,ui::SettingsPage::Sleep,ui::SettingsPage::Device}) {
      ui::settings(c,page,v);ui::batteryHeader(c,100,true,"100% chg",true,true);c.roundSafe();
      assert(ui::width("100% chg",ui::label)+184<=294);  // Clear of the Wi-Fi icon.
    }
  }
  for(const char *detail:{"Connected","Searching...","No saved networks found","Trying WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW"}) {
    const ui::SettingsValues v{"80%","80%","5m","90°","Not connected","52",false,true,true,true,true,true,true,detail,true};
    ui::settings(c,ui::SettingsPage::Device,v);c.roundSafe();
  }
  assert(ui::wifiRetryTarget(154,250) && !ui::wifiAddTarget(154,250) && !ui::valueTarget(154,250));
  assert(ui::wifiAddTarget(310,250) && !ui::wifiRetryTarget(310,250) && !ui::valueTarget(310,250));
  assert(!ui::wifiRetryTarget(233,250) && !ui::wifiAddTarget(233,250)); // Gap between the two buttons.
  assert(!ui::wifiRetryTarget(233,330) && !ui::wifiAddTarget(233,330) && ui::valueTarget(233,330));
  for(const char *ssid:{"Phone","WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW"}) {
    ui::wifiSetup(c,{"482 913","Open AI Pebble on your phone","Then choose this pebble","AI Pebble 1F20"});c.roundSafe();
    ui::wifiSetup(c,{nullptr,"Connected",ssid,nullptr});c.roundSafe();
    ui::wifiSetup(c,{nullptr,"Phone linked","Changes now arrive right away",nullptr});c.roundSafe();
    ui::wifiSetup(c,{nullptr,"Phone connected","Changes arrive right away","AI Pebble 1F20"});c.roundSafe();
    ui::wifiSetup(c,{nullptr,ssid,"Staying on WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW for now",nullptr});c.roundSafe();
  }
  for(int transport=0;transport<=2;++transport) {
    c.fillScreen(0);
    for(int line=0;line<ui::replyVisible;++line)
      ui::text(c,"A clear, readable answer.",ui::replyLeft,ui::replyTop+line*ui::replyLineH,ui::body);
    ui::replyChrome(c,true,true,transport);c.roundSafe();
  }
  // Unsupported Unicode is one glyph; incomplete UTF-8 never reads past NUL.
  assert(ui::width("\xF0\x9F\x98\x80")==ui::width("?"));
  assert(ui::width("\xE2")==ui::width("?"));
  assert(ui::width("\xF0\x9F")==ui::width("?"));
  const char *s="caf\xC3\xA9";
  assert(ui::width(s)>0);
  for(const char *sample:{s,"\xE2","\xF0\x9F","\x80","\xC0\xAF","\xED\xA0\x80","\xF4\x90\x80\x80"}) {
    c.fillScreen(0);ui::text(c,sample,180,200);c.roundSafe();
  }
  c.fillScreen(0);
  ui::fit(c,"\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9",80,180,40);
  c.roundSafe();
  std::cout << "UI: round bounds, animation frames, text, UTF-8 and touch targets passed\n";
}
