// ---- Crash report into OoTBridgeSkyrim.log (2026-11-27: "skyrim instantly crashed on load", child Link loaded; no
// Windows error report, CrashLogger disabled in the MO2 profile). Included by plugin.cpp near the top, installed first
// thing in SKSEPluginLoad. A vectored handler (first in line, sees the fault before any other handler) logs a fault's
// code, address, registers and the unwound call stack as module+offset; it never handles the fault itself (Skyrim's or
// CrashLogger's handlers still run). Offsets in OoTBridgeSkyrim.dll resolve with build/Release/OoTBridgeSkyrim.pdb
// (tools/symbolize_crash.py). Only real faults (access violation and the like), at most 6 per run.

namespace crashreport {

std::atomic<int> g_reports{0};

constexpr int kMaxFrames = 32, kMaxScan = 24;

// Plain C (no unwinding objects) so it can catch a fault of its own: a bad stack must not crash the report.
int Unwind(const CONTEXT& start, std::uintptr_t* frames, int maxFrames) {
    int n = 0;
    __try {
        CONTEXT ctx = start;
        while (n < maxFrames && ctx.Rip) {
            frames[n++] = ctx.Rip;
            DWORD64 imageBase = 0;
            auto* fn = RtlLookupFunctionEntry(ctx.Rip, &imageBase, nullptr);
            if (!fn) {  // leaf function: the return address is at rsp
                ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp);
                ctx.Rsp += 8;
            } else {
                void* handlerData = nullptr;
                DWORD64 establisher = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, ctx.Rip, fn, &ctx, &handlerData, &establisher, nullptr);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return n;
}

// Values on the stack that point into this DLL (catches our frames when the unwind breaks off in a hook or bad frame).
int ScanOurs(std::uintptr_t rsp, std::uintptr_t lo, std::uintptr_t hi, std::uintptr_t* out, int maxOut) {
    int n = 0;
    // no further than this thread's stack (2026-11-28: the scan ran off its top and faulted inside the handler)
    const auto* tib = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
    const auto top = reinterpret_cast<std::uintptr_t>(tib->StackBase);
    const int words = rsp < top ? static_cast<int>(std::min<std::uintptr_t>(1024, (top - rsp) / sizeof(std::uintptr_t))) : 0;
    __try {
        for (int i = 0; i < words && n < maxOut; ++i) {
            const std::uintptr_t v = reinterpret_cast<const std::uintptr_t*>(rsp)[i];
            if (v > lo && v < hi) out[n++] = v;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return n;
}

std::string Where(std::uintptr_t addr) {
    HMODULE mod = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(addr), &mod) ||
        !mod) {
        return std::format("0x{:X}", addr);
    }
    char path[MAX_PATH]{};
    GetModuleFileNameA(mod, path, MAX_PATH);
    const char* name = std::strrchr(path, '\\');
    return std::format("{}+0x{:X}", name ? name + 1 : path, addr - reinterpret_cast<std::uintptr_t>(mod));
}

LONG CALLBACK Handler(EXCEPTION_POINTERS* ep) {
    const auto* rec = ep->ExceptionRecord;
    switch (rec->ExceptionCode) {
        case EXCEPTION_ACCESS_VIOLATION:
        case EXCEPTION_ILLEGAL_INSTRUCTION:
        case EXCEPTION_PRIV_INSTRUCTION:
        case EXCEPTION_INT_DIVIDE_BY_ZERO:
        case EXCEPTION_STACK_OVERFLOW:
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
        case EXCEPTION_IN_PAGE_ERROR:
            break;
        default:
            return EXCEPTION_CONTINUE_SEARCH;
    }
    static thread_local bool inside = false;  // a fault inside this handler (its own guarded reads) isn't a crash
    if (inside) return EXCEPTION_CONTINUE_SEARCH;
    if (g_reports.fetch_add(1) >= 6) return EXCEPTION_CONTINUE_SEARCH;
    inside = true;
    const CONTEXT& c = *ep->ContextRecord;
    std::string what = std::format("code 0x{:08X}", static_cast<std::uint32_t>(rec->ExceptionCode));
    if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2) {
        const auto kind = rec->ExceptionInformation[0];
        what = std::format("access violation {} 0x{:X}", kind == 0 ? "reading" : kind == 1 ? "writing" : "executing",
                           rec->ExceptionInformation[1]);
    }
    spdlog::error("CRASH: {} at {} (thread {})", what, Where(c.Rip), GetCurrentThreadId());
    spdlog::error("CRASH: rax {:X} rbx {:X} rcx {:X} rdx {:X} rsi {:X} rdi {:X} rbp {:X} rsp {:X}", c.Rax, c.Rbx, c.Rcx,
                  c.Rdx, c.Rsi, c.Rdi, c.Rbp, c.Rsp);
    spdlog::error("CRASH: r8 {:X} r9 {:X} r10 {:X} r11 {:X} r12 {:X} r13 {:X} r14 {:X} r15 {:X}", c.R8, c.R9, c.R10,
                  c.R11, c.R12, c.R13, c.R14, c.R15);
    std::uintptr_t frames[kMaxFrames]{};
    const int n = Unwind(c, frames, kMaxFrames);
    for (int i = 0; i < n; ++i) spdlog::error("CRASH: #{:02} {}", i, Where(frames[i]));
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&Handler), &self);
    MODULEINFO mi{};
    if (self && GetModuleInformation(GetCurrentProcess(), self, &mi, sizeof(mi))) {
        const auto lo = reinterpret_cast<std::uintptr_t>(mi.lpBaseOfDll);
        std::uintptr_t ours[kMaxScan]{};
        const int m = ScanOurs(c.Rsp, lo, lo + mi.SizeOfImage, ours, kMaxScan);
        std::string list;
        for (int i = 0; i < m; ++i) list += std::format(" +0x{:X}", ours[i] - lo);
        if (m) spdlog::error("CRASH: this DLL's addresses on the stack:{}", list);
    }
    spdlog::default_logger()->flush();
    inside = false;
    return EXCEPTION_CONTINUE_SEARCH;
}

void Install() {
    if (AddVectoredExceptionHandler(1, Handler)) spdlog::info("crash report: installed (faults go into this log)");
}

}  // namespace crashreport
