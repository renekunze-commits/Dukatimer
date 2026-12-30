#pragma once

#include <stddef.h>
#include <stdint.h>

#include <Arduino.h>

namespace fake {
inline bool probeAvailable = true;
inline bool displayAvailable = true;
inline uint16_t probeGreen = 20000;
inline uint16_t probeBlue = 10000;
inline uint16_t probeInfrared = 500;
}

class TwoWire {
public:
    bool begin(uint8_t, uint8_t, uint32_t clock) { return setClock(clock); }
    uint32_t getClock() const { return m_clock; }
    bool setClock(uint32_t clock) {
        m_clock = clock;
        return true;
    }
    void setTimeOut(uint16_t) {}

    void beginTransmission(uint8_t address) {
        m_address = address;
        m_written = 0;
    }

    size_t write(uint8_t value) {
        if (m_written++ == 0) {
            m_register = value & 0x1f;
        }
        return 1;
    }

    uint8_t endTransmission(bool = true) {
        if ((m_address == 0x29 && !fake::probeAvailable) ||
            (m_address == 0x27 && !fake::displayAvailable)) {
            return 4;
        }
        return 0;
    }

    size_t requestFrom(uint16_t address, size_t length, bool) {
        if (address != 0x29 || !fake::probeAvailable || length > sizeof(m_readBuffer)) {
            return 0;
        }
        for (size_t i = 0; i < sizeof(m_readBuffer); ++i) {
            m_readBuffer[i] = 0;
        }
        if (m_register == 0x12) {
            m_readBuffer[0] = 0x50;
        } else if (m_register == 0x13) {
            m_readBuffer[0] = 1;
        } else if (m_register == 0x14) {
            const uint16_t visible = (fake::color & 0xff) ? fake::probeBlue : fake::probeGreen;
            m_readBuffer[0] = static_cast<uint8_t>(visible);
            m_readBuffer[1] = static_cast<uint8_t>(visible >> 8);
            m_readBuffer[2] = static_cast<uint8_t>(fake::probeInfrared);
            m_readBuffer[3] = static_cast<uint8_t>(fake::probeInfrared >> 8);
        }
        m_readLength = length;
        m_readPosition = 0;
        return length;
    }

    int available() const { return static_cast<int>(m_readLength - m_readPosition); }
    int read() { return m_readBuffer[m_readPosition++]; }

private:
    uint32_t m_clock = 0;
    uint8_t m_address = 0;
    uint8_t m_register = 0;
    uint8_t m_written = 0;
    uint8_t m_readBuffer[4] = {};
    size_t m_readLength = 0;
    size_t m_readPosition = 0;
};

inline TwoWire Wire;
inline TwoWire Wire1;
