// Host test (fw 56): c++ -std=c++17 -fsanitize=address,undefined -Ipebble/include pebble/tests/adpcm_test.cpp -o /tmp/adpcm && /tmp/adpcm in.wav out.wav
// Encodes a 16 kHz mono PCM16 WAV with the firmware encoder; checks size/header.
#include "ima_adpcm.h"
#include <cassert>
#include <cstdio>
#include <vector>
#include <cstring>
#include <algorithm>
int main(int argc, char **argv) {
  std::vector<int16_t> pcm;
  if (argc >= 2) {
    FILE *f = fopen(argv[1], "rb");
    assert(f);
    std::vector<uint8_t> all;
    int c;
    while ((c = fgetc(f)) != EOF) all.push_back((uint8_t)c);
    fclose(f);
    size_t off = 12;  // walk RIFF chunks to "data" (say adds FLLR padding)
    while (off + 8 <= all.size()) {
      const uint32_t sz = all[off + 4] | all[off + 5] << 8 | all[off + 6] << 16 | (uint32_t)all[off + 7] << 24;
      if (!memcmp(&all[off], "data", 4)) {
        const size_t n = std::min<size_t>(sz, all.size() - off - 8) / 2;
        pcm.resize(n);
        memcpy(pcm.data(), &all[off + 8], n * 2);
        break;
      }
      off += 8 + sz + (sz & 1);
    }
    assert(!pcm.empty());
  } else {
    for (int i = 0; i < 16000; i++) pcm.push_back((int16_t)(8000 * __builtin_sin(i * 0.05)));
  }
  std::vector<uint8_t> out(pebble_adpcm::encodedWavBytes(pcm.size()));
  const size_t w = pebble_adpcm::encodeWav(pcm.data(), pcm.size(), 16000, out.data());
  assert(w == out.size());
  assert(out[20] == 0x11 && out[22] == 1);
  assert((out.size() - pebble_adpcm::kHeaderBytes) % pebble_adpcm::kBlockAlign == 0);
  // Edge cases: 0, 1, exactly one block, one block + 1.
  for (size_t n : {0u, 1u, 505u, 506u}) {
    std::vector<int16_t> p(n, 1234);
    std::vector<uint8_t> o(pebble_adpcm::encodedWavBytes(n));
    assert(pebble_adpcm::encodeWav(p.data(), n, 16000, o.data()) == o.size());
  }
  printf("samples %zu pcm bytes %zu -> adpcm wav %zu (%.1fx smaller)\n", pcm.size(), pcm.size() * 2, out.size(),
         (double)(pcm.size() * 2) / out.size());
  if (argc >= 3) {
    FILE *f = fopen(argv[2], "wb");
    fwrite(out.data(), 1, out.size(), f);
    fclose(f);
  }
  puts("ok");
}
