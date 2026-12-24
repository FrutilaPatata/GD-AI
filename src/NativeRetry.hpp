#pragma once
#include <cmath>
namespace gdai {
class NativeRetry {
    enum class Phase { Playing, Dying, Scored } m_phase = Phase::Playing;
    double m_wait = 0;
public:
    bool beginDeath() {
        if (waiting()) return false;
        m_phase = Phase::Dying; m_wait = 0;
        return true;
    }
    bool waiting() const { return m_phase != Phase::Playing; }
    bool takeResult() {
        if (m_phase != Phase::Dying) return false;
        m_phase = Phase::Scored;
        return true;
    }
    // Vanilla retries normally arrive after the death animation. Do not force
    // a second reset if auto-retry is disabled or another mod prevents it.
    bool tick(double dt) {
        if (waiting() && std::isfinite(dt) && dt > 0) m_wait += dt;
        return waiting() && m_wait >= 5.0;
    }
    void reset() { m_phase = Phase::Playing; m_wait = 0; }
};
}
