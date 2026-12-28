#pragma once

// Status display for the Waveshare ESP32-S3-LCD-0.85 (GC9107 128x128 IPS).
// Ported from the ESP-IDF project (lcd.c + main.c draw/label).

#include "leds.h"

constexpr int LCD_WIDTH  = 128;
constexpr int LCD_HEIGHT = 128;

struct StatusPanel {
    bool flash_ok;
    bool ram_ok;
    bool lcd_ok;
    bool rgb_ok;
    bool leds_on;
    const char *message;
    RgbState color;
    const char *hint;
};

bool lcdInit();
void drawPanel(const StatusPanel &p);
void drawPage(const char *title, const char *top, const char *middle,
              const char *bottom, const char *hint, int selected = -1);
