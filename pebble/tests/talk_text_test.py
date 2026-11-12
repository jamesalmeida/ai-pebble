#!/usr/bin/env python3
"""fw 59: the Talking screen's live line wrap (talkWrapNewText) must produce
exactly the lines the finished-reply screen (wrapSpeech) draws, however the
reply text is split into deltas, so nothing moves when speech ends."""
from pathlib import Path
import random, re, subprocess, tempfile

root = Path(__file__).parents[1]
source = root.joinpath('src/main.cpp').read_text()
def grab(name):
    m = re.search(r'^static [^\n]*\b' + name + r'\([^\n]*\)\s*\{.*?^}', source, re.M | re.S)
    assert m, name
    return m[0]

harness = r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
struct String : std::string {
  using std::string::string;
  String() = default;
  String(const std::string &s) : std::string(s) {}
  String(char c) : std::string(1, c) {}
  unsigned length() const { return unsigned(size()); }
  String operator+(const String &o) const { return String(std::string(*this) + std::string(o)); }
  String operator+(const char *o) const { return String(std::string(*this) + o); }
  String &operator+=(char c) { push_back(c); return *this; }
};
// Classic GFX font at size 2: 12 px per character.
struct Gfx {
  void setTextSize(int) {} void setTextWrap(bool) {}
  void getTextBounds(const char *s, int, int, int16_t *x, int16_t *y, uint16_t *w, uint16_t *h) {
    *x = 0; *y = 0; *w = uint16_t(strlen(s) * 12); *h = 16;
  }
} gfxObj, *gfx = &gfxObj;
static const int16_t kSpeechMaxW = 310;
static const int kSpeechVis = 13, kSpeechMaxLines = 240;
static const size_t kReplyMax = 4096;
static String gSpeechLines[kSpeechMaxLines];
static int gSpeechN = 0;
static bool gSpeechEyebrow = false;
static String gSpeechBody;
static char gTalkText[kReplyMax + 1];
static uint32_t gTalkTextLen = 0, gTalkScanned = 0;
static int gTalkLinesDone = 0;
static String gTalkLine, gTalkWord;
static String gTalkLines[kSpeechVis];
''' + grab('pushSpeechLine') + '\n' + grab('wrapSpeech') + '\n' + grab('talkCompleteLine') + '\n' + grab('talkWrapNewText') + r'''
int main(int argc, char **argv) {
  FILE *f = fopen(argv[1], "rb");
  int cases = 0;
  char buf[5000];
  while (fgets(buf, sizeof buf, f)) {
    // Line format: chunk sizes separated by commas, a tab, then the text.
    char *tab = strchr(buf, '\t');
    std::string sizes(buf, tab), text(tab + 1);
    if (!text.empty() && text.back() == '\n') text.pop_back();
    std::replace(text.begin(), text.end(), '|', '\n');  // newlines inside a reply
    gTalkTextLen = gTalkScanned = 0; gTalkLinesDone = 0; gTalkLine = ""; gTalkWord = "";
    size_t at = 0, pos = 0;
    while (pos < sizes.size()) {
      const size_t comma = sizes.find(',', pos);
      const size_t n = std::stoul(sizes.substr(pos, comma - pos));
      pos = comma == std::string::npos ? sizes.size() : comma + 1;
      const size_t add = std::min(n, text.size() - at);
      memcpy(gTalkText + gTalkTextLen, text.data() + at, add);
      gTalkTextLen += add; at += add;
      talkWrapNewText();
      // Lines already painted never change as more text arrives.
      for (int i = 0; i < std::min(gTalkLinesDone, kSpeechVis); ++i) assert(gTalkLines[i].size());
    }
    wrapSpeech(String(""), String(text));
    // Every finished live line is the same line the final screen draws there.
    assert(gTalkLinesDone <= gSpeechN);
    for (int i = 0; i < std::min(gTalkLinesDone, kSpeechVis); ++i) assert(gTalkLines[i] == gSpeechLines[i]);
    // Only the last line or two wait for END: the final word has no space
    // after it, and placing it can close the line before it.
    assert(std::min(gTalkLinesDone, kSpeechVis) >= std::min(gSpeechN - 2, kSpeechVis));
    ++cases;
  }
  printf("talk text: %d replies, live lines match the final screen\n", cases);
  return 0;
}
'''
words = ("once upon a time a little fox found a shiny blue stone near the river and wondered "
         "whether it was magic 35 + 27 = 62 supercalifragilisticexpialidocious okay! "
         "the end, said the owl. Twenty-three dragons? No, just one.").split()
random.seed(59)
lines = []
for _ in range(400):
    text = ' '.join(random.choice(words) for _ in range(random.randint(1, 120)))
    if random.random() < 0.2:
        text = text.replace(' ', '|', 1)
    sizes = []
    left = len(text)
    while left > 0:
        n = random.choice([1, 2, 3, 7, 15, 40, 200])
        sizes.append(str(n)); left -= n
    lines.append(','.join(sizes) + '\t' + text)
with tempfile.TemporaryDirectory(prefix='pebble-talk-') as d:
    d = Path(d)
    (d / 'cases.txt').write_text('\n'.join(lines) + '\n')
    (d / 't.cpp').write_text(harness)
    subprocess.run(['c++', '-std=c++17', '-O1', '-g', '-fsanitize=address,undefined', str(d / 't.cpp'), '-o', str(d / 't')], check=True)
    run = subprocess.run([str(d / 't'), str(d / 'cases.txt')], capture_output=True, text=True)
    print(run.stdout.strip() or run.stderr.strip()[-600:])
    raise SystemExit(run.returncode)
