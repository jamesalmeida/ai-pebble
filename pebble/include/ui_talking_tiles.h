#pragma once
#include <array>
#include <cstring>
#include "ui_talking.h"

namespace pebble_talking {
// Central artwork only. Labels remain in the separate, one-time footer path.
// Two ~3.5KiB scene descriptions, no frame-sized allocation or PSRAM access.
struct Tiles {
  static constexpr int origin=96, side=16, columns=17, count=columns*columns;
  ui::EnergyGeometry scenes[2];
  std::array<bool,count> dirty{};
  int current=0,cursor=count;
  bool pending=false;
  void reset(const pebble_motion::Motion &m) {
    current=0; pending=false; cursor=count; ui::prepareEnergy(scenes[0],m);
  }
  void mark(int x,int y,int w,int h) {
    for(int row=std::max(0,(y-origin)/side);row<=std::min(columns-1,(y+h-1-origin)/side);++row)
      for(int col=std::max(0,(x-origin)/side);col<=std::min(columns-1,(x+w-1-origin)/side);++col)
        dirty[row*columns+col]=true;
  }
  void begin(const pebble_motion::Motion &next) {
    // Caller must finish a pending frame before advancing: unsent tiles retain
    // the old scene and already-sent tiles retain the new one across yields.
    if(pending) return;
    ui::prepareEnergy(scenes[1-current],next); dirty.fill(false);
    for(const auto &scene:scenes) for(int band=0;band<3;++band) for(int i=0;i<192;++i)
      mark((scene.px[band][i]-4)&~1,(scene.py[band][i]-4)&~1,8,8);
    mark(coreX,coreY,coreWidth,coreHeight);
    cursor=0; pending=true;
  }
  int next() {
    while(cursor<count && !dirty[cursor]) ++cursor;
    return cursor;
  }
  static int x(int index) { return origin+(index%columns)*side; }
  static int y(int index) { return origin+(index/columns)*side; }
  bool render(uint16_t *before,uint16_t *after,int rot) const {
    Patch oldTile(before,x(cursor),y(cursor),side,side,rot);
    Patch newTile(after,x(cursor),y(cursor),side,side,rot);
    oldTile.fillScreen(ui::black);newTile.fillScreen(ui::black);
    ui::paintEnergy(oldTile,scenes[current],oldTile.x,oldTile.y,side,side);
    ui::paintEnergy(newTile,scenes[1-current],newTile.x,newTile.y,side,side);
    return std::memcmp(before,after,side*side*sizeof(uint16_t))!=0;
  }
  void accept() { ++cursor; }
  void finish() { current=1-current;pending=false; }
};
static_assert(sizeof(Tiles)<8192,"Sparse scene cache must stay under 8KiB");
} // namespace pebble_talking
