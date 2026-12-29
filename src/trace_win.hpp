#pragma once

#include <windows.h>
#include <string>
#include <type_traits>
#include "motion_trace.hpp"

namespace pico {

// The console never blocks pose delivery. If either side is copying a trace,
// the other can skip this refresh and use the next one.
class TraceLink {
public:
    TraceLink() = default;
    TraceLink(const TraceLink&) = delete;
    TraceLink& operator=(const TraceLink&) = delete;
    ~TraceLink() { close(); }

    bool open(DWORD pid, bool writer = false) {
        if (pid && pid == pid_) return true;
        close();
        if (!pid) return false;
        const auto name = L"Local\\PicoMotionBridgeTrace1-" + std::to_wstring(pid);
        const auto guard = name + L"-lock";
        mutex_ = writer ? CreateMutexW(nullptr, FALSE, guard.c_str()) :
                          OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, guard.c_str());
        mapping_ = writer ? CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                                sizeof(MotionTrace), name.c_str()) :
                            OpenFileMappingW(FILE_MAP_READ, FALSE, name.c_str());
        if (mutex_ && mapping_)
            memory_ = MapViewOfFile(mapping_, writer ? FILE_MAP_WRITE : FILE_MAP_READ, 0, 0, sizeof(MotionTrace));
        if (!memory_) {
            close();
            return false;
        }
        pid_ = pid;
        return true;
    }

    void close() {
        if (memory_) UnmapViewOfFile(memory_);
        if (mapping_) CloseHandle(mapping_);
        if (mutex_) CloseHandle(mutex_);
        memory_ = nullptr;
        mapping_ = mutex_ = nullptr;
        pid_ = 0;
    }

    void publish(const MotionTrace& trace) {
        if (!acquire()) return;
        std::memcpy(memory_, &trace, sizeof(trace));
        ReleaseMutex(mutex_);
    }

    bool read(MotionTrace& trace) {
        if (!acquire()) return false;
        std::memcpy(&trace, memory_, sizeof(trace));
        ReleaseMutex(mutex_);
        if (trace.count > trace.capacity || trace.next >= trace.capacity) trace.clear();
        return true;
    }

private:
    bool acquire() {
        if (!mutex_) return false;
        const auto result = WaitForSingleObject(mutex_, 0);
        return result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    static_assert(std::is_trivially_copyable_v<MotionTrace>);
    DWORD pid_ = 0;
    HANDLE mutex_ = nullptr, mapping_ = nullptr;
    void* memory_ = nullptr;
};
} // namespace pico
