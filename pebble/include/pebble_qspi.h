#pragma once
// Async ping-pong QSPI DMA DataBus for the Waveshare 1.75" CO5300 466x466 AMOLED.
// Drop-in replacement for Arduino_ESP32QSPI (implements Arduino_DataBus so
// Arduino_CO5300 and Arduino_Canvas work identically for Settings/OTA/sleep),
// while eliminating its three biggest frame-rate bottlenecks:
//   1. Uses 2 x 16 KB internal DMA ping-pong buffers (8192 px/chunk instead of
//      Arduino_ESP32QSPI's 1024 px = 2 KB polling chunks).
//   2. Uses spi_device_queue_trans (queue_size = 2) so CPU RGB565 byte-swapping
//      of chunk N+1 overlaps 100% with QSPI DMA transmitting chunk N.
//   3. Packs arbitrary native sub-rects (nx, ny, nw, nh) contiguously into the
//      16 KB DMA buffers before transmitting, eliminating the 466-transaction
//      CS-toggle penalty when gRot == 1 (90 deg) or 3 (270 deg).
//   4. Uses Xtensa LX7 PIE SIMD (pebble_simd::bswap16Pixels) for byte-swapping.
#if defined(ARDUINO) && defined(ESP32)

#include <Arduino_DataBus.h>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <cstring>
#include "ui_glass_simd.h"

class PebbleQSPI : public Arduino_DataBus {
 public:
  // 4096 pixels = 8 KB per ping-pong buffer (16 KB internal DMA RAM total),
  // leaving ample contiguous MALLOC_CAP_DMA headroom for Wi-Fi/TLS/BLE while
  // keeping QSPI bursts >400 us for full CPU <-> DMA overlap.
  static constexpr size_t kChunkPixels = 4096;
  static constexpr size_t kChunkBytes = kChunkPixels * 2;
  static constexpr int32_t kDefaultFreqHz = 40000000;

  PebbleQSPI(int8_t cs, int8_t sck, int8_t d0, int8_t d1, int8_t d2, int8_t d3)
      : _cs(cs), _sck(sck), _d0(d0), _d1(d1), _d2(d2), _d3(d3) {}

  bool begin(int32_t speed = GFX_NOT_DEFINED, int8_t dataMode = GFX_NOT_DEFINED) override {
    _speed = (speed <= GFX_NOT_DEFINED) ? kDefaultFreqHz : speed;
    _dataMode = (dataMode == GFX_NOT_DEFINED) ? SPI_MODE0 : dataMode;

    pinMode(_cs, OUTPUT);
    digitalWrite(_cs, HIGH);
    if (_cs >= 32) {
      _csMask = digitalPinToBitMask(_cs);
      _csSet = (PORTreg_t)GPIO_OUT1_W1TS_REG;
      _csClr = (PORTreg_t)GPIO_OUT1_W1TC_REG;
    } else if (_cs != GFX_NOT_DEFINED) {
      _csMask = digitalPinToBitMask(_cs);
      _csSet = (PORTreg_t)GPIO_OUT_W1TS_REG;
      _csClr = (PORTreg_t)GPIO_OUT_W1TC_REG;
    }

    if (speed != GFX_SKIP_DATABUS_UNDERLAYING_BEGIN) {
      spi_bus_config_t buscfg = {};
      buscfg.mosi_io_num = _d0;
      buscfg.miso_io_num = _d1;
      buscfg.sclk_io_num = _sck;
      buscfg.quadwp_io_num = _d2;
      buscfg.quadhd_io_num = _d3;
      buscfg.data4_io_num = -1;
      buscfg.data5_io_num = -1;
      buscfg.data6_io_num = -1;
      buscfg.data7_io_num = -1;
      buscfg.max_transfer_sz = kChunkBytes + 16;
      buscfg.flags = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_GPIO_PINS;
      buscfg.isr_cpu_id = ESP_INTR_CPU_AFFINITY_AUTO;
      buscfg.intr_flags = 0;
      if (spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO) != ESP_OK) return false;
    }

    spi_device_interface_config_t devcfg = {};
    devcfg.command_bits = 8;
    devcfg.address_bits = 24;
    devcfg.dummy_bits = 0;
    devcfg.mode = uint8_t(_dataMode);
    devcfg.clock_source = SPI_CLK_SRC_DEFAULT;
    devcfg.clock_speed_hz = _speed;
    devcfg.spics_io_num = -1;
    devcfg.flags = SPI_DEVICE_HALFDUPLEX;
    devcfg.queue_size = 2;
    if (spi_bus_add_device(SPI2_HOST, &devcfg, &_handle) != ESP_OK) return false;

    spi_device_acquire_bus(_handle, portMAX_DELAY);

    for (int i = 0; i < 2; ++i) {
      _buf[i] = static_cast<uint16_t *>(
          heap_caps_aligned_alloc(16, kChunkBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
      if (!_buf[i]) return false;
      std::memset(&_txExt[i], 0, sizeof(_txExt[i]));
    }
    std::memset(&_cmdExt, 0, sizeof(_cmdExt));
    return true;
  }

  void beginWrite() override {}
  void endWrite() override {}

  void writeCommand(uint8_t c) override {
    csLow();
    _cmdExt.base.flags = SPI_TRANS_MULTILINE_CMD | SPI_TRANS_MULTILINE_ADDR;
    _cmdExt.base.cmd = 0x02;
    _cmdExt.base.addr = uint32_t(c) << 8;
    _cmdExt.base.tx_buffer = nullptr;
    _cmdExt.base.length = 0;
    pollCmd();
    csHigh();
  }

  void writeCommand16(uint16_t c) override {
    csLow();
    _cmdExt.base.flags = SPI_TRANS_MULTILINE_CMD | SPI_TRANS_MULTILINE_ADDR;
    _cmdExt.base.cmd = 0x02;
    _cmdExt.base.addr = c;
    _cmdExt.base.tx_buffer = nullptr;
    _cmdExt.base.length = 0;
    pollCmd();
    csHigh();
  }

  void writeCommandBytes(uint8_t *data, uint32_t len) override {
    csLow();
    while (len) {
      const uint32_t n = len > kChunkBytes ? uint32_t(kChunkBytes) : len;
      std::memcpy(_buf[0], data, n);
      _cmdExt.base.flags = SPI_TRANS_MULTILINE_CMD | SPI_TRANS_MULTILINE_ADDR;
      _cmdExt.base.tx_buffer = _buf[0];
      _cmdExt.base.length = n << 3;
      pollCmd();
      len -= n;
      data += n;
    }
    csHigh();
  }

  void write(uint8_t d) override {
    csLow();
    _cmdExt.base.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_MODE_QIO;
    _cmdExt.base.cmd = 0x32;
    _cmdExt.base.addr = 0x003C00;
    _cmdExt.base.tx_data[0] = d;
    _cmdExt.base.length = 8;
    pollCmd();
    csHigh();
  }

  void write16(uint16_t d) override {
    csLow();
    _cmdExt.base.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_MODE_QIO;
    _cmdExt.base.cmd = 0x32;
    _cmdExt.base.addr = 0x003C00;
    _cmdExt.base.tx_data[0] = uint8_t(d >> 8);
    _cmdExt.base.tx_data[1] = uint8_t(d);
    _cmdExt.base.length = 16;
    pollCmd();
    csHigh();
  }

  void writeC8D8(uint8_t c, uint8_t d) override {
    csLow();
    _cmdExt.base.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_MULTILINE_CMD | SPI_TRANS_MULTILINE_ADDR;
    _cmdExt.base.cmd = 0x02;
    _cmdExt.base.addr = uint32_t(c) << 8;
    _cmdExt.base.tx_data[0] = d;
    _cmdExt.base.length = 8;
    pollCmd();
    csHigh();
  }

  void writeC8D16(uint8_t c, uint16_t d) override {
    csLow();
    _cmdExt.base.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_MULTILINE_CMD | SPI_TRANS_MULTILINE_ADDR;
    _cmdExt.base.cmd = 0x02;
    _cmdExt.base.addr = uint32_t(c) << 8;
    _cmdExt.base.tx_data[0] = uint8_t(d >> 8);
    _cmdExt.base.tx_data[1] = uint8_t(d);
    _cmdExt.base.length = 16;
    pollCmd();
    csHigh();
  }

  void writeC8D16D16(uint8_t c, uint16_t d1, uint16_t d2) override {
    csLow();
    _cmdExt.base.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_MULTILINE_CMD | SPI_TRANS_MULTILINE_ADDR;
    _cmdExt.base.cmd = 0x02;
    _cmdExt.base.addr = uint32_t(c) << 8;
    _cmdExt.base.tx_data[0] = uint8_t(d1 >> 8);
    _cmdExt.base.tx_data[1] = uint8_t(d1);
    _cmdExt.base.tx_data[2] = uint8_t(d2 >> 8);
    _cmdExt.base.tx_data[3] = uint8_t(d2);
    _cmdExt.base.length = 32;
    pollCmd();
    csHigh();
  }

  void writeC8D16D16Split(uint8_t c, uint16_t d1, uint16_t d2) override {
    writeC8D16D16(c, d1, d2);
  }

  void writeC8Bytes(uint8_t c, uint8_t *data, uint32_t len) {
    csLow();
    std::memcpy(_buf[0], data, len);
    _cmdExt.base.flags = SPI_TRANS_MULTILINE_CMD | SPI_TRANS_MULTILINE_ADDR;
    _cmdExt.base.cmd = 0x02;
    _cmdExt.base.addr = uint32_t(c) << 8;
    _cmdExt.base.tx_buffer = _buf[0];
    _cmdExt.base.length = len << 3;
    pollCmd();
    csHigh();
  }

  void writeRepeat(uint16_t p, uint32_t len) override {
    const uint16_t be = uint16_t((p >> 8) | (p << 8));
    const size_t fillN = len < kChunkPixels ? len : kChunkPixels;
    for (size_t i = 0; i < fillN; ++i) _buf[0][i] = be;
    csLow();
    bool first = true;
    while (len) {
      const uint32_t n = len > kChunkPixels ? uint32_t(kChunkPixels) : len;
      _cmdExt.base.flags = first
          ? SPI_TRANS_MODE_QIO
          : (SPI_TRANS_MODE_QIO | SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR | SPI_TRANS_VARIABLE_DUMMY);
      if (first) {
        _cmdExt.base.cmd = 0x32;
        _cmdExt.base.addr = 0x003C00;
        first = false;
      }
      _cmdExt.base.tx_buffer = _buf[0];
      _cmdExt.base.length = n << 4;
      pollCmd();
      len -= n;
    }
    csHigh();
  }

  // Ping-pong async DMA pixel stream with PIE SIMD byte-swap.
  void writePixels(uint16_t *data, uint32_t len) override {
    if (!len) return;
    csLow();
    bool first = true;
    int slot = 0;
    int inFlight = 0;

    while (len) {
      if (inFlight >= 2) {
        waitOne();
        --inFlight;
      }
      const uint32_t n = len > kChunkPixels ? uint32_t(kChunkPixels) : len;
      pebble_simd::bswap16Pixels(_buf[slot], data, n);
      queueChunk(slot, n, first);
      first = false;
      ++inFlight;
      slot ^= 1;
      data += n;
      len -= n;
    }
    while (inFlight > 0) {
      waitOne();
      --inFlight;
    }
    csHigh();
  }

  // --- Zero-PSRAM Overlapped Async Tile Pipeline ---
  // Usage per frame:
  //   for each dirty span (nw * nh <= kChunkPixels):
  //     uint16_t *buf = qspiBus->acquireTileBuffer();
  //     renderNativeTileBE(buf, ...);      // runs on CPU while previous span DMAs!
  //     qspiBus->submitTileAsync(panel, nr.x, nr.y, nr.w, nr.h, nr.w * nr.h);
  //   qspiBus->finishAsync();
  // Because render writes directly to internal-SRAM `_buf[_asyncSlot]` in
  // big-endian native scanline order, there is ZERO PSRAM framebuffer traffic
  // and ZERO byte-swap pass, and CPU rendering overlaps 100% with QSPI DMA.
  uint16_t *acquireTileBuffer() { return _buf[_asyncSlot]; }

  template <typename PanelT>
  void submitTileAsync(PanelT *panel, int nx, int ny, int nw, int nh) {
    const uint32_t pixels = uint32_t(nw) * uint32_t(nh);
    if (!pixels || pixels > kChunkPixels) return;
    if (_asyncInFlight) {
      spi_device_polling_end(_handle, portMAX_DELAY);
      csHigh();
      _asyncInFlight = false;
    }
    panel->writeAddrWindow(nx, ny, nw, nh);
    csLow();
    startChunkPoll(_asyncSlot, pixels);
    _asyncInFlight = true;
    _asyncSlot ^= 1;
  }

  void finishAsync() {
    if (_asyncInFlight) {
      spi_device_polling_end(_handle, portMAX_DELAY);
      csHigh();
      _asyncInFlight = false;
    }
  }

  // Fast 2D native sub-rect flusher: packs multiple rows of (nx, ny, nw, nh)
  // contiguously into the 16 KB ping-pong DMA buffers and streams them inside
  // ONE CS-low QSPI burst (eliminates 466-call penalty on rot 90 / 270!).
  // Caller must have already called panel->writeAddrWindow(nx, ny, nw, nh).
  void writeNativeRectPixels(const uint16_t *fb, int fbStride, int nx, int ny, int nw, int nh) {
    if (nw <= 0 || nh <= 0) return;
    if (nw == fbStride && nx == 0) {
      writePixels(const_cast<uint16_t *>(fb + ny * fbStride), uint32_t(nw) * uint32_t(nh));
      return;
    }
    csLow();
    bool first = true;
    int slot = 0;
    int inFlight = 0;
    size_t filled = 0;

    for (int row = 0; row < nh; ++row) {
      const uint16_t *src = fb + (ny + row) * fbStride + nx;
      int rem = nw;
      while (rem > 0) {
        const size_t space = kChunkPixels - filled;
        const size_t take = size_t(rem) < space ? size_t(rem) : space;
        pebble_simd::bswap16Pixels(_buf[slot] + filled, src, take);
        filled += take;
        src += take;
        rem -= int(take);
        if (filled == kChunkPixels) {
          queueChunk(slot, uint32_t(filled), first);
          first = false;
          ++inFlight;
          slot ^= 1;
          filled = 0;
          if (inFlight >= 2) {
            waitOne();
            --inFlight;
          }
        }
      }
    }
    if (filled > 0) {
      queueChunk(slot, uint32_t(filled), first);
      ++inFlight;
    }
    while (inFlight > 0) {
      waitOne();
      --inFlight;
    }
    csHigh();
  }

  void writeBytes(uint8_t *data, uint32_t len) override {
    if (!len) return;
    csLow();
    bool first = true;
    int slot = 0;
    int inFlight = 0;
    while (len) {
      if (inFlight >= 2) {
        waitOne();
        --inFlight;
      }
      const uint32_t n = len > kChunkBytes ? uint32_t(kChunkBytes) : len;
      std::memcpy(_buf[slot], data, n);
      auto &tx = _txExt[slot];
      std::memset(&tx, 0, sizeof(tx));
      tx.base.flags = first
          ? SPI_TRANS_MODE_QIO
          : (SPI_TRANS_MODE_QIO | SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR | SPI_TRANS_VARIABLE_DUMMY);
      if (first) {
        tx.base.cmd = 0x32;
        tx.base.addr = 0x003C00;
        first = false;
      }
      tx.base.tx_buffer = _buf[slot];
      tx.base.length = n << 3;
      spi_device_queue_trans(_handle, &tx.base, portMAX_DELAY);
      ++inFlight;
      slot ^= 1;
      data += n;
      len -= n;
    }
    while (inFlight > 0) {
      waitOne();
      --inFlight;
    }
    csHigh();
  }

  void batchOperation(const uint8_t *ops, size_t len) override {
    uint8_t tmp[64];
    for (size_t i = 0; i < len; ++i) {
      uint8_t l = 0;
      switch (ops[i]) {
        case BEGIN_WRITE: beginWrite(); break;
        case WRITE_COMMAND_8: writeCommand(ops[++i]); break;
        case WRITE_COMMAND_16: {
          uint16_t v = (uint16_t(ops[i + 1]) << 8) | ops[i + 2];
          i += 2;
          writeCommand16(v);
        } break;
        case WRITE_DATA_8: write(ops[++i]); break;
        case WRITE_DATA_16: {
          uint16_t v = (uint16_t(ops[i + 1]) << 8) | ops[i + 2];
          i += 2;
          write16(v);
        } break;
        case WRITE_BYTES:
          l = ops[++i];
          std::memcpy(tmp, ops + i + 1, l);
          i += l;
          writeBytes(tmp, l);
          break;
        case WRITE_C8_D8:
          l = ops[++i];
          writeC8D8(l, ops[++i]);
          break;
        case WRITE_C8_D16: {
          uint8_t c = ops[++i];
          uint16_t v = (uint16_t(ops[i + 1]) << 8) | ops[i + 2];
          i += 2;
          writeC8D16(c, v);
        } break;
        case WRITE_C8_BYTES: {
          uint8_t c = ops[++i];
          l = ops[++i];
          std::memcpy(tmp, ops + i + 1, l);
          i += l;
          writeC8Bytes(c, tmp, l);
        } break;
        case END_WRITE: endWrite(); break;
        case DELAY: delay(ops[++i]); break;
        default: break;
      }
    }
  }

 private:
  int8_t _cs, _sck, _d0, _d1, _d2, _d3;
  PORTreg_t _csSet = nullptr, _csClr = nullptr;
  uint32_t _csMask = 0;
  spi_device_handle_t _handle = nullptr;
  spi_transaction_ext_t _cmdExt{};
  spi_transaction_ext_t _txExt[2]{};
  uint16_t *_buf[2] = {nullptr, nullptr};
  int _asyncSlot = 0;
  bool _asyncInFlight = false;

  inline void csHigh() { *_csSet = _csMask; }
  inline void csLow() { *_csClr = _csMask; }

  inline void pollCmd() {
    spi_device_polling_start(_handle, &_cmdExt.base, portMAX_DELAY);
    spi_device_polling_end(_handle, portMAX_DELAY);
  }

  inline void startChunkPoll(int slot, uint32_t pixels) {
    auto &tx = _txExt[slot];
    tx.base.flags = SPI_TRANS_MODE_QIO;
    tx.base.cmd = 0x32;
    tx.base.addr = 0x003C00;
    tx.base.tx_buffer = _buf[slot];
    tx.base.rx_buffer = nullptr;
    tx.base.length = pixels << 4;
    tx.base.rxlength = 0;
    spi_device_polling_start(_handle, &tx.base, portMAX_DELAY);
  }

  inline void queueChunk(int slot, uint32_t pixels, bool first) {
    auto &tx = _txExt[slot];
    std::memset(&tx, 0, sizeof(tx));
    tx.base.flags = first
        ? SPI_TRANS_MODE_QIO
        : (SPI_TRANS_MODE_QIO | SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR | SPI_TRANS_VARIABLE_DUMMY);
    if (first) {
      tx.base.cmd = 0x32;
      tx.base.addr = 0x003C00;
    }
    tx.base.tx_buffer = _buf[slot];
    tx.base.length = pixels << 4;
    spi_device_queue_trans(_handle, &tx.base, portMAX_DELAY);
  }

  inline void waitOne() {
    spi_transaction_t *done = nullptr;
    spi_device_get_trans_result(_handle, &done, portMAX_DELAY);
  }
};

#endif  // defined(ARDUINO) && defined(ESP32)
