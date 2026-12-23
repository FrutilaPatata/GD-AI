#pragma once
#include <Geode/Geode.hpp>
#include <Geode/ui/Popup.hpp>
#include <functional>
#include <new>
#include <vector>

namespace gdai {
struct PauseAction {
    std::string title;
    bool enabled;
    std::function<void()> run;
};

class PauseControls : public geode::Popup {
    geode::Ref<cocos2d::CCObject> m_owner;
    std::vector<PauseAction> m_actions;

    void onAction(cocos2d::CCObject* sender) {
        auto index = static_cast<size_t>(static_cast<cocos2d::CCNode*>(sender)->getTag());
        if (index >= m_actions.size() || !m_actions[index].enabled) return;
        // Close BEFORE Start/Train resumes and removes the pause layer. Keep
        // the callback owner alive until that action has returned.
        auto keepAlive = m_owner;
        auto action = m_actions[index].run;
        onClose(nullptr);
        action();
    }
public:
    static PauseControls* create(cocos2d::CCObject* owner, char const* title,
        char const* status, std::vector<PauseAction> actions) {
        using namespace geode::prelude;
        auto popup = new (std::nothrow) PauseControls;
        float height = 112.f + 38.f * actions.size();
        if (!popup || !popup->init(290.f, height)) { delete popup; return nullptr; }
        popup->autorelease();
        popup->m_owner = owner;
        popup->m_actions = std::move(actions);
        popup->setTitle(title);
        popup->m_buttonMenu->setAnchorPoint({0, 0});
        popup->m_buttonMenu->ignoreAnchorPointForPosition(false);
        popup->m_buttonMenu->setPosition({0, 0});
        auto label = CCLabelBMFont::create(status, "chatFont.fnt");
        label->setPosition({145.f, height - 53.f});
        label->setScale(0.65f);
        popup->m_mainLayer->addChild(label);
        for (size_t i = 0; i < popup->m_actions.size(); ++i) {
            auto const& action = popup->m_actions[i];
            auto sprite = ButtonSprite::create(action.title.c_str());
            auto item = CCMenuItemSpriteExtra::create(sprite, popup, menu_selector(PauseControls::onAction));
            item->setTag(static_cast<int>(i));
            item->setPosition({145.f, height - 90.f - 38.f * i});
            item->setScale(std::min(0.65f, 230.f / sprite->getContentSize().width));
            item->setEnabled(action.enabled);
            if (!action.enabled) sprite->setOpacity(100);
            popup->m_buttonMenu->addChild(item);
        }
        auto footer = CCLabelBMFont::create("Close to return to pause", "chatFont.fnt");
        footer->setPosition({145.f, 22.f});
        footer->setScale(0.5f);
        popup->m_mainLayer->addChild(footer);
        return popup;
    }
};

// Both mods share a small dock in the empty lower-left margin. Each owns one
// fixed slot, so load order cannot place the launchers on top of one another.
inline void addPauseLauncher(cocos2d::CCNode* pause, char const* id, char const* title,
    cocos2d::CCObject* target, cocos2d::SEL_MenuHandler callback, unsigned slot) {
    using namespace geode::prelude;
    auto menu = static_cast<CCMenu*>(pause->getChildByID("fp-bot-launchers"));
    if (!menu) {
        menu = CCMenu::create();
        menu->setID("fp-bot-launchers");
        menu->setAnchorPoint({0, 0});
        menu->ignoreAnchorPointForPosition(false);
        menu->setPosition({12, 8});
        menu->setContentSize({155, 24});
        pause->addChild(menu, 100);
    }
    if (auto previous = menu->getChildByID(id)) previous->removeFromParent();
    auto sprite = ButtonSprite::create(title);
    auto item = CCMenuItemSpriteExtra::create(sprite, target, callback);
    item->setID(id);
    item->setPosition({35.f + 77.f * slot, 12.f});
    item->setScale(std::min(0.35f, 68.f / sprite->getContentSize().width));
    menu->addChild(item);
}
}
