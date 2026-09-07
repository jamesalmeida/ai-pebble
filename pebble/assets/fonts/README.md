# UI fonts

Atkinson Hyperlegible Regular and Bold, copyright 2020 Braille Institute of America, Inc., licensed under the [SIL Open Font License 1.1](OFL.txt).

Source: [Google Fonts' Atkinson Hyperlegible directory](https://github.com/google/fonts/tree/main/ofl/atkinsonhyperlegible), downloaded September 6, 2026. The TTFs are kept here for reproducible offline generation, not loaded at runtime.

Run `python3 scripts/build-ui-font.py` from the repository root with Pillow installed (generated with 12.3.0). This writes `pebble/include/ui_font_data.h`: 18/22/28 px regular and 30 px bold, 2-bit coverage, ASCII, Latin-1, common typographic punctuation and minus. Glyph lookup supports UTF-8; unsupported codepoints display one question mark. All glyph data stays in flash. Firmware draws precomputed horizontal coverage runs into the existing PSRAM canvas; it has no runtime font engine or new heap allocation for text.
