#!/usr/bin/env python3
"""esptool wrapper with 64-byte USB-Serial/JTAG packets.

ESP32-S3 ROM USB-JTAG on the 1.75C dies after a few 1KiB FLASH_DATA blocks
(`No more data to read from the serial port`). Keep RAM/flash blocks at 64 bytes.
"""
from esptool.loader import ESPLoader
from esptool.targets.esp32s3 import ESP32S3ROM, ESP32S3StubLoader

BLOCK = 0x40
for cls in (ESPLoader, ESP32S3ROM, ESP32S3StubLoader):
    cls.FLASH_WRITE_SIZE = BLOCK
    cls.ESP_RAM_BLOCK = BLOCK

import esptool

if __name__ == "__main__":
    esptool._main()
