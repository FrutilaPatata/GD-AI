#pragma once
#include "Agent.hpp"

namespace gdai {
struct Obstacle { double dx, dy, width, height, kind; };
class Neighbors {
    std::array<Obstacle, 6> m_items{};
    std::array<double, 6> m_distance{};
public:
    Neighbors() { m_distance.fill(std::numeric_limits<double>::infinity()); }
    void add(Obstacle obstacle) {
        if (!std::isfinite(obstacle.dx) || !std::isfinite(obstacle.dy) ||
            !std::isfinite(obstacle.width) || !std::isfinite(obstacle.height) ||
            !std::isfinite(obstacle.kind) || obstacle.width <= 0 || obstacle.height <= 0) return;
        if (obstacle.dx + obstacle.width / 2 < -60 || obstacle.dx - obstacle.width / 2 > 420 ||
            std::abs(obstacle.dy) - obstacle.height / 2 > 300) return;
        // Nearby collision edges matter more than the centers of huge blocks.
        auto distance = std::max(0.0, std::abs(obstacle.dx) - obstacle.width / 2) +
            0.5 * std::max(0.0, std::abs(obstacle.dy) - obstacle.height / 2);
        for (size_t i = 0; i < m_items.size(); ++i) {
            if (distance < m_distance[i]) {
                for (size_t j = m_items.size() - 1; j > i; --j) {
                    m_items[j] = m_items[j - 1]; m_distance[j] = m_distance[j - 1];
                }
                m_items[i] = obstacle; m_distance[i] = distance;
                break;
            }
        }
    }
    void encode(Observation& observation) const {
        for (size_t i = 0; i < m_items.size(); ++i) {
            auto const& o = m_items[i];
            size_t offset = 18 + 5 * i;
            observation[offset] = std::clamp(o.dx / 420, -1.0, 1.0);
            observation[offset + 1] = std::clamp(o.dy / 300, -1.0, 1.0);
            observation[offset + 2] = std::clamp(o.width / 120, 0.0, 1.0);
            observation[offset + 3] = std::clamp(o.height / 120, 0.0, 1.0);
            observation[offset + 4] = o.kind;
        }
    }
};
}
