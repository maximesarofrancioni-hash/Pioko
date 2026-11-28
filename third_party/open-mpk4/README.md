# open-mpk4 display library (vendored)

From [giusmarci/open-mpk4](https://github.com/giusmarci/open-mpk4) (MIT, see LICENSE and NOTICE), commit 14b01b4,
`firmware/src`: `gfx.c` / `gfx.h` (primitives, 3x5 dot-matrix font, themes) and `ui/ui_boot.c` with its headers.
Changes: `board.h` sets the canvas to Pyoko's 150 x 112 (`LCD_W`, `LCD_H`) instead of 160 x 80, and `ui/ui_model.h`
includes `core/wheelfx.h` (from `firmware/core`) from its place here.

Pyoko's screens (`web/screen/fl_ui.c`) draw with it, in the page (WebAssembly) and on the Pi 4, which sends the frames
to the ESP32-S3 display (`esp32/`).
