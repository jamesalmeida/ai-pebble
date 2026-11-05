#!/usr/bin/env python3
"""The actual saveLastReply keeps a thread across restarts without starving Wi-Fi storage."""
from pathlib import Path
import re, subprocess, tempfile
source = Path(__file__).parents[1].joinpath('src/main.cpp').read_text()

def function(signature):
    m = re.search(r'^' + re.escape(signature) + r'.*?^}', source, re.M | re.S)
    assert m, signature
    return m[0]

save = function('static void saveLastReply() {')
constants = re.search(r'^static const size_t kSavedReplyMax.*?^static String gSavedReply;\n', source, re.M | re.S)[0]
# Never on the way to audio: only the last step of a finished turn.
assert 'saveLastReply' not in function('static UtterStatus postUtterance(const uint8_t *wav, size_t len, bool newThread) {')
turn_end = source.index('saveLastReply();\n}\n')
assert source.rindex('showLastReply();', 0, turn_end) > source.rindex('sendWithAutoRetry(wav', 0, turn_end)
config = function('void loadConfig() {')
assert 'gLastReply = gSavedReply' in config and 'prefs.isKey("lastReply")' in config

program = r'''
#include <cassert>
#include <cstdint>
#include <string>
struct String : std::string {
  using std::string::string;
  String() = default;
  String(const std::string &s) : std::string(s) {}
  size_t length() const { return size(); }
  String substring(size_t a, size_t b) const { return String(substr(a, b - a)); }
};
struct Prefs {
  String stored; size_t freeSpace = 300; int writes = 0; bool fails = false;
  size_t freeEntries() { return freeSpace; }
  size_t putString(const char *, const String &v) { ++writes; if (fails) return 0; stored = v; return v.size(); }
} prefs;
String gLastReply;
''' + constants + save + r'''
int main() {
  gLastReply = "Carrots are orange.";
  saveLastReply();
  assert(prefs.stored == gLastReply && prefs.writes == 1);
  saveLastReply();
  assert(prefs.writes == 1);                       // Same reply: no flash write.
  gLastReply = String(std::string(1999, 'a') + "\xC3\xA9" + "tail");
  saveLastReply();
  assert(prefs.stored.size() == 1999);             // Cut before a split character.
  gLastReply = String(std::string(5000, 'b'));
  saveLastReply();
  assert(prefs.stored.size() == kSavedReplyMax);
  const String before = prefs.stored;
  const int writes = prefs.writes;
  prefs.freeSpace = kNvsSpareEntries - 1;
  gLastReply = "No room for this one.";
  saveLastReply();
  assert(prefs.writes == writes && prefs.stored == before);  // Wi-Fi storage comes first.
  prefs.freeSpace = 300; prefs.fails = true;
  saveLastReply();
  assert(gSavedReply == before);                   // A failed write is retried next turn.
  prefs.fails = false;
  saveLastReply();
  assert(prefs.stored == gLastReply);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp, 'last_reply.cpp')
    path.write_text(program)
    subprocess.run(['c++', '-std=c++17', '-fsanitize=address,undefined', str(path), '-o', str(path.with_suffix(''))], check=True)
    subprocess.run([str(path.with_suffix(''))], check=True)
print('last reply ok')
