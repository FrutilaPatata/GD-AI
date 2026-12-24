#pragma once
#include <Geode/Geode.hpp>
#include <Geode/binding/CCCircleWave.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include "CircleLifecycle.hpp"
#include "PlayerLifecycle.hpp"
#include <vector>
namespace gdai {
inline size_t retirePlayerActions(::PlayLayer* owner) {
    using namespace geode::prelude;
    if (!owner) return 0;
    auto childrenOf = [](CCNode* node) {
        std::vector<Ref<CCNode>> result;
        if (auto array = node->getChildren())
            for (auto child : CCArrayExt<CCNode*>(array)) result.emplace_back(child);
        return result;
    };
    size_t count = 0;
    for (auto player : {owner->m_player1, owner->m_player2}) {
        if (!player) continue;
        Ref<CCNode> alive = player;
        count += cancelActionTree(alive.data(), childrenOf);
    }
    return count;
}
inline size_t retireAttemptCircles(::PlayLayer* owner) {
    using namespace geode::prelude;
    if (!owner || !owner->m_circleWaveArray) return 0;
    Ref<CCArray> registry = owner->m_circleWaveArray;
    std::vector<Ref<CCCircleWave>> snapshot;
    for (auto wave : CCArrayExt<CCCircleWave*>(registry.data())) {
        if (wave && (!wave->m_delegate || wave->m_delegate == static_cast<CCCircleWaveDelegate*>(owner)))
            snapshot.emplace_back(wave);
    }
    for (auto const& wave : snapshot) {
        retireCircle(*wave.data());
        registry->removeObject(wave.data());
    }
    return snapshot.size();
}
}
