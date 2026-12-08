// Fire TV: a native crash report. When the game crashes (SIGSEGV, SIGABRT, ...), the signal, the crash address
// and the code addresses on the way there (as offsets into libsoh.so, which CI keeps unstripped as the
// "native-symbols" artifact) go to SOH/logs/crash.txt. The launcher shows the report the next time it opens.
#if defined(__ANDROID__)

#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include <unwind.h>

namespace {

constexpr const char* kCrashPath = "/storage/emulated/0/SOH/logs/crash.txt";
constexpr int kSignals[] = { SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE };
struct sigaction sOldActions[sizeof(kSignals) / sizeof(kSignals[0])];
char sAltStack[64 * 1024];
int sFd = -1;

void Put(const char* s) {
    if (sFd >= 0 && write(sFd, s, strlen(s)) < 0) {
        // nothing more to do in a crashing process
    }
}

// One code address: "libsoh.so+0x123456 Symbol+0x10" (dladdr names exported symbols only).
void PutAddress(const char* label, uintptr_t pc) {
    char line[512];
    Dl_info info = {};
    if (pc != 0 && dladdr((void*)pc, &info) != 0 && info.dli_fname != nullptr) {
        const char* lib = strrchr(info.dli_fname, '/');
        lib = lib != nullptr ? lib + 1 : info.dli_fname;
        if (info.dli_sname != nullptr) {
            snprintf(line, sizeof(line), "%s %s+0x%zx %s+0x%zx\n", label, lib, (size_t)(pc - (uintptr_t)info.dli_fbase),
                     info.dli_sname, (size_t)(pc - (uintptr_t)info.dli_saddr));
        } else {
            snprintf(line, sizeof(line), "%s %s+0x%zx\n", label, lib, (size_t)(pc - (uintptr_t)info.dli_fbase));
        }
    } else {
        snprintf(line, sizeof(line), "%s 0x%zx\n", label, (size_t)pc);
    }
    Put(line);
}

struct UnwindState {
    int count;
};

_Unwind_Reason_Code UnwindFrame(_Unwind_Context* context, void* arg) {
    UnwindState* state = (UnwindState*)arg;
    uintptr_t pc = _Unwind_GetIP(context);
    if (pc == 0 || state->count >= 40) {
        return _URC_END_OF_STACK;
    }
    char label[16];
    snprintf(label, sizeof(label), "#%02d", state->count++);
    PutAddress(label, pc);
    return _URC_NO_REASON;
}

// Whether an address is inside libsoh.so's code (for the stack scan).
bool InOurCode(uintptr_t pc) {
    static uintptr_t sBase = 0;
    static const char* sName = nullptr;
    if (sName == nullptr) {
        Dl_info self = {};
        if (dladdr((void*)&InOurCode, &self) == 0) {
            return false;
        }
        sBase = (uintptr_t)self.dli_fbase;
        sName = self.dli_fname;
    }
    Dl_info info = {};
    return pc > sBase && dladdr((void*)pc, &info) != 0 && info.dli_fname == sName;
}

void Handler(int sig, siginfo_t* info, void* ucontextRaw) {
    sFd = open(kCrashPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    char line[256];
    time_t now = time(nullptr);
    snprintf(line, sizeof(line), "Crashed: signal %d (%s), address %p, time %ld\n", sig, strsignal(sig),
             info != nullptr ? info->si_addr : nullptr, (long)now);
    Put(line);

    uintptr_t sp = 0;
#if defined(__arm__)
    ucontext_t* uc = (ucontext_t*)ucontextRaw;
    PutAddress("pc", uc->uc_mcontext.arm_pc);
    PutAddress("lr", uc->uc_mcontext.arm_lr);
    sp = uc->uc_mcontext.arm_sp;
#elif defined(__aarch64__)
    ucontext_t* uc = (ucontext_t*)ucontextRaw;
    PutAddress("pc", uc->uc_mcontext.pc);
    PutAddress("lr", uc->uc_mcontext.regs[30]);
    sp = uc->uc_mcontext.sp;
#endif

    Put("unwind:\n");
    UnwindState state = { 0 };
    _Unwind_Backtrace(UnwindFrame, &state);

    // The unwinder can stop at the signal frame: also list return addresses found on the crashed stack.
    if (sp != 0) {
        Put("stack:\n");
        int found = 0;
        for (int i = 0; i < 1024 && found < 24; i++) {
            uintptr_t value = ((uintptr_t*)sp)[i];
            if (InOurCode(value)) {
                char label[16];
                snprintf(label, sizeof(label), "s%03d", i);
                PutAddress(label, value);
                found++;
            }
        }
    }
    if (sFd >= 0) {
        close(sFd);
    }

    // Hand the signal back to the system's handler (Android's own crash dump, then the process ends).
    for (size_t i = 0; i < sizeof(kSignals) / sizeof(kSignals[0]); i++) {
        if (kSignals[i] == sig) {
            sigaction(sig, &sOldActions[i], nullptr);
        }
    }
    raise(sig);
}

} // namespace

extern "C" void AndroidCrashLog_Install(void) {
    stack_t stack = {};
    stack.ss_sp = sAltStack;
    stack.ss_size = sizeof(sAltStack);
    sigaltstack(&stack, nullptr);

    struct sigaction action = {};
    action.sa_sigaction = Handler;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    for (size_t i = 0; i < sizeof(kSignals) / sizeof(kSignals[0]); i++) {
        sigaction(kSignals[i], &action, &sOldActions[i]);
    }
}

#endif
