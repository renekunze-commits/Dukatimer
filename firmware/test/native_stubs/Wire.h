#pragma once

#include <stddef.h>
#include <stdint.h>

class TwoWire {
public:
    bool begin(uint8_t, uint8_t, uint32_t clock) { return setClock(clock); }
    uint32_t getClock() const { return m_clock; }
    bool setClock(uint32_t clock) {
        m_clock = clock;
        return true;
    }
    void beginTransmission(uint8_t) {}
    uint8_t endTransmission(bool = true) { return 2; }
    size_t write(uint8_t) { return 1; }
    size_t requestFrom(uint16_t, size_t, bool) { return 0; }
    int read() { return -1; }

private:
    uint32_t m_clock = 0;
};
inline TwoWire Wire;
inline TwoWire Wire1;
