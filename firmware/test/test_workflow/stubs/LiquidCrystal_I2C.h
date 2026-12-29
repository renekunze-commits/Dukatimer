#pragma once

#include <stddef.h>
#include <stdint.h>

namespace fake {
inline uint8_t lcd[4][20] = {};
}

class LiquidCrystal_I2C {
public:
    LiquidCrystal_I2C(uint8_t, uint8_t, uint8_t) {}
    void init() {}
    void backlight() {}
    void createChar(uint8_t, uint8_t *) {}
    void setCursor(uint8_t col, uint8_t row) {
        m_col = col;
        m_row = row;
    }
    size_t write(uint8_t value) {
        if (m_row < 4 && m_col < 20) {
            fake::lcd[m_row][m_col] = value;
        }
        ++m_col;
        return 1;
    }

private:
    uint8_t m_col = 0;
    uint8_t m_row = 0;
};
