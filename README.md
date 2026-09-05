# grok-pebble

Kid-friendly Grok voice pebble for the **Waveshare ESP32-S3-Touch-AMOLED-1.75C**.

Hold **BOOT** to talk, release to send, hear Grok answer on the speaker. Parents use the web app for chat history and settings. An iOS companion comes later.

This firmware **replaces** the stock ESP-Brookesia launcher. Stock is saved under `factory-firmware/` so we can restore it.

## Hardware

- Board: ESP32-S3-Touch-AMOLED-1.75C (CNC aluminum case)
- MCU: ESP32-S3R8, 8 MB PSRAM, 32 MB flash
- Display: 1.75" 466×466 AMOLED (CO5300)
- Touch: CST9217
- Audio: dual mics (ES7210) + speaker (ES8311)
- IMU: QMI8658
- PMU: AXP2101
- USB: native Serial/JTAG (`/dev/ttyACM0`, VID:PID `303a:1001`)

## Layout

| Path | What |
| --- | --- |
| `factory-firmware/` | Stock recovery image + a dump of this unit |
| `pebble/` | Custom ESP32 firmware (PTT → Grok → speaker) |
| `web/` | Parent web app (history, persona, quiet hours) |
| `scripts/` | Flash, dump, and restore helpers |

## Restore stock firmware

```bash
./scripts/restore-factory.sh /dev/ttyACM0
```

That writes the official Waveshare factory image at flash offset `0x0`.
