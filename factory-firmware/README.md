# Factory firmware

Stock ESP-Brookesia image for the Waveshare **ESP32-S3-Touch-AMOLED-1.75C**. Flash this to undo our custom pebble firmware.

## `official/`

Waveshare’s published recovery image:

| | |
| --- | --- |
| File | `ESP32-S3-Touch-AMOLED-1.75C-FactoryOnly-260114.bin` |
| Size | 33,488,896 bytes (`0x1FF0000`) |
| SHA-256 | `46e65fb708f325f6830d6f14ecbba3d357dbdab6a939e13fdf2206e147c063d2` |
| Source | https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75C/tree/main/Firmware |

If the `.bin` is missing (GitHub will not always store a 32 MiB blob), fetch it:

```bash
./scripts/fetch-official-firmware.sh
```

Restore at flash offset `0x0`:

```bash
./scripts/restore-factory.sh /dev/ttyACM0
```

USB-Serial/JTAG on this board is flaky with esptool’s stub. The restore script uses `--no-stub`. If write fails, hold **BOOT**, tap **PWR**, release **BOOT**, then rerun.

## `device-dump/`

A live 32 MiB read of this unit (`MAC 28:84:85:55:1F:20`) is the goal. USB-Serial/JTAG here would not upload esptool’s stub (needed for flash > 16 MB); the ROM loader also choked on serial noise. Retry with:

```bash
./scripts/dump-flash.sh /dev/ttyACM0
```

Prefer `official/` for a clean restore. A device dump is only useful if we need this unit’s NVS / unique state.

## Chip ID from the connected board

| | |
| --- | --- |
| Chip | ESP32-S3 (QFN56) revision v0.2 |
| PSRAM | 8 MB embedded |
| Flash | 32 MB, manufacturer `c8`, device `4019`, quad, 3.3 V |
| USB | USB-Serial/JTAG (`303a:1001`) |
| Serial | `/dev/ttyACM0` |
| MAC | `28:84:85:55:1F:20` |
