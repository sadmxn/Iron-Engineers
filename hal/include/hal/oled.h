// oled.h
// 0.96" 128x64 SSD1306 OLED (blue-yellow) on the shared I2C bus.
// Text is drawn into a RAM framebuffer, then Oled_flush() sends it.
//
// The screen is 8 text lines (pages) of 21 characters each:
//   lines 0-1 : yellow band (header / session state)
//   lines 2-7 : blue area   (reps, velocity, arch, menu)
//
// Call I2cBus_init(1) (Carter's shared I2C module) before Oled_init().
#ifndef HAL_OLED_H
#define HAL_OLED_H

#include <stdbool.h>
#include <stdint.h>

#define OLED_ADDR_DEFAULT 0x3C     // some modules use 0x3D; check i2cdetect
#define OLED_WIDTH        128
#define OLED_HEIGHT       64
#define OLED_LINES        8
#define OLED_CHARS_PER_LINE 21

bool Oled_init(uint8_t addr);
void Oled_clear(void);                                  // framebuffer only
void Oled_drawText(int line, const char *text);         // replaces that line
void Oled_drawTextInverted(int line, const char *text); // highlighted line (menus)
void Oled_drawTextLarge(int line, const char *text);    // 2x size: uses line and line+1,
                                                        // 10 characters across
void Oled_invertLine(int line);                         // flip pixels (flashing alerts)
bool Oled_flush(void);                                  // send framebuffer
void Oled_cleanup(void);                                // blank and turn off

#endif
