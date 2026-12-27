// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Signals, setjmp/longjmp and ucontext. Darwin numbers signals differently
// and packs its sigset_t into 32 bits. Darwin handlers run behind a host
// trampoline that hands them Darwin's siginfo and ucontext and copies their
// register changes back. The jumps and context switches are our own
// assembly over Darwin's jmp_buf and ucontext layouts.

#include <pthread.h>
#include <signal.h>

#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "errno.h"
#include "generated/abi.h"
#include "generated/translate.h"
#include "mach/mach.h"
#include "nightcap/darwin/libsystem.h"
#include "registry.h"

#ifdef __SANITIZE_ADDRESS__
extern "C" void __asan_handle_no_return();
#endif

namespace nightcap::darwin {
namespace {

constexpr int kSignals = abi::DARWIN_NSIG;
// <sys/signal.h> handler values; they are pointer casts, so the generator can't read them.
constexpr std::uintptr_t kSigDfl = 0;
constexpr std::uintptr_t kSigIgn = 1;
constexpr std::uintptr_t kSigHold = 5;

constexpr std::uint32_t bit(int sig) { return 1u << (sig - 1); }

// The generated mappers are comparison chains; these run them at compile time.
template <std::size_t N>
struct SignalTable {
    int to[N];
};
constexpr auto kToHost = [] {
    SignalTable<kSignals> table{};
    for (int sig = 1; sig < kSignals; ++sig) table.to[sig] = generated::signal_to_host(sig, -1);
    return table;
}();
constexpr auto kToDarwin = [] {
    SignalTable<_NSIG> table{};
    for (int sig = 1; sig < _NSIG; ++sig) table.to[sig] = generated::signal_to_darwin(sig, 0);
    return table;
}();

int host_signal(int darwin) { return darwin > 0 && darwin < kSignals ? kToHost.to[darwin] : -1; }
int darwin_signal_number(int host) { return host > 0 && host < _NSIG ? kToDarwin.to[host] : 0; }

std::uint32_t mask_to_darwin(const sigset_t& host) {
    std::uint32_t darwin = 0;
    for (int sig = 1; sig < kSignals; ++sig) {
        const int h = host_signal(sig);
        if (h > 0 && sigismember(&host, h) == 1) darwin |= bit(sig);
    }
    return darwin;
}

// Sets the signals Darwin can name to darwin's; the rest of host stays.
void merge_mask(std::uint32_t darwin, sigset_t& host) {
    for (int sig = 1; sig < kSignals; ++sig) {
        const int h = host_signal(sig);
        if (h <= 0) continue;
        if (darwin & bit(sig)) {
            sigaddset(&host, h);
        } else {
            sigdelset(&host, h);
        }
    }
}

sigset_t mask_to_host(std::uint32_t darwin) {
    sigset_t host;
    sigemptyset(&host);
    merge_mask(darwin, host);
    return host;
}

sigset_t current_mask() {
    sigset_t now;
    pthread_sigmask(SIG_BLOCK, nullptr, &now);
    return now;
}

// Returns 0 or a Darwin error number.
int change_mask(int how, const std::uint32_t* set, std::uint32_t* old) {
    sigset_t current = current_mask();
    const std::uint32_t before = mask_to_darwin(current);
    if (set != nullptr) {
        std::uint32_t next;
        switch (how) {
        case abi::DARWIN_SIG_BLOCK: next = before | *set; break;
        case abi::DARWIN_SIG_UNBLOCK: next = before & ~*set; break;
        case abi::DARWIN_SIG_SETMASK: next = *set; break;
        default: return abi::DARWIN_EINVAL;
        }
        merge_mask(next, current);
        if (const int error = pthread_sigmask(SIG_SETMASK, &current, nullptr)) return to_darwin_errno(error);
    }
    if (old != nullptr) *old = before;
    return 0;
}

int darwin_sigprocmask(int how, const std::uint32_t* set, std::uint32_t* old) {
    const int error = change_mask(how, set, old);
    return error == 0 ? 0 : darwin_error(error);
}

int darwin_pthread_sigmask(int how, const std::uint32_t* set, std::uint32_t* old) { return change_mask(how, set, old); }

// Darwin's action for each signal. A host handler that Darwin code replaces
// is kept as foreign; Darwin's SIG_DFL puts it back.
struct Slot {
    std::atomic<std::uintptr_t> handler{kSigDfl};
    std::atomic<std::uint32_t> mask{0};
    std::atomic<int> flags{0};
    struct sigaction foreign{};
    bool has_foreign = false;
};

Slot slots[kSignals];
std::atomic<std::uint64_t> chained_host_signals{0};

bool chained(int host_sig) {
    return host_sig > 0 && host_sig < 64 &&
           ((chained_host_signals.load(std::memory_order_acquire) >> host_sig) & 1) != 0;
}
std::atomic_flag table_busy = ATOMIC_FLAG_INIT;

// Handlers may call sigaction, so the table lock is held with signals blocked.
class TableLock {
public:
    TableLock() {
        sigset_t all;
        sigfillset(&all);
        pthread_sigmask(SIG_SETMASK, &all, &saved_);
        while (table_busy.test_and_set(std::memory_order_acquire)) {
        }
    }
    ~TableLock() {
        table_busy.clear(std::memory_order_release);
        pthread_sigmask(SIG_SETMASK, &saved_, nullptr);
    }
    TableLock(const TableLock&) = delete;
    TableLock& operator=(const TableLock&) = delete;

private:
    sigset_t saved_;
};

using DarwinHandler = void (*)(int, abi::siginfo*, abi::ucontext*);

void deliver(int host_sig, siginfo_t* info, void* context);

bool is_trampoline(const struct sigaction& action) {
    return (action.sa_flags & SA_SIGINFO) && action.sa_sigaction == &deliver;
}

// The kernel reads SIG_DFL and SIG_IGN from the handler union whatever SA_SIGINFO says.
bool is_ignored(const struct sigaction& action) { return action.sa_handler == SIG_IGN; }
bool is_default(const struct sigaction& action) { return action.sa_handler == SIG_DFL || is_ignored(action); }

void store(Slot& slot, const abi::sigaction& act) {
    slot.mask.store(act.sa_mask, std::memory_order_relaxed);
    slot.flags.store(act.sa_flags, std::memory_order_relaxed);
    slot.handler.store(reinterpret_cast<std::uintptr_t>(act.__sigaction_u.__sa_handler), std::memory_order_release);
}

abi::sigaction slot_action(const Slot& slot) {
    abi::sigaction out{};
    out.__sigaction_u.__sa_handler = reinterpret_cast<void*>(slot.handler.load(std::memory_order_relaxed));
    out.sa_mask = slot.mask.load(std::memory_order_relaxed);
    out.sa_flags = slot.flags.load(std::memory_order_relaxed);
    return out;
}

// What Darwin sees as the current action; a host handler reads as SIG_DFL.
abi::sigaction current_action(int host, const Slot& slot) {
    if (host <= 0) return slot_action(slot);
    struct sigaction now{};
    ::sigaction(host, nullptr, &now);
    if (is_trampoline(now)) return slot_action(slot);
    abi::sigaction out{};
    out.__sigaction_u.__sa_handler = reinterpret_cast<void*>(is_ignored(now) ? kSigIgn : kSigDfl);
    out.sa_mask = mask_to_darwin(now.sa_mask);
    out.sa_flags = generated::sa_to_darwin(now.sa_flags);
    return out;
}

int install(int host, Slot& slot, const abi::sigaction& act) {
    const auto handler = reinterpret_cast<std::uintptr_t>(act.__sigaction_u.__sa_handler);
    struct sigaction now{};
    ::sigaction(host, nullptr, &now);
    if (!is_trampoline(now) && !is_default(now)) {
        slot.foreign = now;
        slot.has_foreign = true;
    }
    struct sigaction next{};
    next.sa_mask = mask_to_host(act.sa_mask);
    next.sa_flags = generated::sa_to_host(act.sa_flags);
    if (handler == kSigDfl && slot.has_foreign) {
        // Once back, it is the host's again; a later install captures it afresh.
        next = slot.foreign;
        slot.has_foreign = false;
    } else if (handler == kSigDfl) {
        next.sa_handler = SIG_DFL;
    } else if (handler == kSigIgn) {
        next.sa_handler = SIG_IGN;
    } else {
        next.sa_sigaction = &deliver;
        next.sa_flags |= SA_SIGINFO;
    }
    // The trampoline must find a handler in the table whenever it is installed:
    // a handler is stored before the host action changes, SIG_DFL and SIG_IGN after.
    const bool trampoline = is_trampoline(next);
    if (trampoline) store(slot, act);
    if (::sigaction(host, &next, nullptr) != 0) return to_darwin_errno(errno);
    if (!trampoline) store(slot, act);
    return 0;
}

int darwin_sigaction(int sig, const abi::sigaction* act, abi::sigaction* oact) {
    if (sig <= 0 || sig >= kSignals) return darwin_error(abi::DARWIN_EINVAL);
    const int host = host_signal(sig);
    abi::sigaction request{};
    if (act != nullptr) {
        request = *act;
        const auto handler = reinterpret_cast<std::uintptr_t>(request.__sigaction_u.__sa_handler);
        if (handler == kSigHold || sig == abi::DARWIN_SIGKILL || sig == abi::DARWIN_SIGSTOP)
            return darwin_error(abi::DARWIN_EINVAL);
    }
    int error = 0;
    abi::sigaction previous{};
    {
        TableLock lock;
        Slot& slot = slots[sig];
        previous = current_action(host, slot);
        if (act != nullptr && host > 0) {
            error = install(host, slot, request);
        } else if (act != nullptr) {
            // Darwin-only signals (SIGEMT, SIGINFO) are never raised here; only the table changes.
            store(slot, request);
        }
    }
    if (error != 0) return darwin_error(error);
    if (oact != nullptr) *oact = previous;
    return 0;
}

using SimpleHandler = void (*)(int);

// BSD semantics: the handler stays installed and system calls restart.
SimpleHandler darwin_signal(int sig, SimpleHandler handler) {
    abi::sigaction act{};
    abi::sigaction old{};
    act.__sigaction_u.__sa_handler = reinterpret_cast<void*>(handler);
    act.sa_flags = abi::DARWIN_SA_RESTART;
    if (darwin_sigaction(sig, &act, &old) != 0) return reinterpret_cast<SimpleHandler>(-1);
    return reinterpret_cast<SimpleHandler>(old.__sigaction_u.__sa_handler);
}

int code_to_darwin(int sig, int code) {
    if (code == SI_TKILL) return abi::DARWIN_SI_USER;
    if (code <= 0) return generated::si_to_darwin(code, 0);
    switch (sig) {
    case abi::DARWIN_SIGILL: return generated::ill_to_darwin(code, 0);
    case abi::DARWIN_SIGFPE: return generated::fpe_to_darwin(code, 0);
    case abi::DARWIN_SIGSEGV: return generated::segv_to_darwin(code, 0);
    case abi::DARWIN_SIGBUS: return generated::bus_to_darwin(code, 0);
    case abi::DARWIN_SIGTRAP: return generated::trap_to_darwin(code, 0);
    case abi::DARWIN_SIGCHLD: return generated::cld_to_darwin(code, 0);
    case abi::DARWIN_SIGIO: return generated::poll_code_to_darwin(code, 0);
    default: return 0;
    }
}

abi::siginfo info_to_darwin(int sig, const siginfo_t& info) {
    abi::siginfo out{};
    out.si_signo = sig;
    out.si_errno = info.si_errno != 0 ? to_darwin_errno(info.si_errno) : 0;
    out.si_code = code_to_darwin(sig, info.si_code);
    const bool fault = sig == abi::DARWIN_SIGILL || sig == abi::DARWIN_SIGFPE || sig == abi::DARWIN_SIGSEGV ||
                       sig == abi::DARWIN_SIGBUS || sig == abi::DARWIN_SIGTRAP;
    if (fault && info.si_code > 0) {
        out.si_addr_ = info.si_addr;
    } else if (sig == abi::DARWIN_SIGCHLD && info.si_code > 0) {
        out.si_pid_ = info.si_pid;
        out.si_uid_ = info.si_uid;
        out.si_status_ =
            info.si_code == CLD_EXITED ? info.si_status : generated::signal_to_darwin(info.si_status, info.si_status);
    } else if (sig == abi::DARWIN_SIGIO && info.si_code > 0) {
        out.si_band_ = info.si_band;
    } else {
        out.si_pid_ = info.si_pid;
        out.si_uid_ = info.si_uid;
        if (info.si_code == SI_QUEUE || info.si_code == SI_TIMER || info.si_code == SI_MESGQ)
            std::memcpy(&out.si_value_, &info.si_value, sizeof out.si_value_);
    }
    return out;
}

// P_ALL, P_PID and P_PGID are 0, 1 and 2 on both.
int darwin_waitid(idtype_t type, id_t id, abi::siginfo* out, int options) {
    siginfo_t info{};
    errno = 0;
    if (::waitid(type, id, &info, generated::wait_to_host(options)) != 0) {
        store_host_errno();
        return -1;
    }
    if (out != nullptr) *out = info.si_pid != 0 ? info_to_darwin(abi::DARWIN_SIGCHLD, info) : abi::siginfo{};
    return 0;
}

using ThreadState = abi::darwin_x86_thread_state64;

struct Register {
    std::uint64_t ThreadState::* darwin;
    int host;
};

constexpr Register kRegisters[] = {
    {&ThreadState::__rax, REG_RAX}, {&ThreadState::__rbx, REG_RBX}, {&ThreadState::__rcx, REG_RCX},
    {&ThreadState::__rdx, REG_RDX}, {&ThreadState::__rdi, REG_RDI}, {&ThreadState::__rsi, REG_RSI},
    {&ThreadState::__rbp, REG_RBP}, {&ThreadState::__rsp, REG_RSP}, {&ThreadState::__r8, REG_R8},
    {&ThreadState::__r9, REG_R9},   {&ThreadState::__r10, REG_R10}, {&ThreadState::__r11, REG_R11},
    {&ThreadState::__r12, REG_R12}, {&ThreadState::__r13, REG_R13}, {&ThreadState::__r14, REG_R14},
    {&ThreadState::__r15, REG_R15}, {&ThreadState::__rip, REG_RIP}, {&ThreadState::__rflags, REG_EFL}};

// Both sides hold the FXSAVE image: Linux's fpregs, Darwin's float state from __fpu_fcw.
constexpr std::size_t kFxsave = 512;
static_assert(sizeof(_libc_fpstate) == kFxsave);
static_assert(offsetof(abi::darwin_x86_float_state64, __fpu_reserved1) -
                  offsetof(abi::darwin_x86_float_state64, __fpu_fcw) ==
              kFxsave);

void context_to_darwin(const ucontext_t& host, abi::ucontext& out) {
    const greg_t* g = host.uc_mcontext.gregs;
    abi::darwin_mcontext64& mc = out.__mcontext_data;
    mc.__es.__trapno = static_cast<std::uint16_t>(g[REG_TRAPNO]);
    mc.__es.__err = static_cast<std::uint32_t>(g[REG_ERR]);
    mc.__es.__faultvaddr = static_cast<std::uint64_t>(g[REG_CR2]);
    for (const Register& r : kRegisters) mc.__ss.*r.darwin = static_cast<std::uint64_t>(g[r.host]);
    const auto segments = static_cast<std::uint64_t>(g[REG_CSGSFS]);
    mc.__ss.__cs = segments & 0xffff;
    mc.__ss.__gs = (segments >> 16) & 0xffff;
    mc.__ss.__fs = (segments >> 32) & 0xffff;
    if (host.uc_mcontext.fpregs != nullptr) std::memcpy(&mc.__fs.__fpu_fcw, host.uc_mcontext.fpregs, kFxsave);
    out.uc_onstack = (host.uc_stack.ss_flags & SS_ONSTACK) ? 1 : 0;
    out.uc_sigmask = mask_to_darwin(host.uc_sigmask);
    out.uc_stack.ss_sp = host.uc_stack.ss_sp;
    out.uc_stack.ss_size = host.uc_stack.ss_size;
    out.uc_stack.ss_flags = generated::ss_to_darwin(host.uc_stack.ss_flags);
    out.uc_mcsize = sizeof mc;
    out.uc_mcontext = &mc;
}

abi::darwin_mcontext64* machine_context(const abi::ucontext* uc) {
    auto* mc =
        uc->uc_mcontext != nullptr ? static_cast<const abi::darwin_mcontext64*>(uc->uc_mcontext) : &uc->__mcontext_data;
    return const_cast<abi::darwin_mcontext64*>(mc);
}

// As Darwin's sigreturn does, the handler's changes to registers and mask take effect.
void context_to_host(const abi::ucontext& darwin, std::uint32_t delivered_mask, ucontext_t& host) {
    const abi::darwin_mcontext64* mc = machine_context(&darwin);
    greg_t* g = host.uc_mcontext.gregs;
    for (const Register& r : kRegisters) g[r.host] = static_cast<greg_t>(mc->__ss.*r.darwin);
    if (host.uc_mcontext.fpregs != nullptr) std::memcpy(host.uc_mcontext.fpregs, &mc->__fs.__fpu_fcw, kFxsave);
    if (darwin.uc_sigmask != delivered_mask) merge_mask(darwin.uc_sigmask, host.uc_sigmask);
}

void call_host(const struct sigaction& action, int host_sig, siginfo_t* info, void* context) {
    sigset_t saved;
    pthread_sigmask(SIG_BLOCK, &action.sa_mask, &saved);
    if (action.sa_flags & SA_SIGINFO) {
        action.sa_sigaction(host_sig, info, context);
    } else {
        action.sa_handler(host_sig);
    }
    pthread_sigmask(SIG_SETMASK, &saved, nullptr);
}

// The action left the trampoline while this signal was on its way in; do
// what the new action says. False when the trampoline is back: look again.
bool redeliver(int host_sig, siginfo_t* info, void* context) {
    struct sigaction now{};
    ::sigaction(host_sig, nullptr, &now);
    if (is_trampoline(now)) return false;
    if (is_ignored(now)) return true;
    if (now.sa_handler == SIG_DFL) {
        // Pending until this handler returns; then the default action runs.
        pthread_kill(pthread_self(), host_sig);
        return true;
    }
    call_host(now, host_sig, info, context);
    return true;
}

struct MachFault {
    int type;
    std::int64_t code, subcode;
};

// What xnu would have raised for a fault the kernel signalled; nothing for a signal someone sent.
std::optional<MachFault> mach_fault(int host_sig, const siginfo_t& info, const ucontext_t& context) {
    if (info.si_code <= 0) return std::nullopt;
    const auto address = static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(info.si_addr));
    switch (host_sig) {
    case SIGSEGV:
        if (info.si_code == SI_KERNEL) return MachFault{abi::DARWIN_EXC_BAD_ACCESS, abi::DARWIN_EXC_I386_GPFLT, 0};
        return MachFault{
            abi::DARWIN_EXC_BAD_ACCESS,
            info.si_code == SEGV_ACCERR ? abi::DARWIN_KERN_PROTECTION_FAILURE : abi::DARWIN_KERN_INVALID_ADDRESS,
            address};
    case SIGBUS:
        return MachFault{
            abi::DARWIN_EXC_BAD_ACCESS,
            info.si_code == BUS_ADRALN ? abi::DARWIN_EXC_I386_ALIGNFLT : abi::DARWIN_KERN_MEMORY_ERROR, address};
    case SIGILL: return MachFault{abi::DARWIN_EXC_BAD_INSTRUCTION, abi::DARWIN_EXC_I386_INVOP, 0};
    case SIGFPE:
        if (info.si_code == FPE_INTDIV) return MachFault{abi::DARWIN_EXC_ARITHMETIC, abi::DARWIN_EXC_I386_DIV, 0};
        if (info.si_code == FPE_INTOVF) return MachFault{abi::DARWIN_EXC_ARITHMETIC, abi::DARWIN_EXC_I386_INTO, 0};
        // An SSE floating point exception, with MXCSR as the subcode.
        return MachFault{
            abi::DARWIN_EXC_ARITHMETIC, abi::DARWIN_EXC_I386_SSEEXTERR,
            context.uc_mcontext.fpregs != nullptr ? context.uc_mcontext.fpregs->mxcsr : 0};
    case SIGTRAP:
        return MachFault{
            abi::DARWIN_EXC_BREAKPOINT,
            info.si_code == TRAP_TRACE ? abi::DARWIN_EXC_I386_SGL : abi::DARWIN_EXC_I386_BPT, 0};
    default: return std::nullopt;
    }
}

void run_darwin(std::uintptr_t handler, int sig, const siginfo_t& info, ucontext_t& host) {
    abi::siginfo darwin_info = info_to_darwin(sig, info);
    abi::ucontext darwin{};
    context_to_darwin(host, darwin);
    const std::uint32_t delivered_mask = darwin.uc_sigmask;
    reinterpret_cast<DarwinHandler>(handler)(sig, &darwin_info, &darwin);
    context_to_host(darwin, delivered_mask, host);
}

void deliver(int host_sig, siginfo_t* info, void* context) {
    const int saved_errno = errno;
    // A process-directed signal can land on a host thread that never ran Darwin code.
    attach_thread();
    // As on macOS, a fault goes to the exception ports before any signal handler.
    if (raise_mach_exception(host_sig, info, context)) {
        errno = saved_errno;
        return;
    }
    const int sig = darwin_signal_number(host_sig);
    for (;;) {
        const std::uintptr_t handler = sig > 0 ? slots[sig].handler.load(std::memory_order_acquire) : kSigDfl;
        if (handler != kSigDfl && handler != kSigIgn) {
            run_darwin(handler, sig, *info, *static_cast<ucontext_t*>(context));
            if (chained(host_sig) && slots[sig].has_foreign) call_host(slots[sig].foreign, host_sig, info, context);
            break;
        }
        if (redeliver(host_sig, info, context)) break;
    }
    errno = saved_errno;
}

// Our jmp_buf layout, within Darwin's 148 bytes: rbx, rbp, rsp, r12-r15 and
// rip at 0-56, mxcsr at 64, the x87 control word at 68, then these. The
// assembly below spells the offsets out.
constexpr std::size_t kJumpMask = 72;       // the host mask's first word, signals 1-64
constexpr std::size_t kJumpSavesMask = 80;  // 1 from setjmp, 0 from _setjmp
static_assert(kJumpSavesMask + 4 <= abi::DARWIN__JBLEN * sizeof(int));
static_assert(sizeof(sigset_t) >= sizeof(std::uint64_t));
static_assert(offsetof(abi::ucontext, uc_mcontext) == 48 && offsetof(abi::ucontext, __mcontext_data) == 56);
static_assert(offsetof(abi::darwin_mcontext64, __ss) == 16 && offsetof(abi::darwin_mcontext64, __fs) == 184);
static_assert(offsetof(abi::darwin_x86_float_state64, __fpu_fcw) == 8 &&
              offsetof(abi::darwin_x86_float_state64, __fpu_mxcsr) == 32);

// Host frames the jump skips must not keep ASan's stack poisoning.
void jumping_away() {
#ifdef __SANITIZE_ADDRESS__
    __asan_handle_no_return();
#endif
}

}  // namespace

extern "C" {

int nightcap_darwin_setjmp(void* env);
int nightcap_darwin__setjmp(void* env);
[[noreturn]] void nightcap_darwin_longjmp(void* env, int value);
[[noreturn]] void nightcap_darwin__longjmp(void* env, int value);
int nightcap_darwin_getcontext(abi::ucontext* uc);
int nightcap_darwin_setcontext(const abi::ucontext* uc);
void nightcap_darwin_context_return();

__attribute__((used, visibility("hidden"))) int nightcap_darwin_save_mask(unsigned char* env) {
    const sigset_t now = current_mask();
    std::memcpy(env + kJumpMask, &now, sizeof(std::uint64_t));
    return 0;
}

__attribute__((used, visibility("hidden"))) void nightcap_darwin_prepare_jump(const unsigned char* env, int restore) {
    std::int32_t saves_mask = 0;
    std::memcpy(&saves_mask, env + kJumpSavesMask, sizeof saves_mask);
    if (restore != 0 && saves_mask != 0) {
        sigset_t mask = current_mask();
        std::memcpy(&mask, env + kJumpMask, sizeof(std::uint64_t));
        pthread_sigmask(SIG_SETMASK, &mask, nullptr);
    }
    jumping_away();
}

__attribute__((used, visibility("hidden"))) int nightcap_darwin_finish_getcontext(abi::ucontext* uc) {
    uc->uc_onstack = 0;
    uc->uc_sigmask = mask_to_darwin(current_mask());
    uc->uc_mcsize = sizeof(abi::darwin_mcontext64);
    return 0;
}

__attribute__((used, visibility("hidden"))) abi::darwin_mcontext64* nightcap_darwin_enter_context(
    const abi::ucontext* uc) {
    sigset_t mask = current_mask();
    merge_mask(uc->uc_sigmask, mask);
    pthread_sigmask(SIG_SETMASK, &mask, nullptr);
    jumping_away();
    return machine_context(uc);
}

}  // extern "C"

// Thread state offsets: from the ucontext in getcontext (mcontext at 56, so
// __ss at 72 and __fs at 240), from the mcontext in setcontext (__ss at 16,
// __fs at 184). In __ss: rax 0, rbx 8, rcx 16, rdx 24, rdi 32, rsi 40,
// rbp 48, rsp 56, r8-r15 64-120, rip 128, rflags 136. In __fs: fcw 8, mxcsr 32.
asm(R"(
  .pushsection .text
  .p2align 4
  .globl nightcap_darwin_setjmp, nightcap_darwin__setjmp
  .hidden nightcap_darwin_setjmp, nightcap_darwin__setjmp
  .type nightcap_darwin_setjmp, @function
  .type nightcap_darwin__setjmp, @function
nightcap_darwin_setjmp:
  endbr64
  movl $1, %esi
  jmp .Lnightcap_save_jump
nightcap_darwin__setjmp:
  endbr64
  xorl %esi, %esi
.Lnightcap_save_jump:
  movq %rbx, 0(%rdi)
  movq %rbp, 8(%rdi)
  leaq 8(%rsp), %rax
  movq %rax, 16(%rdi)
  movq %r12, 24(%rdi)
  movq %r13, 32(%rdi)
  movq %r14, 40(%rdi)
  movq %r15, 48(%rdi)
  movq (%rsp), %rax
  movq %rax, 56(%rdi)
  stmxcsr 64(%rdi)
  fnstcw 68(%rdi)
  movl %esi, 80(%rdi)
  testl %esi, %esi
  jnz nightcap_darwin_save_mask
  xorl %eax, %eax
  ret

  .p2align 4
  .globl nightcap_darwin_longjmp, nightcap_darwin__longjmp
  .hidden nightcap_darwin_longjmp, nightcap_darwin__longjmp
  .type nightcap_darwin_longjmp, @function
  .type nightcap_darwin__longjmp, @function
nightcap_darwin_longjmp:
  endbr64
  movl $1, %edx
  jmp .Lnightcap_long_jump
nightcap_darwin__longjmp:
  endbr64
  xorl %edx, %edx
.Lnightcap_long_jump:
  pushq %rdi
  pushq %rsi
  subq $8, %rsp
  movl %edx, %esi
  call nightcap_darwin_prepare_jump
  addq $8, %rsp
  popq %rsi
  popq %rdi
  movl %esi, %eax
  testl %eax, %eax
  jnz 1f
  movl $1, %eax
1:
  movq 0(%rdi), %rbx
  movq 8(%rdi), %rbp
  movq 24(%rdi), %r12
  movq 32(%rdi), %r13
  movq 40(%rdi), %r14
  movq 48(%rdi), %r15
  ldmxcsr 64(%rdi)
  fldcw 68(%rdi)
  movq 16(%rdi), %rsp
  jmp *56(%rdi)

  .p2align 4
  .globl nightcap_darwin_getcontext
  .hidden nightcap_darwin_getcontext
  .type nightcap_darwin_getcontext, @function
nightcap_darwin_getcontext:
  endbr64
  leaq 56(%rdi), %rax
  movq %rax, 48(%rdi)
  movq $0, 72(%rdi)
  movq %rbx, 80(%rdi)
  movq %rbp, 120(%rdi)
  leaq 8(%rsp), %rax
  movq %rax, 128(%rdi)
  movq %r12, 168(%rdi)
  movq %r13, 176(%rdi)
  movq %r14, 184(%rdi)
  movq %r15, 192(%rdi)
  movq (%rsp), %rax
  movq %rax, 200(%rdi)
  pushfq
  popq 208(%rdi)
  fnstcw 248(%rdi)
  stmxcsr 272(%rdi)
  jmp nightcap_darwin_finish_getcontext

  .p2align 4
  .globl nightcap_darwin_setcontext
  .hidden nightcap_darwin_setcontext
  .type nightcap_darwin_setcontext, @function
nightcap_darwin_setcontext:
  endbr64
  subq $8, %rsp
  call nightcap_darwin_enter_context
  # r11 holds the mcontext; it is scratch at a call boundary, as is rflags,
  # so neither is restored, and nothing is written to the target stack.
  movq %rax, %r11
  ldmxcsr 216(%r11)
  fldcw 192(%r11)
  movq 16(%r11), %rax
  movq 24(%r11), %rbx
  movq 32(%r11), %rcx
  movq 40(%r11), %rdx
  movq 48(%r11), %rdi
  movq 56(%r11), %rsi
  movq 64(%r11), %rbp
  movq 72(%r11), %rsp
  movq 80(%r11), %r8
  movq 88(%r11), %r9
  movq 96(%r11), %r10
  movq 112(%r11), %r12
  movq 120(%r11), %r13
  movq 128(%r11), %r14
  movq 136(%r11), %r15
  jmp *144(%r11)

  # makecontext's entry returns here, with uc_link in rbx.
  .p2align 4
  .globl nightcap_darwin_context_return
  .hidden nightcap_darwin_context_return
  .type nightcap_darwin_context_return, @function
nightcap_darwin_context_return:
  movq %rbx, %rdi
  testq %rdi, %rdi
  jz 1f
  call nightcap_darwin_setcontext
1:
  xorl %edi, %edi
  call exit@PLT
  ud2
  .popsection
)");

namespace {

void darwin_makecontext(abi::ucontext* uc, void (*entry)(), int argc, ...) {
    abi::darwin_mcontext64* mc = machine_context(uc);
    const auto top = reinterpret_cast<std::uintptr_t>(uc->uc_stack.ss_sp) + uc->uc_stack.ss_size;
    const int count = argc < 0 ? 0 : argc;
    const auto stacked = static_cast<std::uintptr_t>(count > 6 ? count - 6 : 0);
    // Arguments past six sit above the return address; entry starts as if called.
    const std::uintptr_t sp = ((top - stacked * 8) & ~std::uintptr_t{15}) - 8;
    auto* frame = reinterpret_cast<std::uint64_t*>(sp);
    frame[0] = reinterpret_cast<std::uint64_t>(&nightcap_darwin_context_return);
    std::uint64_t ThreadState::* const in_registers[] = {&ThreadState::__rdi, &ThreadState::__rsi, &ThreadState::__rdx,
                                                         &ThreadState::__rcx, &ThreadState::__r8,  &ThreadState::__r9};
    va_list args;
    va_start(args, argc);
    for (int i = 0; i < count; ++i) {
        // Darwin documents int arguments; a whole register carries a pointer through too.
        const auto value = va_arg(args, std::uint64_t);
        if (i < 6) {
            mc->__ss.*in_registers[i] = value;
        } else {
            frame[1 + i - 6] = value;
        }
    }
    va_end(args);
    mc->__ss.__rbx = reinterpret_cast<std::uint64_t>(uc->uc_link);
    mc->__ss.__rbp = 0;
    mc->__ss.__rsp = sp;
    mc->__ss.__rip = reinterpret_cast<std::uint64_t>(entry);
}

}  // namespace

bool raise_mach_exception(int host_signal, siginfo_t* info, void* context) {
    auto& host = *static_cast<ucontext_t*>(context);
    const std::optional<MachFault> fault = mach_fault(host_signal, *info, host);
    if (!fault || !mach::exception_armed(fault->type)) return false;
    abi::ucontext darwin{};
    context_to_darwin(host, darwin);
    if (mach::raise_exception(fault->type, fault->code, fault->subcode, darwin.__mcontext_data) !=
        abi::DARWIN_KERN_SUCCESS) {
        return false;
    }
    context_to_host(darwin, darwin.uc_sigmask, host);
    return true;
}

void raise_mach_crash(int host_signal, siginfo_t* info, void* context) {
    if (!mach::exception_armed(abi::DARWIN_EXC_CRASH)) return;
    auto& host = *static_cast<ucontext_t*>(context);
    const MachFault original = mach_fault(host_signal, *info, host).value_or(MachFault{0, 0, 0});
    // xnu's proc_prepareexit packs the signal, the exception and its code into code[0].
    const std::int64_t code = std::int64_t{darwin_signal_number(host_signal) & 0xff} << 24 |
                              std::int64_t{original.type & 0xf} << 20 | (original.code & 0xfffff);
    abi::ucontext darwin{};
    context_to_darwin(host, darwin);
    mach::raise_exception(abi::DARWIN_EXC_CRASH, code, original.subcode, darwin.__mcontext_data);
}

void chain_host_handler(int host_signal) {
    if (host_signal > 0 && host_signal < 64) {
        chained_host_signals.fetch_or(std::uint64_t{1} << host_signal, std::memory_order_acq_rel);
    }
}

namespace {

int darwin_sigemptyset(std::uint32_t* set) {
    *set = 0;
    return 0;
}

int darwin_sigaddset(std::uint32_t* set, int signal) {
    if (signal < 1 || signal >= abi::DARWIN_NSIG) return darwin_error(abi::DARWIN_EINVAL);
    *set |= 1U << (signal - 1);
    return 0;
}

struct DarwinStack {
    void* base;
    std::size_t size;
    std::int32_t flags;
};

// SS_ONSTACK is 1 on both; SS_DISABLE is 4 on Darwin and 2 here.
int darwin_sigaltstack(const DarwinStack* next, DarwinStack* previous) {
    constexpr std::int32_t kDisable = 4;
    stack_t wanted{}, before{};
    if (next != nullptr) {
        wanted.ss_sp = next->base, wanted.ss_size = next->size;
        wanted.ss_flags = (next->flags & kDisable) != 0 ? SS_DISABLE : 0;
    }
    const int result = host_call([&] { return ::sigaltstack(next != nullptr ? &wanted : nullptr, &before); });
    if (result == 0 && previous != nullptr) {
        const std::int32_t flags =
            (before.ss_flags & SS_ONSTACK) | ((before.ss_flags & SS_DISABLE) != 0 ? kDisable : 0);
        *previous = {before.ss_sp, before.ss_size, flags};
    }
    return result;
}

}  // namespace

void register_signal(loader::HostLibrary& library) {
    define(library, "_sigemptyset", &darwin_sigemptyset);
    define(library, "_sigaddset", &darwin_sigaddset);
    define(library, "_sigaltstack", &darwin_sigaltstack);
    define(library, "_sigaction", &darwin_sigaction);
    define(library, "_waitid", &darwin_waitid);
    define(library, "_signal", &darwin_signal);
    define(library, "_sigprocmask", &darwin_sigprocmask);
    define(library, "_pthread_sigmask", &darwin_pthread_sigmask);
    define(library, "_setjmp", &nightcap_darwin_setjmp);
    define(library, "__setjmp", &nightcap_darwin__setjmp);
    define(library, "_longjmp", &nightcap_darwin_longjmp);
    define(library, "__longjmp", &nightcap_darwin__longjmp);
    define(library, "_getcontext", &nightcap_darwin_getcontext);
    define(library, "_setcontext", &nightcap_darwin_setcontext);
    define(library, "_makecontext", &darwin_makecontext);
}

}  // namespace nightcap::darwin
