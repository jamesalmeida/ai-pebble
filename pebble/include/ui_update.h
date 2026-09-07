#pragma once
#include <cstdio>
#include "ui_draw.h"

// No clock or simulated progress: callers supply bytes written and real stages.
namespace pebble_update {
namespace ui = pebble_ui;
enum class Stage { Writing, Checking, Restarting, Failed };
template<class Canvas> void draw(Canvas &c, int pct, Stage stage) {
  pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
  const bool failed = stage == Stage::Failed;
  const uint16_t color = failed ? ui::amber : ui::accent;
  c.fillScreen(ui::black);
  ui::center(c, failed ? "Update paused" : stage == Stage::Restarting ? "Ready" : "Updating",
             68, ui::title);
  // One quiet progress ring; no spinning or repeated background animation.
  for (int pass = 0; pass < 2; ++pass) {
    const int count = pass ? pct * 192 / 100 : 192;
    for (int i = 0; i < count; ++i) {
      const int x = 232 + ui::sine(i) * 108 / 1024;
      const int y = 222 - ui::sine(i + 48) * 108 / 1024;
      ui::rect(c, x - 3, y - 3, 6, 6, pass ? color : ui::edge);
    }
  }
  char value[8];
  std::snprintf(value, sizeof(value), "%d%%", pct);
  ui::center(c, value, 196, ui::title, color);
  const char *status = failed ? "Interrupted" : stage == Stage::Checking ? "Checking" :
                       stage == Stage::Restarting ? "Restarting" : "Installing";
  ui::center(c, status, 240, ui::small, ui::muted);
  ui::center(c, failed ? "Please try again" : stage == Stage::Restarting ?
             "See you in a moment" : "Keep powered on", 364, ui::small, ui::muted);
}
} // namespace pebble_update
