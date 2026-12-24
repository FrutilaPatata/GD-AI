#pragma once
#include "SchedulerAudit.hpp"
#include <atomic>
#include <filesystem>
namespace gdai {
class RuntimeCrash {
    inline static std::atomic<RuntimeCrash*> s_active{nullptr};
    inline static std::atomic<DWORD> s_mainThread{0};
    inline static std::atomic_flag s_writing = ATOMIC_FLAG_INIT;
    void* m_handler = nullptr;
    HANDLE m_file = INVALID_HANDLE_VALUE;
    SchedulerAudit* m_audit = nullptr;
    uintptr_t m_dispatch = 0, m_playerSpawn = 0;
    bool m_written = false;
    std::filesystem::path m_path;
    static LONG WINAPI onException(EXCEPTION_POINTERS* exception) {
        if (GetCurrentThreadId() != s_mainThread.load(std::memory_order_relaxed)) return EXCEPTION_CONTINUE_SEARCH;
        auto self = s_active.load(std::memory_order_acquire);
        if (!self || !exception || !exception->ExceptionRecord || !exception->ContextRecord ||
            exception->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
        auto pc = uintptr_t(exception->ContextRecord->Rip);
        if (pc != self->m_dispatch && pc != self->m_playerSpawn && pc != 0 && pc != UINTPTR_MAX) return EXCEPTION_CONTINUE_SEARCH;
        if (s_writing.test_and_set()) return EXCEPTION_CONTINUE_SEARCH;
        self->m_written = true;
        self->m_audit->writeFailure(self->m_file, *exception->ContextRecord);
        FlushFileBuffers(self->m_file);
        s_writing.clear();
        // Diagnostics never resume execution, modify registers or swallow a crash.
        return EXCEPTION_CONTINUE_SEARCH;
    }
public:
    RuntimeCrash() = default;
    RuntimeCrash(RuntimeCrash const&) = delete;
    RuntimeCrash& operator=(RuntimeCrash const&) = delete;
    ~RuntimeCrash() { disarm(); }
    bool arm(SchedulerAudit* audit, std::filesystem::path const& directory) {
        disarm();
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        if (error) return false;
        m_path = directory / ("runtime-crash-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()) + ".txt");
        m_file = CreateFileW(m_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (m_file == INVALID_HANDLE_VALUE) return false;
        m_audit = audit;
        m_dispatch = reinterpret_cast<uintptr_t>(GetModuleHandleW(L"libcocos2d.dll")) + 0xc650a;
        m_playerSpawn = reinterpret_cast<uintptr_t>(GetModuleHandleW(L"GeometryDash.exe")) + 0x4f59cc;
        s_mainThread.store(GetCurrentThreadId(), std::memory_order_relaxed);
        m_handler = AddVectoredExceptionHandler(1, onException);
        if (!m_handler) { disarm(); return false; }
        s_active.store(this, std::memory_order_release);
        return true;
    }
    void disarm() {
        if (s_active.load(std::memory_order_relaxed) == this) s_active.store(nullptr, std::memory_order_release);
        if (m_handler) { RemoveVectoredExceptionHandler(m_handler); m_handler = nullptr; }
        if (m_file != INVALID_HANDLE_VALUE) { CloseHandle(m_file); m_file = INVALID_HANDLE_VALUE; }
        if (!m_written && !m_path.empty()) { std::error_code ignored; std::filesystem::remove(m_path, ignored); }
        m_written = false; m_path.clear(); m_audit = nullptr;
    }
};
}
