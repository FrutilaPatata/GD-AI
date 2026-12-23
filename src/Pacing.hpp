#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace gdai {
class Pacing {
    double m_speed = 10.0;
    double m_credit = 0.0;
    bool m_paused = false;
    bool m_skipResumeDelta = false;
public:
    void setSpeed(double speed) {
        if (!std::isfinite(speed) || speed < 0.0) throw std::invalid_argument("invalid search speed");
        m_speed = speed;
        m_credit = 0.0;
    }
    double speed() const { return m_speed; }
    bool maximum() const { return m_speed == 0.0; }
    bool paused() const { return m_paused; }
    void pause() { m_paused = true; m_credit = 0.0; }
    void resume() { m_paused = false; m_skipResumeDelta = true; }
    bool beginFrame(double dt) {
        if (m_paused || !std::isfinite(dt) || dt <= 0.0) return false;
        if (m_skipResumeDelta) {
            m_skipResumeDelta = false;
            return false; // The first scheduler delta can include paused time.
        }
        if (!maximum()) {
            double added = dt * m_speed;
            double largest = std::numeric_limits<double>::max();
            m_credit = !std::isfinite(added) || added > largest - m_credit ? largest : m_credit + added;
        }
        return true;
    }
    bool takeUpdate(double dt) {
        if (m_paused || !std::isfinite(dt) || dt <= 0.0) return false;
        if (maximum()) return true; // Caller yields according to its CPU budget.
        if (m_credit + 1e-12 < dt) return false;
        m_credit = std::max(0.0, m_credit - dt);
        return true;
    }
};
}
