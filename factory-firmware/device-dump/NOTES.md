Live dump of this unit did not complete on 2026-09-05.

- esptool connected over USB-Serial/JTAG (`/dev/ttyACM0`, MAC `28:84:85:55:1F:20`).
- `flash-id` with `--no-stub` worked: ESP32-S3 rev v0.2, 8 MB PSRAM, 32 MB flash (`c8:4019`).
- Stub upload failed (`Serial data stream stopped`).
- ROM loader (`--no-stub`) cannot read past 16 MB, and a 16 MB read died on `Invalid head of packet (0xFF)`.

Retry after a USB replug, or hold BOOT while plugging in:

```bash
./scripts/dump-flash.sh /dev/ttyACM0
```

The official Waveshare image in `../official/` is the restore image.
