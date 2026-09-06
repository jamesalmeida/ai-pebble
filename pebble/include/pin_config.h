#pragma once

#ifndef XPOWERS_CHIP_AXP2101
#define XPOWERS_CHIP_AXP2101
#endif

// AXP2101 sits on this I2C bus (SDA 15 / SCL 14). The 1.75C schematic
// labels AXP_IRQ at the PMU (chip pin 38) but does not route it to a
// usable ESP32 GPIO — GPIO26–35 are OPI PSRAM. Poll INTSTS over I2C.
// Do not digitalRead PWR; it is the AXP PEK, not a second BOOT_PIN.
// fw 24: light sleep + timer I2C poll (PEK INTSTS latches). Deep sleep
// cannot EXT-wake on PEK without that IRQ pin. BOOT (GPIO0) is RTC and
// GPIO-wakes so a BOOT+PWR chord is not stuck behind the timer.

#define LCD_SDIO0 4
#define LCD_SDIO1 5
#define LCD_SDIO2 6
#define LCD_SDIO3 7
#define LCD_SCLK  38
#define LCD_RESET  1
#define LCD_CS 12
#define LCD_WIDTH 466
#define LCD_HEIGHT 466

// TOUCH — CST9217 INT is GPIO 11 (RTC-capable, open-drain, idle HIGH).
// fw 27 / #61 used it as a light-sleep GPIO-wake. fw 32 / #96 does
// **not** — James: glass tap must not wake. Awake CST9217 still uses
// this INT; sleep only timer-wakes + BOOT (GPIO0).
#define IIC_SDA 15
#define IIC_SCL 14
#define TP_INT 11
#define TP_RST 2

#define PIN_ES7210_BCLK       9
#define PIN_ES7210_LRCK       45
#define PIN_ES7210_DIN        10
#define PIN_ES7210_MCLK       16
#define PIN_ES8311_DOUT       8

#define PA                    46
