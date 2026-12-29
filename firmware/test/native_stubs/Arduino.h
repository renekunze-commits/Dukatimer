#pragma once

#include <stdarg.h>
#include <stdint.h>
#include <string.h>

#define F(text) text
#define LOW 0
#define HIGH 1
#define OUTPUT 1
#define INPUT_PULLUP 2
#define CHANGE 3
#define NOT_AN_INTERRUPT (-1)
#define IRAM_ATTR
#define DRAM_ATTR
#define portMUX_INITIALIZER_UNLOCKED 0

using portMUX_TYPE = int;

namespace fake {
inline uint32_t now = 0;
inline uint32_t color = 0;
inline uint8_t pins[64] = {};
inline uint8_t pinModes[64] = {};
inline void (*interruptHandlers[64])(void *) = {};
inline void *interruptArgs[64] = {};
inline bool sensorAvailable = false;
inline bool sensorReady = false;
inline bool sensorConfigOk = true;
inline uint32_t sensorBeginCalls = 0;
inline uint32_t sensorConfigCalls = 0;
inline bool sensorLedEnabled = false;
inline uint8_t sensorAtime = 0;
inline uint16_t sensorAstep = 0;
inline uint8_t sensorGain = 0;
inline uint16_t sensorBlue = 1;
inline uint16_t sensorGreen = 1;
inline void (*delayHook)() = nullptr;
}

inline uint32_t millis() { return fake::now; }
inline void delay(uint32_t ms) {
    fake::now += ms;
    if (fake::delayHook) fake::delayHook();
}
inline void pinMode(uint8_t pin, uint8_t mode) { fake::pinModes[pin] = mode; }
inline int digitalRead(uint8_t pin) { return fake::pins[pin]; }
inline void digitalWrite(uint8_t pin, uint8_t level) { fake::pins[pin] = level; }
inline int digitalPinToInterrupt(uint8_t pin) { return pin; }
inline void attachInterruptArg(int pin, void (*handler)(void *), void *arg, int) {
    fake::interruptHandlers[pin] = handler;
    fake::interruptArgs[pin] = arg;
}
inline void portENTER_CRITICAL_ISR(portMUX_TYPE *) {}
inline void portEXIT_CRITICAL_ISR(portMUX_TYPE *) {}
inline void portENTER_CRITICAL(portMUX_TYPE *) {}
inline void portEXIT_CRITICAL(portMUX_TYPE *) {}
inline void ledcSetup(uint8_t, uint16_t, uint8_t) {}
inline void ledcAttachPin(uint8_t, uint8_t) {}
inline void ledcWriteTone(uint8_t, uint16_t) {}

struct FakeSerial {
    void (*printfHook)(const char *, va_list) = nullptr;

    void begin(uint32_t) {}
    int available() { return 0; }
    int read() { return -1; }
    void print(const char *) {}
    void println(const char * = "") {}
    void printf(const char *format, ...) {
        if (printfHook != nullptr) {
            va_list args;
            va_start(args, format);
            printfHook(format, args);
            va_end(args);
        }
    }
};
inline FakeSerial Serial;

struct FakeEsp {
    const char *getChipModel() const { return "native"; }
    int getChipRevision() const { return 0; }
    unsigned getCpuFreqMHz() const { return 0; }
};
inline FakeEsp ESP;
