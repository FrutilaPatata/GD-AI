#pragma once
#include <Geode/Geode.hpp>
#ifdef GEODE_IS_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <cstddef>
#include <cstdint>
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
    struct Target { uintptr_t vtable = 0, update = 0; std::string module; };
    std::unordered_map<uintptr_t, Target> m_previous;
    unsigned m_snapshots = 0;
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
public:
    void inspect(char const* stage) {
        // Two snapshots per reset, for the first three resets only.
        if (m_snapshots >= 6) return;
        ++m_snapshots;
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
        m_previous = std::move(current);
    }
};
}
#endif
