#pragma once

// 8-LED WS2812 status ring driven by the ESP32-S3 RMT peripheral.
// Ported from the ESP-IDF status_rgb.c of the sibling project.

enum RgbState {
    RGB_OFF,
    RGB_WHITE,
    RGB_YELLOW,
    RGB_GREEN,
    RGB_BLUE,
    RGB_RED,
    RGB_MAGENTA,
};

bool rgbInit();
bool rgbSet(RgbState state);
