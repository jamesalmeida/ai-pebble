#!/usr/bin/env python3
"""The actual applyBright must never touch the panel bus beside a running orb task."""
from pathlib import Path
import re, subprocess, tempfile
source = Path(__file__).parents[1].joinpath('src/main.cpp').read_text()

def function(signature):
    m = re.search(r'^' + re.escape(signature) + r'.*?^}', source, re.M | re.S)
    assert m, signature
    return m[0]

orb, stop = function('static void orbTask(void *) {'), function('static void stopOrb() {')
assert orb.index('gBrightPending.exchange(false)') < orb.index('const uint32_t frameStart')
assert stop.index('gOrbTask = nullptr') < stop.index('applyBright()')

program = r'''
#include <atomic>
#include <cassert>
#include <cstdint>
using TaskHandle_t = void *;
int loopTask, orbTask;
TaskHandle_t current = &loopTask;
TaskHandle_t xTaskGetCurrentTaskHandle() { return current; }
struct Panel { int writes = 0; TaskHandle_t last = nullptr; void setBrightness(uint8_t) { ++writes; last = current; } } realPanel, *panel = &realPanel;
bool gAsleep = false;
uint8_t panelBright() { return 128; }
static TaskHandle_t gOrbTask = nullptr;
static std::atomic<bool> gBrightPending{false};
''' + function('static void applyBright() {') + r'''
int main() {
  applyBright();
  assert(realPanel.writes == 1 && !gBrightPending);            // orb off: direct write
  gOrbTask = &orbTask;
  applyBright();
  assert(realPanel.writes == 1 && gBrightPending);             // the crash: loop beside a live orb
  current = &orbTask;
  if (gBrightPending.exchange(false)) applyBright();
  assert(realPanel.writes == 2 && realPanel.last == &orbTask); // the bus owner applies it
  applyBright();
  assert(realPanel.writes == 3);
  current = &loopTask;
  gAsleep = true;
  applyBright();
  assert(realPanel.writes == 3 && !gBrightPending);            // asleep stays dark
  gAsleep = false;
  applyBright();
  gOrbTask = nullptr;                                          // orb exits with one queued
  applyBright();                                               // stopOrb's tail still lands it
  assert(realPanel.writes == 4 && realPanel.last == &loopTask);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp, 'panel_bus.cpp')
    path.write_text(program)
    subprocess.run(['c++', '-std=c++17', '-fsanitize=address,undefined', str(path), '-o', str(path.with_suffix(''))], check=True)
    subprocess.run([str(path.with_suffix(''))], check=True)
print('panel bus ok')
