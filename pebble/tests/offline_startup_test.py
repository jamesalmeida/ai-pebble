#!/usr/bin/env python3
"""Run the actual firmware setup() with fake hardware to test offline startup."""
from pathlib import Path
import re
import subprocess
import tempfile

source = Path(__file__).parents[1].joinpath("src/main.cpp").read_text()
setup = re.search(r"^void setup\(\) \{.*?^\}", source, re.M | re.S)
assert setup, "setup() not found"
fakes = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#define FW_VERSION 51
constexpr int BOOT_PIN=0, INPUT_PULLUP=0, MAX_SAMPLES=1, RGB565_BLACK=0;
struct { void begin(int){} template<class... T> void printf(const char*,T...){} void println(const char*){} } Serial;
struct esp_partition_t {const char* label="app0";};
const esp_partition_t* esp_ota_get_running_partition(){static esp_partition_t p;return &p;}
void pinMode(int,int){}
int16_t storage[1], *pcm;
void* ps_malloc(unsigned long){return storage;}
struct Gfx {bool begin(){return true;} void setRotation(int){} void fillScreen(int){}} graphics,*gfx=&graphics;
int gRot=1,gBrt=80,gVol=80,gIdleSec=300,gMute=0,gBat=0,gBatMs=0;
bool gTouchOk=false, config=true, joined=false, ip=false, audio=true;
int provision=0, connects=0, audios=0, touches=0, battery=0, ota=0, fallback=0, idle=0, activity=0;
enum class Face {Error}; enum class OrbMode {Startup,Idle};
void installWifiDiagnostics(){} void loadConfig(){} void applyBright(){} void present(){} bool rotIsAuto(){return false;}
bool configured(){return config;}
void waitForUsbProvision(){++provision;throw 1;}
void drawStartupFrame(int){} void startOrb(OrbMode mode){if(mode==OrbMode::Idle)++idle;}
bool connectWifi(){++connects;return joined;}
void stopOrb(){} void show(Face,const char*){}
bool initAudio(){++audios;return audio;} bool initTouch(){++touches;return true;}
int readBattery(){++battery;return 0;}void applyBatFlags(int){} int millis(){return 100;}
bool wifiHasIp(){return ip;}void runOta(bool){++ota;}void beginMruJoin(){++fallback;}
void noteIdleActivity(){++activity;}
void reset(){config=true;joined=ip=false;audio=true;provision=connects=audios=touches=battery=ota=fallback=idle=activity=0;}
'''
tests = r'''
int main(){
  reset();setup(); // Neither home nor hotspot available.
  assert(!provision && connects==1 && audios==1 && touches==1 && battery==1);
  assert(ota==0 && fallback==1 && idle==1 && activity==1);
  reset();joined=ip=true;setup(); // Healthy boot retains normal OTA.
  assert(!provision && ota==1 && !fallback && idle==1);
  reset();joined=true;setup(); // Association without DHCP is still offline.
  assert(!provision && !ota && fallback==1 && idle==1);
  reset();config=false;try{setup();assert(false);}catch(int){}
  assert(provision==1 && !connects && !audios); // Truly unconfigured still uses USB.
  reset();audio=false;setup();assert(audios==1 && !touches && !ota && !fallback && !idle);
  puts("Actual setup: offline recovery, DHCP, healthy OTA and provisioning gates passed");
}
'''
with tempfile.TemporaryDirectory(prefix="pebble-startup-") as tmp:
    cpp = Path(tmp, "startup.cpp")
    cpp.write_text(fakes + setup[0] + tests)
    binary = str(Path(tmp, "test"))
    subprocess.run(["clang++", "-std=c++17", "-fsanitize=address,undefined", str(cpp), "-o", binary], check=True)
    subprocess.run([binary], check=True)
