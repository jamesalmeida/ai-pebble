#!/usr/bin/env python3
"""Exercise actual firmware manual retry functions with deterministic fake Wi-Fi."""
from pathlib import Path
import re, subprocess, tempfile
root = Path(__file__).parents[1]
source = root.joinpath('src/main.cpp').read_text()
names = ['wifiHasIp','cancelWifiSearch','beginSavedJoin','beginMruJoin','pollWifiSearch','startWifiSearch','advanceWifiJoin','kickWifiJoin','sleepWifiOff','wifiSettingsName','wifiSettingsDetail']
functions=[]
for name in names:
    m=re.search(r'^static [^\n]*\b'+name+r'\([^\n]*\)\s*\{.*?^}',source,re.M|re.S)
    assert m,name
    functions.append(m[0])
fakes=r'''
#include <cassert>
#include <atomic>
#include <string>
#include <vector>
#include <cstdio>
#include "wifi_fallback.h"
struct String:std::string {using std::string::string;String(const std::string&s):std::string(s){}};
constexpr int MAX_WIFI=16, WIFI_OFF=0,WIFI_STA=1,WL_CONNECTED=3,WL_CONNECT_FAILED=4,WL_NO_SSID_AVAIL=1,WL_CONNECTION_LOST=5, WIFI_SCAN_RUNNING=-1,WIFI_SCAN_FAILED=-2;
using wl_status_t=int;
struct {template<class... T>void printf(const char*,T...){}void println(const char*){}}Serial;
uint32_t now=0;uint32_t millis(){return now;}void delay(int){}
struct Wifi {
 int mode_=1,status_=0,scan=-1,requests=0,disconnects=0;bool hasIp=false;
 std::vector<String> seen,joins;
 int getMode(){return mode_;}void mode(int m){mode_=m;}void setSleep(bool){}void setAutoReconnect(bool){}
 void disconnect(bool,bool){++disconnects;status_=0;hasIp=false;}
 void begin(const char*name,const char*){joins.push_back(name);}
 int status(){return status_;}int localIP(){return hasIp?1:0;}
 int scanNetworks(bool,bool){++requests;return scan;}int scanComplete(){return scan;}
 void scanDelete(){}String SSID(int i){return seen[i];}String SSID(){return "Phone";}
 int RSSI(int){return -45;}int channel(int){return 6;}
}WiFi;
int stops=0;void esp_wifi_scan_stop(){++stops;}
struct Net {String ssid,pass;};Net gWifi[MAX_WIFI];int gWifiN=3;
bool gAsleep=false,gOtaBusy=false,gTurnLive=false,gAudioPlaying=false,gReplaying=false,gWifiSleeping=false,gBleRadioOn=false;
enum class OrbMode{Idle,Listening,Thinking};OrbMode gOrb=OrbMode::Idle;
bool gWifiPromotePending=false,gWifiScanPending=false,gWifiUseScanOrder=false;
uint32_t gWifiScanStarted=0;int gWifiScanMatched=-1,gWifiTrying=-1,gWifiCandidates[MAX_WIFI];
std::atomic<unsigned>gWifiDisconnectReason{0};pebble_wifi::Fallback gWifiFallback;
void rememberConnectedWifi(){}
static void pollWifiSearch();
void reset(){WiFi=Wifi{};now=stops=0;gAsleep=gOtaBusy=gTurnLive=gAudioPlaying=gReplaying=gWifiSleeping=gWifiScanPending=gWifiUseScanOrder=false;gOrb=OrbMode::Idle;gWifiFallback.sleep();gWifiScanMatched=-1;gWifiTrying=-1;gWifi[0]={"Home","home-password"};gWifi[1]={"Phone","phone-password"};gWifi[2]={"Hidden","hidden-password"};}
'''
tests=r'''
int main(){
 reset();assert(wifiSettingsName()=="Not connected");assert(startWifiSearch());assert(WiFi.requests==1 && WiFi.joins.empty());
 assert(startWifiSearch() && WiFi.requests==1); // Repeated taps do not restart an active scan.
 WiFi.seen={"Unknown","Phone"};WiFi.scan=2;pollWifiSearch();
 assert(gWifiScanMatched==1 && WiFi.joins==std::vector<String>{"Phone"});
 assert(gWifi[0].ssid=="Home" && gWifi[1].pass=="phone-password"); // Never mutate storage order/pairs.
 now=5000;advanceWifiJoin();assert(WiFi.joins.back()=="Home");
 now=10000;advanceWifiJoin();assert(WiFi.joins.back()=="Hidden");
 now=15000;advanceWifiJoin();assert(!gWifiFallback.active());
 const auto attempts=WiFi.joins.size();now=30000;advanceWifiJoin();assert(WiFi.joins.size()==attempts && WiFi.requests==1);
 reset();WiFi.status_=WL_CONNECTED;WiFi.hasIp=true;assert(startWifiSearch());assert(!WiFi.requests && !WiFi.disconnects);assert(wifiSettingsName()=="Phone");
 WiFi.hasIp=false;assert(wifiSettingsName()=="Not connected"); // Association alone is not connected.
 reset();gAsleep=true;assert(!startWifiSearch() && !WiFi.requests);
 reset();gTurnLive=true;assert(!startWifiSearch() && !WiFi.requests);
 reset();gOrb=OrbMode::Listening;assert(!startWifiSearch() && !WiFi.requests);
 reset();startWifiSearch();gAsleep=true;sleepWifiOff();assert(stops==1 && !gWifiScanPending && WiFi.mode_==WIFI_OFF);
 WiFi.scan=1;WiFi.seen={"Phone"};advanceWifiJoin();assert(WiFi.joins.empty());
 reset();startWifiSearch();kickWifiJoin();assert(stops==1 && !gWifiScanPending && WiFi.joins.back()=="Home");
 reset();startWifiSearch();now=10000;pollWifiSearch();assert(stops==1 && !gWifiScanPending && WiFi.joins.size()==1); // Scan timeout stays finite.
 reset();startWifiSearch();WiFi.scan=0;pollWifiSearch();assert(gWifiScanMatched==0 && WiFi.joins.back()=="Home"); // Hidden SSIDs still attempted.
 puts("Actual Wi-Fi retry: visible-first, credentials/order intact, finite pass, healthy link, sleep/capture/timeout and DHCP status passed");
}
'''
with tempfile.TemporaryDirectory(prefix='pebble-retry-') as tmp:
    cpp=Path(tmp,'retry.cpp');cpp.write_text(fakes+'\n'.join(functions)+tests)
    binary=str(Path(tmp,'test'))
    subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I'+str(root/'include'),str(cpp),'-o',binary],check=True)
    subprocess.run([binary],check=True)
