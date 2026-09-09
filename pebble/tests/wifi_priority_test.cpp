#include "wifi_priority.h"
#include <cassert>
#include <string>
#include <vector>
#include <cstdio>
using namespace pebble_wifi;
static std::vector<uint8_t> packet(std::vector<std::string> names, uint32_t rev=7) {
  std::vector<uint8_t> b={1,uint8_t(rev>>24),uint8_t(rev>>16),uint8_t(rev>>8),uint8_t(rev),uint8_t(names.size())};
  for(auto &s:names) {b.push_back(s.size()); b.insert(b.end(),s.begin(),s.end());} return b;
}
int main() {
  auto b=packet({"Home","iPhone"}); Priority p;
  const uint8_t golden[]={1,0,0,0,7,2,4,'H','o','m','e',6,'i','P','h','o','n','e'};
  assert(b.size()==sizeof(golden) && !memcmp(b.data(),golden,b.size()));
  assert(decodePriority(b.data(),b.size(),p) && p.revision==7 && p.count==2);
  for(size_t n=0;n<b.size();++n) {assert(!decodePriority(b.data(),n,p)); assert(p.revision==7);}
  for(auto names:std::vector<std::vector<std::string>>{{"x","x"},{""},{std::string(33,'x')}}) {
    auto bad=packet(names);assert(!decodePriority(bad.data(),bad.size(),p));
  }
  for(uint32_t rev:{0u,0x80000000u,0xffffffffu}) {auto bad=packet({},rev);assert(!decodePriority(bad.data(),bad.size(),p));}
  b.push_back(0);assert(!decodePriority(b.data(),b.size(),p));
  auto order=packet({"iPhone","Unknown","Home"});assert(decodePriority(order.data(),order.size(),p));
  const char* names[]={"Guest","Home","iPhone"};size_t lengths[]={5,4,6},indices[3];
  priorityPermutation(p,names,lengths,3,indices);
  assert(indices[0]==2 && indices[1]==1 && indices[2]==0);
  // Whole pair indices preserve the matching password, including local extras.
  const char* passwords[]={"guest-pass","home-pass","phone-pass"};
  assert(std::string(passwords[indices[0]])=="phone-pass");
  std::vector<std::string> maximum;for(int i=0;i<16;++i)maximum.push_back(std::to_string(i)+std::string(32-std::to_string(i).size(),'x'));
  b=packet(maximum,0x7fffffff);assert(b.size()==kMaxOrderBytes && decodePriority(b.data(),b.size(),p));
  maximum.push_back("seventeen");b=packet(maximum);assert(!decodePriority(b.data(),b.size(),p));
  b=packet({"James’s iPhone"," Home ","a\"b\\c"});assert(decodePriority(b.data(),b.size(),p));
  puts("Wi-Fi priority wire bounds, permutations and credential pairing passed");
}
