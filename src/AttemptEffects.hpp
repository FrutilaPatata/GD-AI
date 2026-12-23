#pragma once
#include <Geode/Geode.hpp>
#include <Geode/binding/CCCircleWave.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include "CircleLifecycle.hpp"
#include <vector>
namespace gdai {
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
