#include "HangWatchdog.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#endif

namespace core::diag {

    namespace {
        unsigned long long nowMs() {
            using namespace std::chrono;
            return static_cast<unsigned long long>(
                duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
        }

#ifdef _WIN32
        // Name the module owning an address, plus the address's offset within it. This is the
        // fallback identity of a frame: even with no symbols at all, a module name plus offset
        // can be resolved offline against the map/PDB, whereas a bare "<no symbol>" cannot.
        void describeModule(const DWORD64 addr, char* out, const size_t n) {
            HMODULE mod = nullptr;
            if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    reinterpret_cast<LPCSTR>(addr), &mod) ||
                !mod) {
                // Not inside any image. Classify the page instead: executable private memory is
                // runtime-generated code, which here means a LuaJIT trace — and a PC parked in
                // one explains a "native" hang that no Lua hook can interrupt, because compiled
                // traces never check the hook mask.
                MEMORY_BASIC_INFORMATION mbi{};
                if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) {
                    std::snprintf(out, n, "<unmapped address>");
                    return;
                }
                const bool executable =
                    (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                                    PAGE_EXECUTE_WRITECOPY)) != 0;
                std::snprintf(out, n, "<%s memory, %s, protect=0x%lx, region=0x%llx+0x%llx>%s",
                              mbi.Type == MEM_IMAGE    ? "image"
                              : mbi.Type == MEM_MAPPED ? "mapped"
                                                       : "private",
                              mbi.State == MEM_COMMIT ? "committed" : "not committed",
                              mbi.Protect, static_cast<unsigned long long>(
                                  reinterpret_cast<DWORD64>(mbi.BaseAddress)),
                              static_cast<unsigned long long>(mbi.RegionSize),
                              executable && mbi.Type == MEM_PRIVATE ? "  <-- JIT-generated code"
                                                                    : "");
                return;
            }
            char path[MAX_PATH] = {};
            GetModuleFileNameA(mod, path, MAX_PATH);
            const char* base = std::strrchr(path, '\\');
            std::snprintf(out, n, "%s+0x%llx", base ? base + 1 : path,
                          static_cast<unsigned long long>(addr - reinterpret_cast<DWORD64>(mod)));
        }

        void printFrame(const int depth, const DWORD64 pc) {
            const HANDLE process = GetCurrentProcess();

            char where[MAX_PATH + 32];
            describeModule(pc, where, sizeof(where));

            alignas(SYMBOL_INFO) char symbolBuffer[sizeof(SYMBOL_INFO) + MAX_SYM_NAME] = {};
            auto* symbol = reinterpret_cast<SYMBOL_INFO*>(symbolBuffer);
            symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
            symbol->MaxNameLen = MAX_SYM_NAME;

            DWORD64 displacement = 0;
            const bool named = SymFromAddr(process, pc, &displacement, symbol) != FALSE;

            DWORD lineDisplacement = 0;
            IMAGEHLP_LINE64 line{};
            line.SizeOfStruct = sizeof(line);
            const bool located = SymGetLineFromAddr64(process, pc, &lineDisplacement, &line) != FALSE;

            std::printf("[hang]   #%-2d 0x%016llx  %s", depth, static_cast<unsigned long long>(pc),
                        where);
            if (named)
                std::printf("  %s+0x%llx", symbol->Name, static_cast<unsigned long long>(displacement));
            if (located)
                std::printf("  (%s:%lu)", line.FileName, line.LineNumber);
            std::printf("\n");
        }

        // Sample the stalled thread's call stack.
        //
        // The thread is suspended only long enough to copy its CONTEXT, then resumed before any
        // symbol work. Walking after the resume is safe precisely because we only get here when
        // the thread is not making progress: its stack is not being rewritten. The alternative —
        // symbolizing while suspended — risks a hard deadlock, since dbghelp allocates and the
        // suspended thread may hold the heap or CRT lock.
        //
        // The walk itself is RtlVirtualUnwind rather than StackWalk64: it reads the unwind tables
        // straight out of the loaded images, so it still produces frames when the symbol handler
        // has no module list (which is what the first version of this hit — one nameless frame
        // and nothing behind it).
        void dumpNativeStack(HANDLE thread) {
#if !defined(_M_X64)
            std::printf("[hang]   (no stack walker for this architecture)\n");
#else
            CONTEXT ctx{};
            ctx.ContextFlags = CONTEXT_ALL;

            if (SuspendThread(thread) == static_cast<DWORD>(-1)) {
                std::printf("[hang]   (cannot suspend main thread: %lu)\n", GetLastError());
                return;
            }
            const BOOL gotContext = GetThreadContext(thread, &ctx);
            ResumeThread(thread);

            if (!gotContext) {
                std::printf("[hang]   (cannot read main thread context: %lu)\n", GetLastError());
                return;
            }

            // Pick up DLLs mapped after the watchdog started, else their frames go unnamed.
            SymRefreshModuleList(GetCurrentProcess());

            for (int depth = 0; depth < 64 && ctx.Rip; ++depth) {
                printFrame(depth, ctx.Rip);

                DWORD64 imageBase = 0;
                PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(ctx.Rip, &imageBase, nullptr);
                if (!function) {
                    // No unwind data: a leaf function, whose return address is simply on top of
                    // the stack. Anything else (JIT-generated code, a corrupt frame) ends the walk.
                    if (IsBadReadPtr(reinterpret_cast<void*>(ctx.Rsp), sizeof(DWORD64)))
                        break;
                    ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp);
                    ctx.Rsp += sizeof(DWORD64);
                    continue;
                }

                PVOID handlerData = nullptr;
                DWORD64 establisherFrame = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, ctx.Rip, function, &ctx,
                                 &handlerData, &establisherFrame, nullptr);
            }
#endif
        }
#endif
    }

    HangWatchdog& HangWatchdog::instance() {
        static HangWatchdog s;
        return s;
    }

    HangWatchdog::~HangWatchdog() { stop(); }

    void HangWatchdog::start(const unsigned stallMs) {
        if (m_running.exchange(true))
            return;

        m_lastTickMs.store(nowMs());

#ifdef _WIN32
        // GetCurrentThread() is a pseudo-handle meaning "the calling thread" — useless to the
        // watchdog thread, which would sample itself. Duplicate it into a real handle.
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
                        reinterpret_cast<HANDLE*>(&m_mainThread), 0, FALSE, DUPLICATE_SAME_ACCESS);
#endif

        m_thread = std::thread([this, stallMs] { run(stallMs); });
    }

    void HangWatchdog::stop() {
        if (!m_running.exchange(false))
            return;
        if (m_thread.joinable())
            m_thread.join();
#ifdef _WIN32
        if (m_mainThread) {
            CloseHandle(static_cast<HANDLE>(m_mainThread));
            m_mainThread = nullptr;
        }
#endif
    }

    void HangWatchdog::tick() {
        m_lastTickMs.store(nowMs(), std::memory_order_relaxed);
        if (m_stallReported.exchange(false)) {
            std::printf("[hang] main thread resumed — frames are advancing again\n");
            std::fflush(stdout);
        }
    }

    void HangWatchdog::setScriptProbe(std::function<void()> probe) {
        std::lock_guard lock(m_probeMutex);
        m_scriptProbe = std::move(probe);
    }

    void HangWatchdog::reportStall(const unsigned long long stalledMs) {
        const int n = ++m_reportCount;
        std::printf("\n[hang] ==== no frame for %llu ms (report #%d) ====\n", stalledMs, n);

#ifdef _WIN32
        if (m_mainThread)
            dumpNativeStack(static_cast<HANDLE>(m_mainThread));
#endif
        std::fflush(stdout);

        // Fire the script probe on the first report only: it arms a one-shot Lua hook, and
        // re-arming every cycle would just queue duplicate tracebacks.
        if (n == 1) {
            std::function<void()> probe;
            {
                std::lock_guard lock(m_probeMutex);
                probe = m_scriptProbe;
            }
            if (probe) {
                std::printf("[hang] arming Lua hook — a traceback below means the stall is in "
                            "script; silence means it is in native code\n");
                std::fflush(stdout);
                probe();
            }
        }
    }

    void HangWatchdog::run(const unsigned stallMs) {
#ifdef _WIN32
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
        if (!SymInitialize(GetCurrentProcess(), nullptr, TRUE))
            std::printf("[hang] SymInitialize failed (%lu) — stacks will be addresses only\n",
                        GetLastError());
#endif
        unsigned long long lastReportMs = 0;

        while (m_running.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));

            const unsigned long long now = nowMs();
            const unsigned long long stalled = now - m_lastTickMs.load(std::memory_order_relaxed);

            if (stalled < stallMs) {
                lastReportMs = 0;
                continue;
            }
            if (lastReportMs != 0 && now - lastReportMs < stallMs)
                continue;

            lastReportMs = now;
            m_stallReported.store(true);
            reportStall(stalled);
        }

#ifdef _WIN32
        SymCleanup(GetCurrentProcess());
#endif
    }
}
