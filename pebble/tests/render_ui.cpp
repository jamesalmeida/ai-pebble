// Host render of the same drawing helpers used by firmware; emits RGB PPM.
#include <algorithm>
#include <fstream>
#include <string>
#include <vector>
#include "ui_draw.h"
#include "ui_update.h"
#include "ui_talking.h"
#include "ui_startup_concepts.h"
struct Canvas {
  std::vector<uint16_t> pixels = std::vector<uint16_t>(466*466);
  void fillScreen(uint16_t color) { std::fill(pixels.begin(),pixels.end(),color); }
  void drawFastHLine(int x,int y,int w,uint16_t color) {
    if(y<0 || y>=466) return;
    for(int p=std::max(0,x);p<std::min(466,x+w);++p) pixels[y*466+p]=color;
  }
  void fillRect(int x,int y,int w,int h,uint16_t color) {
    for(int row=y;row<y+h;++row) drawFastHLine(x,row,w,color);
  }
  void save(const std::string &path) {
    std::ofstream f(path,std::ios::binary); f << "P6\n466 466\n255\n";
    for(int y=0;y<466;++y) for(int x=0;x<466;++x) {
      const uint16_t v=pixels[y*466+x];
      const bool outside=(x-233)*(x-233)+(y-233)*(y-233)>233*233;
      const unsigned char rgb[3] = {static_cast<unsigned char>(outside?18:((v>>11)*255/31)),static_cast<unsigned char>(outside?22:((v>>5&63)*255/63)),static_cast<unsigned char>(outside?26:((v&31)*255/31))};
      f.write(reinterpret_cast<const char*>(rgb),3);
    }
  }
};
namespace ui=pebble_ui;
int main(int argc,char **argv) {
  if(argc!=2 && argc!=3) return 1;
  const std::string dir=argv[1]; Canvas c;
  if(argc==3 && std::string(argv[2])=="--wifi-only") {
    const char* states[]={"connected","disconnected","searching","trying"};
    const char* details[]={"Connected","Tap below to retry","Searching...","Trying iPhone hotspot"};
    for(int i=0;i<4;++i) {
      const ui::SettingsValues values{"80%","80%","5m","90°",i==0?"Home Wi-Fi":"Not connected","57",
        false,true,true,true,true,true,true,details[i],i==1 || i==3};
      ui::settings(c,ui::SettingsPage::Device,values);ui::batteryHeader(c,71,false,"71%",i==0,i==0);
      c.save(dir+"/wifi-"+states[i]+".ppm");
    }
    ui::wifiSetup(c,{nullptr,"Open AI Pebble on your phone","Then choose this pebble","AI Pebble 1F20"});
    c.save(dir+"/wifi-add-waiting.ppm");
    ui::wifiSetup(c,{nullptr,"Phone connected","Changes arrive right away","AI Pebble 1F20"});
    c.save(dir+"/wifi-add-linked.ppm");
    ui::wifiSetup(c,{"482 913","Enter this code on your phone","Your phone will ask for it","AI Pebble 1F20"});
    c.save(dir+"/wifi-add-pairing.ppm");
    ui::wifiSetup(c,{nullptr,"Phone connected","Finish on your phone",nullptr});
    c.save(dir+"/wifi-add-paired.ppm");
    ui::wifiSetup(c,{nullptr,"Connected","James's iPhone",nullptr});
    c.save(dir+"/wifi-add-connected.ppm");
    return 0;
  }

  for(int frame=0;frame<60;++frame) {
    ui::idle(c,frame*80); c.save(dir+"/idle-"+std::to_string(frame)+".ppm");
    ui::listening(c,frame*80); c.save(dir+"/listening-"+std::to_string(frame)+".ppm");
    ui::thinking(c,frame*80); c.save(dir+"/thinking-"+std::to_string(frame)+".ppm");
    ui::sampleOrbital(c,frame*125,pebble_motion::State::Talking,nullptr);
    c.save(dir+"/talking-"+std::to_string(frame)+".ppm");
    const bool ready=frame*80>=1280; // Demonstration only, not a boot deadline.
    startup_concepts::ignition(c,frame*80,ready); c.save(dir+"/startup-ignition-"+std::to_string(frame)+".ppm");
    startup_concepts::halo(c,frame*80,ready); c.save(dir+"/startup-halo-"+std::to_string(frame)+".ppm");
    startup_concepts::constellation(c,frame*80,ready); c.save(dir+"/startup-constellation-"+std::to_string(frame)+".ppm");
  }
  pebble_motion::Motion motion; motion.settle(pebble_motion::State::Startup);
  for(int frame=0;frame<160;++frame) {
    if(frame==20) motion.request(pebble_motion::State::Idle);
    if(frame==48) motion.request(pebble_motion::State::Listening);
    if(frame==78) motion.request(pebble_motion::State::Thinking);
    if(frame==108) motion.request(pebble_motion::State::Talking);
    if(frame==140) motion.request(pebble_motion::State::Idle);
    motion.advance(80);
    if(motion.state==pebble_motion::State::Startup)
      pebble_startup::ignition(c,uint32_t(motion.age*1000),false,motion.scale,motion.reveal(),int(motion.phase));
    else ui::orbital(c,motion);
    c.save(dir+"/motion-"+std::to_string(frame)+".ppm");
  }
  for (int pct : {0, 42, 100}) {
    pebble_update::draw(c,pct,pebble_update::Stage::Writing);
    c.save(dir+"/update-"+std::to_string(pct)+".ppm");
  }
  pebble_update::draw(c,100,pebble_update::Stage::Checking); c.save(dir+"/update-checking.ppm");
  pebble_update::draw(c,100,pebble_update::Stage::Restarting); c.save(dir+"/update-restarting.ppm");
  pebble_update::draw(c,42,pebble_update::Stage::Failed); c.save(dir+"/update-failed.ppm");
  const ui::SettingsValues values{"80%","70%","5m","90°","Home network","41",
    false,true,true,true,true,true,true};
  int index=0;
  for(auto page:{ui::SettingsPage::Home,ui::SettingsPage::Sound,ui::SettingsPage::Display,
                 ui::SettingsPage::Sleep,ui::SettingsPage::Device}) {
    ui::settings(c,page,values);
    ui::batteryHeader(c,71,false,"71%",true,true);
    c.save(dir+"/settings-"+std::to_string(index++)+".ppm");
  }
  ui::settings(c,ui::SettingsPage::Home,values);
  ui::batteryHeader(c,71,false,"71%",true,false);
  c.save(dir+"/settings-links-wifi.ppm");
  ui::settings(c,ui::SettingsPage::Home,values);
  ui::batteryHeader(c,100,true,"100% chg",false,false);
  c.save(dir+"/settings-links-none.ppm");
  c.fillScreen(0);
  const char *lines[]={"Carrots are bright","orange. They're crunchy","and sweet when you eat","them raw. Rabbits love","them too!"};
  for(int i=0;i<5;++i) ui::text(c,lines[i],ui::replyLeft,124+i*ui::replyLineH,ui::body);
  ui::replyChrome(c,false,false,1);
  c.save(dir+"/reply.ppm");
}
