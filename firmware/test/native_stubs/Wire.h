#pragma once

#include <stdint.h>

class TwoWire {
public:
    void begin(uint8_t, uint8_t, uint32_t) {}
};
inline TwoWire Wire;
inline TwoWire Wire1;
