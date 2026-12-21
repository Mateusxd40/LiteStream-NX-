// LiteStream NX: writes where the app crashed into the diagnostic log (lsnx_log.txt on the SD card).
#include "lsnx_api.hpp"
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <switch.h>

extern "C" {
alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);
u32 __nx_exception_ignoredebug = 1;
}

extern int main(int, char**);

static std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof(b), "%016lx", (unsigned long)v);
    return b;
}

extern "C" void __libnx_exception_handler(ThreadExceptionDump* ctx) {
    std::string s = "CRASH desc=" + hex(ctx->error_desc) + " main=" + hex((u64)(uintptr_t)&main) + " pc=" + hex(ctx->pc.x) +
                    " lr=" + hex(ctx->lr.x) + " far=" + hex(ctx->far.x);
    u64 fp = ctx->fp.x;
    for (int i = 0; i < 16 && fp && (fp & 7) == 0; i++) {
        MemoryInfo mi{};
        u32 pi = 0;
        if (R_FAILED(svcQueryMemory(&mi, &pi, fp)) || !(mi.perm & Perm_R)) break;
        u64 next = ((u64*)fp)[0], ret = ((u64*)fp)[1];
        s += " bt=" + hex(ret);
        if (next <= fp) break;
        fp = next;
    }
    lsnx::log(s);
}

static void onTerminate() {
    std::string what = "terminate";
    try {
        if (auto e = std::current_exception()) std::rethrow_exception(e);
    } catch (const std::exception& e) {
        what = std::string("excecao C++: ") + e.what();
    } catch (...) {
        what = "excecao C++ desconhecida";
    }
    lsnx::log("CRASH " + what);
    std::abort();
}

void lsnxCrashInit() {
    std::set_terminate(onTerminate);
    lsnx::log("app aberto, main=" + hex((u64)(uintptr_t)&main));
    std::atexit([]() { lsnx::log("app saiu normalmente (exit)"); });
}
