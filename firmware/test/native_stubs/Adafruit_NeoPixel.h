#pragma once

#include "Arduino.h"

constexpr uint8_t NEO_GRB = 0;
constexpr uint8_t NEO_KHZ800 = 0;

class Adafruit_NeoPixel {
public:
    Adafruit_NeoPixel(uint16_t, uint8_t, uint8_t) {}
    void begin() {}
    uint8_t *getPixels() { return m_pixel; }
    uint32_t Color(uint8_t r, uint8_t g, uint8_t b) {
        return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b;
    }
    void fill(uint32_t color, uint16_t, uint16_t) { fake::color = color; }
    void show() {}
private:
    uint8_t m_pixel[3] = {};
};
