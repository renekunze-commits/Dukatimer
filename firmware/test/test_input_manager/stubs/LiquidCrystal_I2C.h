#pragma once

#include <stdint.h>

// The LCD is not accessed in the input test.
class LiquidCrystal_I2C {
public:
    LiquidCrystal_I2C(uint8_t, uint8_t, uint8_t) {}
};
