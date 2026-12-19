// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// sysctl, sysctlbyname and proc_pidinfo. Values are read-only and come from
// the host (CPUID, sysfs, /proc) or from identity.h. Buffer rules follow xnu:
// a short buffer gets ENOMEM and nothing, except for tables of processes or
// routes, which get the whole records that fit.

#include <cpuid.h>
#include <dirent.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <net/route.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "errno.h"
#include "generated/abi.h"
#include "generated/translate.h"
#include "nightcap/darwin/core_pinning.h"
#include "identity.h"
#include "images.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

using Bytes = std::string;

template <typename T>
Bytes raw(const T& value) {
    return Bytes(reinterpret_cast<const char*>(&value), sizeof value);
}

Bytes text(std::string_view value) {
    Bytes out(value);
    out.push_back('\0');
    return out;
}

Bytes int32(long value) { return raw(static_cast<std::int32_t>(value)); }
Bytes quad(std::uint64_t value) { return raw(value); }

std::string read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::optional<long> read_number(const std::string& path) {
    std::ifstream in(path);
    long value = 0;
    if (in >> value) return value;
    return std::nullopt;
}

std::int64_t now_ns(clockid_t clock) {
    timespec now{};
    clock_gettime(clock, &now);
    return now.tv_sec * 1'000'000'000LL + now.tv_nsec;
}

abi::timeval to_timeval(std::int64_t ns) {
    return {ns / 1'000'000'000, static_cast<std::int32_t>(ns % 1'000'000'000 / 1000)};
}

const abi::timeval& boot_time() {
    static const abi::timeval value = to_timeval(now_ns(CLOCK_REALTIME) - now_ns(CLOCK_BOOTTIME));
    return value;
}

struct Registers {
    unsigned a = 0, b = 0, c = 0, d = 0;
};

Registers cpuid(unsigned leaf, unsigned subleaf = 0) {
    Registers r;
    if (__get_cpuid_max(leaf & 0x80000000u, nullptr) >= leaf) __cpuid_count(leaf, subleaf, r.a, r.b, r.c, r.d);
    return r;
}

bool bit(unsigned value, int n) { return (value >> n) & 1u; }

// hw.optional.* values. AVX state needs the OS to save it, as on macOS.
struct Features {
    bool mmx, sse, sse2, sse3, ssse3, sse4_1, sse4_2, fma, movbe, aes, avx, f16c, rdrand;
    bool bmi1, hle, avx2, erms, rtm, mpx, sgx, adx, avx512f, avx512dq, avx512ifma, avx512cd, avx512bw, avx512vl,
        avx512vbmi, bmi2;
};

Features read_features() {
    const Registers one = cpuid(1), seven = cpuid(7);
    const bool osxsave = bit(one.c, 27);
    unsigned xcr0 = 0;
    if (osxsave) {
        unsigned high = 0;
        __asm__("xgetbv" : "=a"(xcr0), "=d"(high) : "c"(0));
    }
    const bool ymm = (xcr0 & 0x6u) == 0x6u;
    const bool zmm = ymm && (xcr0 & 0xe0u) == 0xe0u;
    Features f{};
    f.mmx = bit(one.d, 23);
    f.sse = bit(one.d, 25);
    f.sse2 = bit(one.d, 26);
    f.sse3 = bit(one.c, 0);
    f.ssse3 = bit(one.c, 9);
    f.sse4_1 = bit(one.c, 19);
    f.sse4_2 = bit(one.c, 20);
    f.movbe = bit(one.c, 22);
    f.aes = bit(one.c, 25);
    f.avx = ymm && bit(one.c, 28);
    f.fma = f.avx && bit(one.c, 12);
    f.f16c = f.avx && bit(one.c, 29);
    f.rdrand = bit(one.c, 30);
    f.bmi1 = bit(seven.b, 3);
    f.hle = bit(seven.b, 4);
    f.avx2 = f.avx && bit(seven.b, 5);
    f.bmi2 = bit(seven.b, 8);
    f.erms = bit(seven.b, 9);
    f.rtm = bit(seven.b, 11);
    f.mpx = bit(seven.b, 14);
    f.sgx = bit(seven.b, 2);
    f.adx = bit(seven.b, 19);
    f.avx512f = zmm && bit(seven.b, 16);
    f.avx512dq = f.avx512f && bit(seven.b, 17);
    f.avx512ifma = f.avx512f && bit(seven.b, 21);
    f.avx512cd = f.avx512f && bit(seven.b, 28);
    f.avx512bw = f.avx512f && bit(seven.b, 30);
    f.avx512vl = f.avx512f && bit(seven.b, 31);
    f.avx512vbmi = f.avx512f && bit(seven.c, 1);
    return f;
}

const Features& features() {
    static const Features value = read_features();
    return value;
}

// Intel family 6 models by Darwin CPU family; other CPUs get the newest
// family their features allow.
int cpu_family() {
    struct Generation {
        int family;
        unsigned models[4];
    };
    static const Generation kGenerations[] = {
        {abi::DARWIN_CPUFAMILY_INTEL_SANDYBRIDGE, {0x2a, 0x2d}},
        {abi::DARWIN_CPUFAMILY_INTEL_IVYBRIDGE, {0x3a, 0x3e}},
        {abi::DARWIN_CPUFAMILY_INTEL_HASWELL, {0x3c, 0x3f, 0x45, 0x46}},
        {abi::DARWIN_CPUFAMILY_INTEL_BROADWELL, {0x3d, 0x47, 0x4f, 0x56}},
        {abi::DARWIN_CPUFAMILY_INTEL_SKYLAKE, {0x4e, 0x5e, 0x55}},
        {abi::DARWIN_CPUFAMILY_INTEL_KABYLAKE, {0x8e, 0x9e}},
        {abi::DARWIN_CPUFAMILY_INTEL_ICELAKE, {0x7d, 0x7e, 0x6a, 0x6c}},
        {abi::DARWIN_CPUFAMILY_INTEL_COMETLAKE, {0xa5, 0xa6}},
    };
    const Registers vendor = cpuid(0), one = cpuid(1);
    const bool intel = vendor.b == 0x756e6547 && vendor.d == 0x49656e69 && vendor.c == 0x6c65746e;
    const unsigned model = ((one.a >> 4) & 0xfu) | ((one.a >> 12) & 0xf0u);
    if (intel && ((one.a >> 8) & 0xfu) == 6) {
        for (const Generation& g : kGenerations) {
            if (std::find(std::begin(g.models), std::end(g.models), model) != std::end(g.models)) return g.family;
        }
    }
    const Features& f = features();
    if (f.avx512f) return abi::DARWIN_CPUFAMILY_INTEL_ICELAKE;
    if (f.avx2) return abi::DARWIN_CPUFAMILY_INTEL_KABYLAKE;
    if (f.avx) return abi::DARWIN_CPUFAMILY_INTEL_SANDYBRIDGE;
    return abi::DARWIN_CPUFAMILY_INTEL_PENRYN;
}

std::string cpu_brand() {
    if (__get_cpuid_max(0x80000000u, nullptr) < 0x80000004u) return "Intel(R) Core(TM) CPU";
    char brand[49] = {};
    for (unsigned i = 0; i < 3; ++i) {
        const Registers r = cpuid(0x80000002u + i);
        const unsigned words[] = {r.a, r.b, r.c, r.d};
        std::memcpy(brand + 16 * i, words, sizeof words);
    }
    std::string_view view(brand);
    view.remove_prefix(std::min(view.find_first_not_of(' '), view.size()));
    return std::string(view.substr(0, view.find_last_not_of(' ') + 1));
}

std::string cpu_vendor() {
    const Registers r = cpuid(0);
    char vendor[13] = {};
    std::memcpy(vendor, &r.b, 4);
    std::memcpy(vendor + 4, &r.d, 4);
    std::memcpy(vendor + 8, &r.c, 4);
    return vendor;
}

struct Topology {
    int configured = 1, online = 1, physical = 1, packages = 1;
};

Topology read_topology() {
    Topology t;
    t.configured = static_cast<int>(std::max(1L, sysconf(_SC_NPROCESSORS_CONF)));
    t.online = static_cast<int>(std::max(1L, sysconf(_SC_NPROCESSORS_ONLN)));
    std::set<std::pair<long, long>> cores;
    std::set<long> packages;
    for (int i = 0; i < t.configured; ++i) {
        const std::string base = "/sys/devices/system/cpu/cpu" + std::to_string(i) + "/topology/";
        const auto package = read_number(base + "physical_package_id");
        const auto core = read_number(base + "core_id");
        if (!package || !core) continue;
        cores.insert({*package, *core});
        packages.insert(*package);
    }
    t.physical = cores.empty() ? t.online : static_cast<int>(cores.size());
    t.packages = packages.empty() ? 1 : static_cast<int>(packages.size());
    return t;
}

Topology topology() {
    static const Topology host = read_topology();
    Topology told = host;
    told.configured = ReportedCpus(host.configured);
    told.online = ReportedCpus(host.online);
    told.physical = ReportedCpus(host.physical);
    return told;
}

long darwin_sysconf(int name) {
    errno = 0;
    long result = sysconf(generated::sysconf_to_host(name, -1));
    store_host_errno();
    if (result > 0 && (name == abi::DARWIN__SC_NPROCESSORS_CONF || name == abi::DARWIN__SC_NPROCESSORS_ONLN)) {
        result = ReportedCpus(static_cast<int>(result));
    }
    return result;
}

struct Frequency {
    std::uint64_t base = 0, min = 0, max = 0;
};

Frequency read_frequency() {
    constexpr char kDir[] = "/sys/devices/system/cpu/cpu0/cpufreq/";
    const auto khz = [&](const char* file) -> std::uint64_t {
        const auto value = read_number(std::string(kDir) + file);
        return value && *value > 0 ? static_cast<std::uint64_t>(*value) * 1000 : 0;
    };
    Frequency f{khz("base_frequency"), khz("cpuinfo_min_freq"), khz("cpuinfo_max_freq")};
    if (f.base == 0) f.base = f.max;
    if (f.base == 0) {
        std::istringstream info(read_file("/proc/cpuinfo"));
        for (std::string line; std::getline(info, line);) {
            if (line.rfind("cpu MHz", 0) != 0) continue;
            const auto colon = line.find(':');
            if (colon != std::string::npos)
                f.base = static_cast<std::uint64_t>(std::strtod(line.c_str() + colon + 1, nullptr) * 1e6);
            break;
        }
    }
    if (f.min == 0) f.min = f.base;
    if (f.max == 0) f.max = f.base;
    return f;
}

const Frequency& frequency() {
    static const Frequency value = read_frequency();
    return value;
}

std::uint64_t memory_size() {
    return static_cast<std::uint64_t>(sysconf(_SC_PHYS_PAGES)) * static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE));
}

std::optional<Bytes> cache(int name) {
    const long size = sysconf(name);
    if (size <= 0) return std::nullopt;
    return quad(static_cast<std::uint64_t>(size));
}

std::optional<Bytes> flag(bool on) { return int32(on ? 1 : 0); }

std::string host_name() {
    char name[256] = {};
    gethostname(name, sizeof name - 1);
    return name;
}

using Read = std::optional<Bytes> (*)();

// A name, its fixed MIB when it has one, and its value. Entries without a
// name are the int-sized MIB forms of values that are quads by name.
struct Node {
    std::string_view name;
    int top, second;
    Read read;
};

// clang-format off
const Node kNodes[] = {
    {"kern.ostype", abi::DARWIN_CTL_KERN, abi::DARWIN_KERN_OSTYPE, [] -> std::optional<Bytes> { return text("Darwin"); }},
    {"kern.osrelease", abi::DARWIN_CTL_KERN, abi::DARWIN_KERN_OSRELEASE,
     [] -> std::optional<Bytes> { return text(identity::kRelease); }},
    {"kern.version", abi::DARWIN_CTL_KERN, abi::DARWIN_KERN_VERSION,
     [] -> std::optional<Bytes> { return text(identity::kKernelVersion); }},
    {"kern.osversion", abi::DARWIN_CTL_KERN, abi::DARWIN_KERN_OSVERSION,
     [] -> std::optional<Bytes> { return text(identity::kBuild); }},
    {"kern.osproductversion", 0, 0, [] -> std::optional<Bytes> { return text(identity::kProductVersion); }},
    {"kern.hostname", abi::DARWIN_CTL_KERN, abi::DARWIN_KERN_HOSTNAME,
     [] -> std::optional<Bytes> { return text(host_name()); }},
    {"kern.argmax", abi::DARWIN_CTL_KERN, abi::DARWIN_KERN_ARGMAX,
     [] -> std::optional<Bytes> { return int32(sysconf(_SC_ARG_MAX)); }},
    {"kern.boottime", abi::DARWIN_CTL_KERN, abi::DARWIN_KERN_BOOTTIME,
     [] -> std::optional<Bytes> { return raw(boot_time()); }},

    {"hw.machine", abi::DARWIN_CTL_HW, abi::DARWIN_HW_MACHINE,
     [] -> std::optional<Bytes> { return text(identity::kMachine); }},
    {"hw.model", abi::DARWIN_CTL_HW, abi::DARWIN_HW_MODEL, [] -> std::optional<Bytes> { return text(identity::kModel); }},
    {"hw.ncpu", abi::DARWIN_CTL_HW, abi::DARWIN_HW_NCPU,
     [] -> std::optional<Bytes> { return int32(topology().configured); }},
    {"hw.activecpu", abi::DARWIN_CTL_HW, abi::DARWIN_HW_AVAILCPU,
     [] -> std::optional<Bytes> { return int32(topology().online); }},
    {"hw.logicalcpu", 0, 0, [] -> std::optional<Bytes> { return int32(topology().online); }},
    {"hw.logicalcpu_max", 0, 0, [] -> std::optional<Bytes> { return int32(topology().configured); }},
    {"hw.physicalcpu", 0, 0, [] -> std::optional<Bytes> { return int32(topology().physical); }},
    {"hw.physicalcpu_max", 0, 0, [] -> std::optional<Bytes> { return int32(topology().physical); }},
    {"hw.packages", 0, 0, [] -> std::optional<Bytes> { return int32(topology().packages); }},
    {"hw.byteorder", abi::DARWIN_CTL_HW, abi::DARWIN_HW_BYTEORDER, [] -> std::optional<Bytes> { return int32(1234); }},
    {"hw.memsize", abi::DARWIN_CTL_HW, abi::DARWIN_HW_MEMSIZE, [] -> std::optional<Bytes> { return quad(memory_size()); }},
    {"hw.physmem", abi::DARWIN_CTL_HW, abi::DARWIN_HW_PHYSMEM,
     [] -> std::optional<Bytes> { return raw(static_cast<std::uint32_t>(std::min<std::uint64_t>(memory_size(), UINT32_MAX))); }},
    {"hw.pagesize", 0, 0, [] -> std::optional<Bytes> { return quad(static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE))); }},
    {"", abi::DARWIN_CTL_HW, abi::DARWIN_HW_PAGESIZE, [] -> std::optional<Bytes> { return int32(sysconf(_SC_PAGESIZE)); }},
    {"hw.cpufrequency", 0, 0, [] -> std::optional<Bytes> { return quad(frequency().base); }},
    {"hw.cpufrequency_min", 0, 0, [] -> std::optional<Bytes> { return quad(frequency().min); }},
    {"hw.cpufrequency_max", 0, 0, [] -> std::optional<Bytes> { return quad(frequency().max); }},
    {"", abi::DARWIN_CTL_HW, abi::DARWIN_HW_CPU_FREQ,
     [] -> std::optional<Bytes> { return raw(static_cast<std::uint32_t>(std::min<std::uint64_t>(frequency().base, UINT32_MAX))); }},
    {"hw.cputype", 0, 0, [] -> std::optional<Bytes> { return int32(abi::DARWIN_CPU_TYPE_X86_64); }},
    {"hw.cpusubtype", 0, 0, [] -> std::optional<Bytes> {
       const Features& f = features();
       const bool haswell = f.avx2 && f.bmi1 && f.bmi2 && f.fma && f.movbe;
       return int32(haswell ? abi::DARWIN_CPU_SUBTYPE_X86_64_H : abi::DARWIN_CPU_SUBTYPE_X86_64_ALL);
     }},
    {"hw.cpufamily", 0, 0, [] -> std::optional<Bytes> { return int32(cpu_family()); }},
    {"hw.cpu64bit_capable", 0, 0, [] -> std::optional<Bytes> { return int32(1); }},
    {"hw.cachelinesize", 0, 0, [] { return cache(_SC_LEVEL1_DCACHE_LINESIZE); }},
    {"hw.l1icachesize", 0, 0, [] { return cache(_SC_LEVEL1_ICACHE_SIZE); }},
    {"hw.l1dcachesize", 0, 0, [] { return cache(_SC_LEVEL1_DCACHE_SIZE); }},
    {"hw.l2cachesize", 0, 0, [] { return cache(_SC_LEVEL2_CACHE_SIZE); }},
    {"hw.l3cachesize", 0, 0, [] { return cache(_SC_LEVEL3_CACHE_SIZE); }},

    {"hw.optional.floatingpoint", 0, 0, [] { return flag(true); }},
    {"hw.optional.x86_64", 0, 0, [] { return flag(true); }},
    {"hw.optional.mmx", 0, 0, [] { return flag(features().mmx); }},
    {"hw.optional.sse", 0, 0, [] { return flag(features().sse); }},
    {"hw.optional.sse2", 0, 0, [] { return flag(features().sse2); }},
    {"hw.optional.sse3", 0, 0, [] { return flag(features().sse3); }},
    {"hw.optional.supplementalsse3", 0, 0, [] { return flag(features().ssse3); }},
    {"hw.optional.sse4_1", 0, 0, [] { return flag(features().sse4_1); }},
    {"hw.optional.sse4_2", 0, 0, [] { return flag(features().sse4_2); }},
    {"hw.optional.aes", 0, 0, [] { return flag(features().aes); }},
    {"hw.optional.avx1_0", 0, 0, [] { return flag(features().avx); }},
    {"hw.optional.rdrand", 0, 0, [] { return flag(features().rdrand); }},
    {"hw.optional.f16c", 0, 0, [] { return flag(features().f16c); }},
    {"hw.optional.enfstrg", 0, 0, [] { return flag(features().erms); }},
    {"hw.optional.fma", 0, 0, [] { return flag(features().fma); }},
    {"hw.optional.avx2_0", 0, 0, [] { return flag(features().avx2); }},
    {"hw.optional.bmi1", 0, 0, [] { return flag(features().bmi1); }},
    {"hw.optional.bmi2", 0, 0, [] { return flag(features().bmi2); }},
    {"hw.optional.rtm", 0, 0, [] { return flag(features().rtm); }},
    {"hw.optional.hle", 0, 0, [] { return flag(features().hle); }},
    {"hw.optional.adx", 0, 0, [] { return flag(features().adx); }},
    {"hw.optional.mpx", 0, 0, [] { return flag(features().mpx); }},
    {"hw.optional.sgx", 0, 0, [] { return flag(features().sgx); }},
    {"hw.optional.avx512f", 0, 0, [] { return flag(features().avx512f); }},
    {"hw.optional.avx512cd", 0, 0, [] { return flag(features().avx512cd); }},
    {"hw.optional.avx512dq", 0, 0, [] { return flag(features().avx512dq); }},
    {"hw.optional.avx512bw", 0, 0, [] { return flag(features().avx512bw); }},
    {"hw.optional.avx512vl", 0, 0, [] { return flag(features().avx512vl); }},
    {"hw.optional.avx512ifma", 0, 0, [] { return flag(features().avx512ifma); }},
    {"hw.optional.avx512vbmi", 0, 0, [] { return flag(features().avx512vbmi); }},

    {"machdep.cpu.brand_string", 0, 0, [] -> std::optional<Bytes> { return text(cpu_brand()); }},
    {"machdep.cpu.vendor", 0, 0, [] -> std::optional<Bytes> { return text(cpu_vendor()); }},
    {"machdep.cpu.core_count", 0, 0, [] -> std::optional<Bytes> { return int32(topology().physical); }},
    {"machdep.cpu.thread_count", 0, 0, [] -> std::optional<Bytes> { return int32(topology().online); }},
    {"machdep.cpu.logical_per_package", 0, 0,
     [] -> std::optional<Bytes> { return int32(std::max(1, topology().online / topology().packages)); }},
    // xnu folds the extended model into families 6 and 15, and the extended family into 15.
    {"machdep.cpu.family", 0, 0, [] -> std::optional<Bytes> {
         const unsigned a = cpuid(1).a, family = (a >> 8) & 0xf;
         return int32(static_cast<int>(family == 0xf ? family + ((a >> 20) & 0xff) : family));
     }},
    {"machdep.cpu.model", 0, 0, [] -> std::optional<Bytes> {
         const unsigned a = cpuid(1).a, family = (a >> 8) & 0xf, model = (a >> 4) & 0xf;
         return int32(static_cast<int>(family == 6 || family == 0xf ? model + (((a >> 16) & 0xf) << 4) : model));
     }},
    {"machdep.cpu.stepping", 0, 0, [] -> std::optional<Bytes> { return int32(static_cast<int>(cpuid(1).a & 0xf)); }},
    {"machdep.cpu.feature_bits", 0, 0, [] -> std::optional<Bytes> {
         const Registers r = cpuid(1);
         return quad(std::uint64_t{r.c} << 32 | r.d);
     }},
    {"machdep.cpu.extfeature_bits", 0, 0, [] -> std::optional<Bytes> {
         const Registers r = cpuid(0x80000001u);
         return quad(std::uint64_t{r.c} << 32 | r.d);
     }},
};
// clang-format on

// --- Processes, from /proc.

struct HostProcess {
    int pid = 0, ppid = 0, pgid = 0, tty = 0, tpgid = 0;
    char state = 'R';
    long nice = 0;
    unsigned long long start_ticks = 0;
    std::string comm;
    unsigned uid[3] = {}, gid[3] = {};
    std::vector<unsigned> groups;
};

std::optional<HostProcess> read_process(int pid) {
    const std::string dir = "/proc/" + std::to_string(pid);
    const std::string stat = read_file(dir + "/stat");
    const auto open = stat.find('('), close = stat.rfind(')');
    if (open == std::string::npos || close == std::string::npos || close < open) return std::nullopt;
    HostProcess p;
    p.pid = pid;
    p.comm = stat.substr(open + 1, close - open - 1);
    std::istringstream fields(stat.substr(close + 2));
    long skip = 0;
    fields >> p.state >> p.ppid >> p.pgid >> skip >> p.tty >> p.tpgid;
    for (int i = 0; i < 10; ++i) fields >> skip;  // flags through priority
    fields >> p.nice >> skip >> skip >> p.start_ticks;
    if (!fields) return std::nullopt;

    std::istringstream status(read_file(dir + "/status"));
    for (std::string line; std::getline(status, line);) {
        std::istringstream values(line.substr(line.find(':') + 1));
        if (line.rfind("Uid:", 0) == 0) values >> p.uid[0] >> p.uid[1] >> p.uid[2];
        if (line.rfind("Gid:", 0) == 0) values >> p.gid[0] >> p.gid[1] >> p.gid[2];
        if (line.rfind("Groups:", 0) == 0) {
            for (unsigned g = 0; values >> g;) p.groups.push_back(g);
        }
    }
    // Darwin names a process after its executable, which here is the Mach-O file.
    if (pid == getpid()) {
        const std::string path = executable_path();
        p.comm = path.substr(path.rfind('/') + 1);
    }
    return p;
}

char darwin_state(char state) {
    switch (state) {
    case 'R': return abi::DARWIN_SRUN;
    case 'T':
    case 't': return abi::DARWIN_SSTOP;
    case 'Z':
    case 'X': return abi::DARWIN_SZOMB;
    default: return abi::DARWIN_SSLEEP;
    }
}

abi::kinfo_proc to_kinfo(const HostProcess& host) {
    abi::kinfo_proc out{};
    abi::extern_proc& p = out.kp_proc;
    abi::eproc& e = out.kp_eproc;
    const auto hz = static_cast<std::int64_t>(sysconf(_SC_CLK_TCK));
    const abi::timeval& boot = boot_time();
    const std::int64_t start =
        (boot.tv_sec * 1'000'000 + boot.tv_usec) * 1000 +
        static_cast<std::int64_t>(host.start_ticks) * 1'000'000'000 / std::max<std::int64_t>(hz, 1);
    const abi::timeval started = to_timeval(start);
    std::memcpy(p.p_un, &started, sizeof started);  // p_un.__p_starttime
    p.p_flag = abi::DARWIN_P_LP64;                  // x86-64 only; Crashpad picks register layouts by it
    p.p_stat = darwin_state(host.state);
    p.p_pid = host.pid;
    p.p_nice = static_cast<char>(host.nice);
    host.comm.copy(p.p_comm, std::min<std::size_t>(host.comm.size(), abi::DARWIN_MAXCOMLEN));
    e.e_ppid = host.ppid;
    e.e_pgid = host.pgid;
    e.e_tpgid = host.tpgid;
    e.e_tdev = host.tty == 0 ? -1 : host.tty;
    e.e_pcred.p_ruid = host.uid[0];
    e.e_pcred.p_svuid = host.uid[2];
    e.e_pcred.p_rgid = host.gid[0];
    e.e_pcred.p_svgid = host.gid[2];
    e.e_ucred.cr_ref = 1;
    e.e_ucred.cr_uid = host.uid[1];
    e.e_ucred.cr_groups[0] = host.gid[1];
    std::size_t groups = 1;
    for (unsigned g : host.groups) {
        if (groups == std::size(e.e_ucred.cr_groups)) break;
        if (g != host.gid[1]) e.e_ucred.cr_groups[groups++] = g;
    }
    e.e_ucred.cr_ngroups = static_cast<std::int16_t>(groups);
    return out;
}

std::vector<int> host_pids() {
    std::vector<int> pids;
    if (DIR* dir = opendir("/proc")) {
        while (const dirent* entry = readdir(dir)) {
            char* end = nullptr;
            const long pid = std::strtol(entry->d_name, &end, 10);
            if (*end == '\0' && pid > 0) pids.push_back(static_cast<int>(pid));
        }
        closedir(dir);
    }
    return pids;
}

// KERN_PROCARGS2: argc, the executable path padded to pointer alignment, then
// the argument and environment strings.
std::optional<Bytes> process_arguments(int pid) {
    const std::string dir = "/proc/" + std::to_string(pid);
    std::string exe;
    if (pid == getpid()) {
        exe = executable_path();
    } else {
        char target[4096];
        const ssize_t length = readlink((dir + "/exe").c_str(), target, sizeof target);
        if (length > 0) exe.assign(target, static_cast<std::size_t>(length));
    }
    if (exe.empty()) return std::nullopt;
    const std::string cmdline = read_file(dir + "/cmdline");
    Bytes out = int32(std::count(cmdline.begin(), cmdline.end(), '\0'));
    out += exe;
    out.push_back('\0');
    while (out.size() % sizeof(void*) != 0) out.push_back('\0');
    out += cmdline;
    out += read_file(dir + "/environ");
    return out;
}

// --- Replies, as xnu's sysctl_old_user gives them.

int reply(const Bytes& value, void* old, std::size_t* oldlen) {
    if (old == nullptr) {
        if (oldlen != nullptr) *oldlen = value.size();
        return 0;
    }
    if (oldlen == nullptr || *oldlen < value.size()) {
        if (oldlen != nullptr) *oldlen = 0;
        return abi::DARWIN_ENOMEM;
    }
    std::memcpy(old, value.data(), value.size());
    *oldlen = value.size();
    return 0;
}

std::size_t total_size(const std::vector<Bytes>& records) {
    std::size_t total = 0;
    for (const Bytes& record : records) total += record.size();
    return total;
}

// Without a buffer, the estimate leaves room for the table to grow before
// the caller asks again.
int reply_records(const std::vector<Bytes>& records, std::size_t estimate, void* old, std::size_t* oldlen) {
    if (old == nullptr) {
        if (oldlen != nullptr) *oldlen = estimate;
        return 0;
    }
    const std::size_t room = oldlen == nullptr ? 0 : *oldlen;
    std::size_t used = 0;
    int error = 0;
    for (const Bytes& record : records) {
        if (record.size() > room - used) {
            error = abi::DARWIN_ENOMEM;
            break;
        }
        std::memcpy(static_cast<char*>(old) + used, record.data(), record.size());
        used += record.size();
    }
    if (oldlen != nullptr) *oldlen = used;
    return error;
}

int process_table(const int* selector, unsigned count, void* old, std::size_t* oldlen) {
    std::vector<Bytes> rows;
    // xnu takes KERN_PROC_ALL with or without a trailing argument.
    if ((count == 1 || count == 2) && selector[0] == abi::DARWIN_KERN_PROC_ALL) {
        const std::vector<int> pids = host_pids();
        const std::size_t estimate = (pids.size() + pids.size() / 8 + 16) * sizeof(abi::kinfo_proc);
        if (old == nullptr) return reply_records(rows, estimate, old, oldlen);
        for (int pid : pids) {
            if (auto p = read_process(pid)) rows.push_back(raw(to_kinfo(*p)));
        }
        return reply_records(rows, estimate, old, oldlen);
    }
    if (count == 2 && selector[0] == abi::DARWIN_KERN_PROC_PID) {
        if (auto p = read_process(selector[1])) rows.push_back(raw(to_kinfo(*p)));
        return reply_records(rows, total_size(rows), old, oldlen);
    }
    return abi::DARWIN_EINVAL;
}

// --- Routes, from /proc/net/route and /proc/net/ipv6_route.

static_assert(RTF_UP == abi::DARWIN_RTF_UP && RTF_GATEWAY == abi::DARWIN_RTF_GATEWAY &&
              RTF_HOST == abi::DARWIN_RTF_HOST);
constexpr int kRouteFlags = RTF_UP | RTF_GATEWAY | RTF_HOST;

Bytes inet(std::uint32_t address) {
    abi::sockaddr_in out{};
    out.sin_len = sizeof out;
    out.sin_family = abi::DARWIN_AF_INET;
    out.sin_addr.s_addr = address;
    return raw(out);
}

Bytes inet6(const std::uint8_t (&address)[16]) {
    abi::sockaddr_in6 out{};
    out.sin6_len = sizeof out;
    out.sin6_family = abi::DARWIN_AF_INET6;
    std::memcpy(out.sin6_addr.__u6_addr, address, sizeof address);
    return raw(out);
}

// Darwin's gateway for a route without one is the interface's link address.
Bytes link_address(const std::string& interface, unsigned index) {
    abi::sockaddr_dl out{};
    out.sdl_len = sizeof out;
    out.sdl_family = abi::DARWIN_AF_LINK;
    out.sdl_index = static_cast<std::uint16_t>(index);
    const long type = read_number("/sys/class/net/" + interface + "/type").value_or(0);
    out.sdl_type = type == ARPHRD_ETHER      ? abi::DARWIN_IFT_ETHER
                   : type == ARPHRD_LOOPBACK ? abi::DARWIN_IFT_LOOP
                                             : abi::DARWIN_IFT_OTHER;
    return raw(out);
}

// An RTM_GET message as a route dump writes it: the header, then DST,
// GATEWAY and, unless it is a host route, NETMASK. Every address here is a
// multiple of four bytes long, the alignment Darwin pads them to.
Bytes route_message(const std::string& interface, int flags, long mtu, const Bytes& destination, const Bytes& gateway,
                    const Bytes& netmask) {
    const unsigned index = if_nametoindex(interface.c_str());
    const bool host = (flags & RTF_HOST) != 0;
    const Bytes via = (flags & RTF_GATEWAY) != 0 ? gateway : link_address(interface, index);
    if (mtu <= 0) mtu = read_number("/sys/class/net/" + interface + "/mtu").value_or(0);
    abi::rt_msghdr header{};
    header.rtm_msglen =
        static_cast<std::uint16_t>(sizeof header + destination.size() + via.size() + (host ? 0 : netmask.size()));
    header.rtm_version = abi::DARWIN_RTM_VERSION;
    header.rtm_type = abi::DARWIN_RTM_GET;
    header.rtm_index = static_cast<std::uint16_t>(index);
    header.rtm_flags = flags & kRouteFlags;
    header.rtm_addrs = abi::DARWIN_RTA_DST | abi::DARWIN_RTA_GATEWAY | (host ? 0 : abi::DARWIN_RTA_NETMASK);
    header.rtm_rmx.rmx_mtu = static_cast<std::uint32_t>(std::max(mtu, 0L));
    return raw(header) + destination + via + (host ? Bytes() : netmask);
}

bool hex_bytes(std::string_view text, std::uint8_t (&out)[16]) {
    if (text.size() != 32) return false;
    for (std::size_t i = 0; i < 16; ++i) {
        const char* digits = text.data() + 2 * i;
        const auto [end, error] = std::from_chars(digits, digits + 2, out[i], 16);
        if (error != std::errc{} || end != digits + 2) return false;
    }
    return true;
}

std::vector<Bytes> host_routes(int family, int operation, int flags) {
    const auto wanted = [&](unsigned long route) {
        return (route & RTF_UP) != 0 &&
               (operation == abi::DARWIN_NET_RT_DUMP || (route & static_cast<unsigned>(flags & kRouteFlags)) != 0);
    };
    std::vector<Bytes> out;
    std::string line;
    if (family == abi::DARWIN_AF_UNSPEC || family == abi::DARWIN_AF_INET) {
        // Addresses are network order printed as host-order hex.
        std::istringstream table(read_file("/proc/net/route"));
        std::getline(table, line);
        while (std::getline(table, line)) {
            std::istringstream fields(line);
            std::string interface;
            unsigned long destination = 0, gateway = 0, route = 0, mask = 0;
            long skip = 0, mtu = 0;
            fields >> interface >> std::hex >> destination >> gateway >> route >> std::dec >> skip >> skip >> skip >>
                std::hex >> mask >> std::dec >> mtu;
            if (!fields || !wanted(route)) continue;
            out.push_back(
                route_message(interface, static_cast<int>(route), mtu, inet(static_cast<std::uint32_t>(destination)),
                              inet(static_cast<std::uint32_t>(gateway)), inet(static_cast<std::uint32_t>(mask))));
        }
    }
    if (family == abi::DARWIN_AF_UNSPEC || family == abi::DARWIN_AF_INET6) {
        // dst, dst prefix, src, src prefix, next hop, metric, refs, use, flags, iface.
        std::istringstream table(read_file("/proc/net/ipv6_route"));
        while (std::getline(table, line)) {
            std::istringstream fields(line);
            std::string destination, source, next_hop, interface;
            unsigned long prefix = 0, skip = 0, route = 0;
            fields >> destination >> std::hex >> prefix >> source >> skip >> next_hop >> skip >> skip >> skip >>
                route >> interface;
            std::uint8_t to[16], via[16], mask[16] = {};
            if (!fields || prefix > 128 || !hex_bytes(destination, to) || !hex_bytes(next_hop, via) || !wanted(route))
                continue;
            for (unsigned long bit = 0; bit < prefix; ++bit)
                mask[bit / 8] = static_cast<std::uint8_t>(mask[bit / 8] | 0x80u >> (bit % 8));
            out.push_back(
                route_message(interface, static_cast<int>(route & kRouteFlags), 0, inet6(to), inet6(via), inet6(mask)));
        }
    }
    return out;
}

// The MIB tail after {CTL_NET, PF_ROUTE}: protocol, family, operation, flags.
int route_table(const int* selector, unsigned count, void* old, std::size_t* oldlen) {
    if (count != 4 || selector[0] != 0) return abi::DARWIN_EINVAL;
    if (selector[2] != abi::DARWIN_NET_RT_DUMP && selector[2] != abi::DARWIN_NET_RT_FLAGS) return abi::DARWIN_EINVAL;
    const std::vector<Bytes> routes = host_routes(selector[1], selector[2], selector[3]);
    const std::size_t size = total_size(routes);
    return reply_records(routes, size + size / 8 + 2 * (sizeof(abi::rt_msghdr) + 64), old, oldlen);
}

const Node* find_name(std::string_view name) {
    for (const Node& node : kNodes) {
        if (!node.name.empty() && node.name == name) return &node;
    }
    return nullptr;
}

const Node* find_mib(const int* mib, unsigned count) {
    if (count != 2) return nullptr;
    for (const Node& node : kNodes) {
        if (node.top != 0 && node.top == mib[0] && node.second == mib[1]) return &node;
    }
    return nullptr;
}

// Returns 0 or a Darwin errno.
int answer(const Node* node, void* old, std::size_t* oldlen, const void* in, std::size_t in_size) {
    if (node == nullptr) return abi::DARWIN_ENOENT;
    const std::optional<Bytes> value = node->read();
    if (!value) return abi::DARWIN_ENOENT;
    if (in != nullptr || in_size != 0) return abi::DARWIN_EPERM;
    return reply(*value, old, oldlen);
}

int lookup(const int* mib, unsigned count, void* old, std::size_t* oldlen, const void* in, std::size_t in_size) {
    if (mib == nullptr || count < 2 || count > abi::DARWIN_CTL_MAXNAME) return abi::DARWIN_EINVAL;
    if (mib[0] == abi::DARWIN_CTL_KERN && mib[1] == abi::DARWIN_KERN_PROC) {
        if (in != nullptr || in_size != 0) return abi::DARWIN_EPERM;
        return process_table(mib + 2, count - 2, old, oldlen);
    }
    if (mib[0] == abi::DARWIN_CTL_KERN && mib[1] == abi::DARWIN_KERN_PROCARGS2) {
        if (count != 3) return abi::DARWIN_EINVAL;
        if (in != nullptr || in_size != 0) return abi::DARWIN_EPERM;
        const std::optional<Bytes> args = process_arguments(mib[2]);
        return args ? reply(*args, old, oldlen) : abi::DARWIN_EINVAL;
    }
    if (mib[0] == abi::DARWIN_CTL_NET && mib[1] == abi::DARWIN_PF_ROUTE) {
        if (in != nullptr || in_size != 0) return abi::DARWIN_EPERM;
        return route_table(mib + 2, count - 2, old, oldlen);
    }
    return answer(find_mib(mib, count), old, oldlen, in, in_size);
}

int darwin_sysctl(int* mib, unsigned count, void* old, std::size_t* oldlen, void* in, std::size_t in_size) {
    const int error = lookup(mib, count, old, oldlen, in, in_size);
    return error == 0 ? 0 : darwin_error(error);
}

int darwin_sysctlbyname(const char* name, void* old, std::size_t* oldlen, void* in, std::size_t in_size) {
    if (name == nullptr) return darwin_error(abi::DARWIN_EINVAL);
    const int error = answer(find_name(name), old, oldlen, in, in_size);
    return error == 0 ? 0 : darwin_error(error);
}

std::uint32_t fd_type(const std::string& target) {
    if (target.rfind("socket:", 0) == 0) return abi::DARWIN_PROX_FDTYPE_SOCKET;
    if (target.rfind("pipe:", 0) == 0) return abi::DARWIN_PROX_FDTYPE_PIPE;
    if (target == "anon_inode:[eventpoll]") return abi::DARWIN_PROX_FDTYPE_KQUEUE;
    return abi::DARWIN_PROX_FDTYPE_VNODE;
}

// libproc returns 0 on failure, with errno set.
int darwin_proc_pidinfo(int pid, int flavor, std::uint64_t, void* buffer, int size) {
    if (flavor != abi::DARWIN_PROC_PIDLISTFDS) {
        darwin_error(abi::DARWIN_EINVAL);
        return 0;
    }
    const std::string dir = "/proc/" + std::to_string(pid) + "/fd";
    DIR* fds = pid > 0 ? opendir(dir.c_str()) : nullptr;
    if (fds == nullptr) {
        darwin_error(pid > 0 && errno == EACCES ? abi::DARWIN_EPERM : abi::DARWIN_ESRCH);
        return 0;
    }
    const int own = pid == getpid() ? dirfd(fds) : -1;
    std::vector<abi::proc_fdinfo> rows;
    while (const dirent* entry = readdir(fds)) {
        char* end = nullptr;
        const long fd = std::strtol(entry->d_name, &end, 10);
        if (*end != '\0' || entry->d_name[0] == '\0' || fd == own) continue;
        char target[256];
        const ssize_t length = readlink((dir + "/" + entry->d_name).c_str(), target, sizeof target);
        if (length < 0) continue;
        rows.push_back({static_cast<std::int32_t>(fd), fd_type(std::string(target, static_cast<std::size_t>(length)))});
    }
    closedir(fds);
    constexpr auto kRow = static_cast<int>(sizeof(abi::proc_fdinfo));
    if (buffer == nullptr) return static_cast<int>(rows.size() + 20) * kRow;
    const auto fit = std::min(rows.size(), static_cast<std::size_t>(std::max(size, 0) / kRow));
    std::memcpy(buffer, rows.data(), fit * sizeof(abi::proc_fdinfo));
    return static_cast<int>(fit) * kRow;
}

// Darwin copies pbi_name (2 * MAXCOMLEN bytes) and refuses a smaller buffer.
int darwin_proc_name(int pid, char* buffer, std::uint32_t size) {
    constexpr std::size_t kName = 2 * abi::DARWIN_MAXCOMLEN;
    if (size < kName) {
        darwin_error(abi::DARWIN_ENOMEM);
        return 0;
    }
    const std::optional<HostProcess> process = pid > 0 ? read_process(pid) : std::nullopt;
    if (!process) {
        darwin_error(abi::DARWIN_ESRCH);
        return 0;
    }
    const std::size_t length = process->comm.copy(buffer, kName - 1);
    buffer[length] = '\0';
    return static_cast<int>(length);
}

}  // namespace

void register_sysctl(loader::HostLibrary& library) {
    define(library, "_sysctl", &darwin_sysctl);
    define(library, "_sysctlbyname", &darwin_sysctlbyname);
    define(library, "_sysconf", &darwin_sysconf);
    define(library, "_proc_pidinfo", &darwin_proc_pidinfo);
    define(library, "_proc_name", &darwin_proc_name);
}

}  // namespace nightcap::darwin
