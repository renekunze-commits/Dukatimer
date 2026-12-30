#pragma once

#include "Arduino.h"
#include <Wire.h>

constexpr uint8_t AS7341_GAIN_16X = 0;
constexpr uint8_t AS7341_CHANNEL_480nm_F3 = 2;
constexpr uint8_t AS7341_CHANNEL_515nm_F4 = 3;
constexpr uint8_t AS7341_CHIP_ID = 0x09;
constexpr uint8_t AS7341_WHOAMI = 0x92;

class Adafruit_AS7341 {
public:
    bool begin(uint8_t, TwoWire *) {
        ++fake::sensorBeginCalls;
        return fake::sensorAvailable;
    }
    bool enableLED(bool enabled) {
        ++fake::sensorConfigCalls;
        fake::sensorLedEnabled = enabled;
        return fake::sensorConfigOk;
    }
    bool setATIME(uint8_t value) {
        ++fake::sensorConfigCalls;
        fake::sensorAtime = value;
        return fake::sensorConfigOk;
    }
    bool setASTEP(uint16_t value) {
        ++fake::sensorConfigCalls;
        fake::sensorAstep = value;
        return fake::sensorConfigOk;
    }
    bool setGain(uint8_t value) {
        ++fake::sensorConfigCalls;
        fake::sensorGain = value;
        return fake::sensorConfigOk;
    }
    void startReading() { m_readingState = 1; }
    bool getIsDataReady() { return fake::sensorReady; }
    bool checkReadingProgress() {
        if (!fake::sensorReady) return false;
        if (m_readingState == 1) {
            m_readingState = 2;
            return false;
        }
        if (m_readingState == 2) {
            m_readingState = 0;
            return true;
        }
        return false;
    }
    uint16_t getChannel(uint8_t channel) {
        if (channel == AS7341_CHANNEL_480nm_F3) return fake::sensorBlue;
        if (channel == AS7341_CHANNEL_515nm_F4) return fake::sensorGreen;
        return 0;
    }
    void getAllChannels(uint16_t *channels) {
        for (uint8_t i = 0; i < 12; ++i) channels[i] = 1;
    }

private:
    uint8_t m_readingState = 0;
};
