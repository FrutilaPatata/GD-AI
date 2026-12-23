#pragma once
#include <cstdint>
#include <optional>

namespace gdai {
// Global per mod, never reset with a Session: old callbacks cannot match a
// new run even when the same PlayLayer address is reused.
class DeferredGate {
    uint64_t m_serial = 0;
    bool m_pending = false;
public:
    std::optional<uint64_t> request() {
        if (m_pending) return std::nullopt;
        m_pending = true;
        return ++m_serial;
    }
    bool take(uint64_t ticket) {
        if (!m_pending || ticket != m_serial) return false;
        m_pending = false;
        return true;
    }
    void cancel() { ++m_serial; m_pending = false; }
};
}
