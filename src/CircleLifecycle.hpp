#pragma once
namespace gdai {
// The circle's delayed cleanup can outlive a rapid attempt reset. Cancel its
// action/timer callbacks while both the circle and its owner are still alive.
// The caller holds a strong snapshot reference through removal.
template<class Wave> void retireCircle(Wave& wave) {
    wave.stopAllActions();
    wave.unscheduleAllSelectors();
    wave.m_delegate = nullptr;
    wave.m_target = nullptr;
    wave.removeFromParentAndCleanup(true);
}
}
