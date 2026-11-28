/* pyoko_link.h - the Pi 4 -> ESP32-S3 display link, shared by both sides (src/display_link.cpp, esp32/main/main.c).
 *
 * SPI mode 0, the Pi master (SPI0: SCLK GPIO11, MOSI GPIO10, CE0 GPIO8), the ESP32-S3 slave. The Pi sends the rows of
 * its 150 x 112 RGB565 canvas that changed since the last frame, in packets of a fixed size. Before each packet it
 * waits for HANDSHAKE (ESP32 -> Pi GPIO25) to be high: the ESP32 raises it when it has a receive buffer queued, so no
 * packet is lost and the Pi never blocks on a missing display.
 *
 * Packet (PYOKO_LINK_PACKET bytes, always all of them):
 *   0 'P', 1 'Y', 2 first row, 3 rows in it (1..8), 4 flags, 5 sequence number, 6..7 sum of the pixel bytes (LE),
 *   8.. the rows, PYOKO_LINK_W * 2 bytes each, as the canvas holds them (RGB565, big-endian, the panel's order).
 * Flags: bit 0 the frame's last packet (draw now), bit 1 a full frame follows (the Pi starts one after a timeout
 * and every few seconds, so a display plugged in or reset late catches up). */
#ifndef PYOKO_LINK_H
#define PYOKO_LINK_H

#define PYOKO_LINK_W        150
#define PYOKO_LINK_H        112
#define PYOKO_LINK_ROWS     8
#define PYOKO_LINK_HEADER   8
#define PYOKO_LINK_PACKET   (PYOKO_LINK_HEADER + PYOKO_LINK_ROWS * PYOKO_LINK_W * 2)   /* 2408, a multiple of 4 */
#define PYOKO_LINK_HZ       16000000u   /* SPI clock: 2408 bytes in 1.2 ms */

#define PYOKO_LINK_END      0x01
#define PYOKO_LINK_FULL     0x02

#endif
