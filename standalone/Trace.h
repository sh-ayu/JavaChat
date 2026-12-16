#pragma once
#include <windows.h>
#include <atomic>
#include <chrono>
#include <fstream>

namespace standalone::trace {
using Clock = std::chrono::steady_clock;
inline Clock::time_point start;
inline std::atomic<bool> enabled{}, open{};
inline SRWLOCK lock = SRWLOCK_INIT;
struct Event { long long us; DWORD tid; const char* tag; long long a,b,c; };
struct Batch { Event events[2048]; unsigned count, lost; };
inline Batch buffers[2]{};
inline unsigned active{};
inline void record(const char* tag, long long a=0, long long b=0, long long c=0) noexcept {
    if (!enabled.load(std::memory_order_relaxed)) return;
    AcquireSRWLockExclusive(&lock);
    auto& q = buffers[active];
    if (q.count < 2048) {
        auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count();
        q.events[q.count++] = {us,GetCurrentThreadId(),tag,a,b,c};
    } else ++q.lost;
    ReleaseSRWLockExclusive(&lock);
}
inline void drain(std::ofstream& file) {
    AcquireSRWLockExclusive(&lock);
    auto& q = buffers[active];
    active ^= 1;
    ReleaseSRWLockExclusive(&lock);
    for (unsigned i=0;i<q.count;++i) {
        auto& e=q.events[i];
        file << e.us << ' ' << e.tid << ' ' << e.tag << ' ' << e.a << ' ' << e.b << ' ' << e.c << '\n';
    }
    if (q.lost) file << "lost " << q.lost << '\n';
    q.count=q.lost=0;
    file.flush();
}
inline void collect(std::ofstream& file) {
    bool prev=false;
    auto next=start;
    while (file && Clock::now()-start < std::chrono::minutes(15)) {
        bool chat=open.load();
        DWORD pid=0;
        if (chat) GetWindowThreadProcessId(GetForegroundWindow(),&pid);
        bool tab=pid==GetCurrentProcessId() && (GetAsyncKeyState(VK_TAB)&0x8000);
        if (tab!=prev) record("tab.sample",tab);
        prev=tab;
        if (Clock::now()>=next) {
            drain(file);
            next=Clock::now()+std::chrono::milliseconds(100);
        }
        Sleep(chat ? 5 : 80);
    }
    enabled=false;
    drain(file);
}
}
