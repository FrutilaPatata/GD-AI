#pragma once
#include <Geode/Geode.hpp>
#include <Geode/binding/GameManager.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/binding/PlayerObject.hpp>
#ifdef GEODE_IS_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <unordered_map>
#include <unordered_set>

namespace gdai {
// Read-only diagnostics for the Windows 2.2091 scheduler. ReadProcessMemory
// lets diagnostics report an invalid object without dereferencing its vtable.
class SchedulerAudit {
    struct Entry {
        uintptr_t previous, next, target;
        int priority;
        bool paused, deleted;
    };
    static_assert(offsetof(Entry, target) == 16 && offsetof(Entry, paused) == 28 && offsetof(Entry, deleted) == 29);
    struct Target { uintptr_t vtable = 0, update = 0; std::string module, type; };
    std::unordered_map<uintptr_t, Target> m_previous;
    unsigned m_snapshots = 0;
    bool m_inspecting = false;
    char const* m_stage = "armed";
    uintptr_t m_owner = 0, m_parent = 0, m_globalSlot = 0, m_spawnPc = 0;
    unsigned m_ownerReferences = 0;
    template<class T> static bool read(uintptr_t address, T& value) {
        SIZE_T bytes = 0;
        return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void const*>(address),
            &value, sizeof(T), &bytes) && bytes == sizeof(T);
    }
    static bool executable(uintptr_t address) {
        MEMORY_BASIC_INFORMATION region{};
        if (!address || !VirtualQuery(reinterpret_cast<void const*>(address), &region, sizeof(region)) ||
            region.State != MEM_COMMIT || (region.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        return (region.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
    }
    static std::string module(uintptr_t address) {
        HMODULE handle = nullptr;
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<char const*>(address), &handle)) return "unmapped";
        char path[MAX_PATH]{};
        GetModuleFileNameA(handle, path, MAX_PATH);
        path[MAX_PATH - 1] = 0;
        return std::string(path) + "+" + std::to_string(address - reinterpret_cast<uintptr_t>(handle));
    }
    static std::string typeName(uintptr_t vtable) {
        uintptr_t locator = 0;
        uint32_t fields[6]{};
        if (vtable < 8 || !read(vtable - 8, locator) || !read(locator, fields) || fields[0] != 1) return "unknown";
        char name[160]{};
        if (!read(locator - fields[5] + fields[3] + 16, name)) return "unknown";
        name[159] = 0;
        return name;
    }
public:
    void stage(char const* value) { m_stage = value; }
    void observeOwner(PlayLayer* layer) {
        if (!layer) return;
        m_owner = reinterpret_cast<uintptr_t>(layer);
        m_parent = reinterpret_cast<uintptr_t>(layer->getParent());
        m_ownerReferences = layer->retainCount();
        m_globalSlot = reinterpret_cast<uintptr_t>(&GameManager::get()->m_playLayer);
        m_spawnPc = reinterpret_cast<uintptr_t>(GetModuleHandleW(L"GeometryDash.exe")) + 0x4f59cc;
        for (cocos2d::CCObject* object : {static_cast<cocos2d::CCObject*>(layer),
                static_cast<cocos2d::CCObject*>(layer->m_player1), static_cast<cocos2d::CCObject*>(layer->m_player2)}) {
            if (!object) continue;
            auto address = reinterpret_cast<uintptr_t>(object);
            Target target;
            if (read(address, target.vtable) && read(target.vtable + 32, target.update)) {
                target.module = module(target.vtable); target.type = typeName(target.vtable);
                m_previous[address] = std::move(target);
            }
        }
    }
    void writeFailure(HANDLE file, CONTEXT const& context) const noexcept {
        char buffer[4096]{};
        uintptr_t vtable = 0, update = 0, currentOwner = 0;
        uintptr_t targetAddress = context.Rip == m_spawnPc ? uintptr_t(context.Rsi) : uintptr_t(context.Rcx);
        read(m_globalSlot, currentOwner);
        read(targetAddress, vtable);
        read(vtable + 4 * sizeof(void*), update);
        char const* type = "not observed";
        char const* owner = "not observed";
        uintptr_t oldVtable = 0, oldUpdate = 0;
        if (!m_inspecting) {
            auto known = m_previous.find(targetAddress);
            if (known != m_previous.end()) {
                type = known->second.type.c_str(); owner = known->second.module.c_str();
                oldVtable = known->second.vtable; oldUpdate = known->second.update;
            }
        }
        int count = std::snprintf(buffer, sizeof(buffer),
            "gdai runtime crash diagnostics (read-only)\r\nStage: %s\r\n"
            "RIP: 0x%llx\r\nTarget: 0x%llx\r\nRAX: 0x%llx\r\nRBX: 0x%llx\r\n"
            "Owner: 0x%llx\r\nCurrent global owner: 0x%llx\r\nLast parent: 0x%llx\r\nLast owner references: %u\r\n"
            "Current vtable: 0x%llx\r\nCurrent update: 0x%llx\r\n"
            "Last observed class: %s\r\nLast observed module: %s\r\n"
            "Last vtable: 0x%llx\r\nLast update: 0x%llx\r\n",
            m_stage, (unsigned long long)context.Rip, (unsigned long long)targetAddress,
            (unsigned long long)context.Rax, (unsigned long long)context.Rbx,
            (unsigned long long)m_owner, (unsigned long long)currentOwner, (unsigned long long)m_parent, m_ownerReferences,
            (unsigned long long)vtable, (unsigned long long)update, type, owner,
            (unsigned long long)oldVtable, (unsigned long long)oldUpdate);
        if (count > 0) {
            DWORD written = 0;
            WriteFile(file, buffer, DWORD(std::min(size_t(count), sizeof(buffer) - 1)), &written, nullptr);
        }
    }
    void inspect(char const* stage) {
        // Bounded snapshots of the first few assisted transitions.
        m_stage = stage;
        if (m_snapshots >= 16) return;
        ++m_snapshots;
        m_inspecting = true;
        auto scheduler = cocos2d::CCScheduler::get();
        std::unordered_map<uintptr_t, Target> current;
        unsigned invalid = 0;
        for (auto head : {scheduler->m_pUpdatesNegList, scheduler->m_pUpdates0List, scheduler->m_pUpdatesPosList}) {
            std::unordered_set<uintptr_t> visited;
            auto cursor = reinterpret_cast<uintptr_t>(head);
            for (unsigned n = 0; cursor && n < 4096; ++n) {
                Entry entry{};
                if (!visited.insert(cursor).second || !read(cursor, entry)) {
                    geode::log::error("Scheduler audit {}: unreadable/cyclic entry {}", stage, cursor);
                    break;
                }
                Target target;
                bool readable = read(entry.target, target.vtable) && read(target.vtable + 4 * sizeof(void*), target.update);
                target.module = module(target.vtable);
                target.type = typeName(target.vtable);
                current[entry.target] = target;
                if (!entry.paused && !entry.deleted && (!readable || !executable(target.update))) {
                    ++invalid;
                    auto old = m_previous.find(entry.target);
                    geode::log::error("Scheduler audit {}: INVALID active target={} vtable={} update={} module={} previous={}",
                        stage, entry.target, target.vtable, target.update, target.module,
                        old == m_previous.end() ? "not observed" : old->second.module);
                }
                cursor = entry.next;
            }
        }
        geode::log::info("Scheduler audit {}: {} targets, {} invalid", stage, current.size(), invalid);
        for (auto& [address, target] : current)
            if (executable(target.update) || !m_previous.contains(address)) m_previous[address] = std::move(target);
        m_inspecting = false;
    }
};
}
#endif
