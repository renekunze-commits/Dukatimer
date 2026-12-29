#pragma once

#include <stddef.h>
#include <stdint.h>

#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace fake_nvs {
inline std::map<std::string, std::vector<uint8_t>> values;
inline bool failOpen = false;
inline bool failWrite = false;
}

class Preferences {
public:
    bool begin(const char *name, bool readOnly = false) {
        if (fake_nvs::failOpen) {
            return false;
        }
        m_prefix = std::string(name) + ":";
        m_readOnly = readOnly;
        return true;
    }
    void end() {}

    bool isKey(const char *key) const {
        return fake_nvs::values.find(m_prefix + key) != fake_nvs::values.end();
    }

    size_t getBytesLength(const char *key) const {
        const auto it = fake_nvs::values.find(m_prefix + key);
        return it == fake_nvs::values.end() ? 0 : it->second.size();
    }

    size_t getBytes(const char *key, void *out, size_t length) const {
        const auto it = fake_nvs::values.find(m_prefix + key);
        if (it == fake_nvs::values.end() || it->second.size() != length) {
            return 0;
        }
        std::memcpy(out, it->second.data(), length);
        return length;
    }

    size_t putBytes(const char *key, const void *value, size_t length) {
        if (m_readOnly || fake_nvs::failWrite) {
            return 0;
        }
        const auto *bytes = static_cast<const uint8_t *>(value);
        fake_nvs::values[m_prefix + key] = std::vector<uint8_t>(bytes, bytes + length);
        return length;
    }

    uint8_t getUChar(const char *key, uint8_t fallback = 0) const {
        uint8_t value = fallback;
        return getBytes(key, &value, sizeof(value)) == sizeof(value) ? value : fallback;
    }

    size_t putUChar(const char *key, uint8_t value) {
        return putBytes(key, &value, sizeof(value));
    }

private:
    std::string m_prefix;
    bool m_readOnly = false;
};
