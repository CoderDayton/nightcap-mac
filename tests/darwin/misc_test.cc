// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

#include <unistd.h>
#include <unwind.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "probe_image.h"

struct dwarf_eh_bases {
  void* tbase;
  void* dbase;
  void* func;
};
extern "C" const void* _Unwind_Find_FDE(void* pc, dwarf_eh_bases* bases);

namespace nightcap::darwin {
namespace {

using testing::load_probe;
using testing::probe;

class DarwinMisc : public ::testing::Test {
 protected:
  static void SetUpTestSuite() { linker_ = load_probe("misc_probe"); }

  template <typename F>
  static F fn(const char* name) {
    return probe<F>(linker_, name);
  }

  static std::uintptr_t address(const char* name) {
    return reinterpret_cast<std::uintptr_t>(fn<void* (*)()>(name)());
  }

  static loader::Linker* linker_;
};

loader::Linker* DarwinMisc::linker_ = nullptr;

TEST_F(DarwinMisc, OsLogIsASink) {
  void* fallback = fn<void* (*)()>("_probe_default_log")();
  ASSERT_NE(fallback, nullptr);
  const auto create = fn<void* (*)(const char*, const char*)>("_probe_log_create");
  void* log = create("com.roblox.test", "chromium_logging");
  ASSERT_NE(log, nullptr);
  EXPECT_EQ(create("com.roblox.test", "chromium_logging"), log) << "interned";
  EXPECT_NE(create("com.roblox.test", "other"), log);

  const auto enabled = fn<int (*)(void*, int)>("_probe_log_enabled");
  EXPECT_TRUE(enabled(log, 0x00)) << "default";
  EXPECT_FALSE(enabled(log, 0x01)) << "info";
  EXPECT_FALSE(enabled(log, 0x02)) << "debug";
  EXPECT_TRUE(enabled(log, 0x10)) << "error";
  EXPECT_TRUE(enabled(fallback, 0x11)) << "fault";
  EXPECT_FALSE(enabled(nullptr, 0x10)) << "OS_LOG_DISABLED";

  const auto emit = fn<void (*)(void*, int, const char*)>("_probe_log");
  emit(log, 0x10, "an error");
  emit(fallback, 0x00, "a message");
  EXPECT_EQ(create("com.roblox.test", "chromium_logging"), log) << "os_release leaves it usable";
}

TEST_F(DarwinMisc, BacktraceWalksMachOFrames) {
  void* frames[16] = {};
  const int count = fn<int (*)(void**, int)>("_probe_backtrace")(frames, 16);
  ASSERT_GE(count, 3);
  const std::uintptr_t inner = address("_probe_backtrace_inner_address");
  const std::uintptr_t outer = address("_probe_backtrace_address");
  const auto pc = [&](int i) { return reinterpret_cast<std::uintptr_t>(frames[i]); };
  EXPECT_GT(pc(0), inner);
  EXPECT_LT(pc(0), inner + 64) << "first frame is backtrace's caller";
  EXPECT_GT(pc(1), outer);
  EXPECT_LT(pc(1), outer + 64);

  void* two[2] = {};
  EXPECT_EQ(fn<int (*)(void**, int)>("_probe_backtrace")(two, 2), 2) << "stops at the buffer size";
  EXPECT_EQ(two[0], frames[0]);
  EXPECT_EQ(fn<int (*)(void**, int)>("_probe_backtrace")(two, 0), 0);
}

TEST_F(DarwinMisc, BacktraceSymbolsFormatsDarwinLines) {
  void* addresses[2] = {reinterpret_cast<char*>(&::getpid) + 4,
                        reinterpret_cast<void*>(address("_probe_backtrace_inner_address") + 8)};
  char** lines = fn<char** (*)(void* const*, int)>("_probe_backtrace_symbols")(addresses, 2);
  ASSERT_NE(lines, nullptr);
  const std::string host = lines[0];
  const std::string macho = lines[1];
  fn<void (*)(void*)>("_probe_free")(lines);

  char hex[32];
  std::snprintf(hex, sizeof hex, " 0x%016lx ", reinterpret_cast<unsigned long>(addresses[0]));
  EXPECT_EQ(host.rfind("0   libc.so", 0), 0u) << host;
  EXPECT_NE(host.find(hex), std::string::npos) << host;
  EXPECT_NE(host.find("getpid + 4"), std::string::npos) << host;

  std::snprintf(hex, sizeof hex, "0x%016lx", reinterpret_cast<unsigned long>(addresses[1]));
  EXPECT_EQ(macho.rfind("1   misc_probe ", 0), 0u) << macho;
  EXPECT_EQ(macho.find(hex), 40u) << "the image column is 35 wide: " << macho;
  EXPECT_NE(macho.find(" probe_backtrace_inner + 8"), std::string::npos) << "named from its exports: " << macho;
}

TEST_F(DarwinMisc, SscanfLAndSmallEntries) {
  unsigned a = 0, b = 0, c = 0;
  EXPECT_EQ(fn<int (*)(const char*, unsigned*, unsigned*, unsigned*)>("_probe_sscanf")("23.6.0", &a, &b, &c), 3);
  EXPECT_EQ(a, 23u);
  EXPECT_EQ(b, 6u);
  EXPECT_EQ(c, 0u);
  EXPECT_EQ(fn<int (*)(const char*, unsigned*, unsigned*, unsigned*)>("_probe_sscanf")("23", &a, &b, &c), 1);
  double value = 0;
  EXPECT_EQ(fn<int (*)(const char*, double*)>("_probe_sscanf_double")("2.5", &value), 1);
  EXPECT_DOUBLE_EQ(value, 2.5) << "a null locale is the C locale";

  char code[16] = {};
  fn<void (*)(void*, std::size_t)>("_probe_icache")(code, sizeof code);

  const auto* res = static_cast<const unsigned char*>(fn<void* (*)()>("_probe_res")());
  ASSERT_NE(res, nullptr);
  std::int32_t nscount = -1;
  std::memcpy(&nscount, res + 0x10, sizeof nscount);
  EXPECT_EQ(nscount, 0) << "no name servers until libresolv fills it";
}

TEST_F(DarwinMisc, TlvAtexitRunsAtThreadExitWithStorageAlive) {
  fn<void (*)()>("_probe_tlv_reset")();
  std::thread([] {
    attach_thread();
    fn<void (*)(int)>("_probe_tlv_setup")(42);
    EXPECT_EQ(fn<int (*)()>("_probe_tlv_count")(), 0) << "nothing runs before exit";
  }).join();
  ASSERT_EQ(fn<int (*)()>("_probe_tlv_count")(), 4);
  const auto record = fn<int (*)(int)>("_probe_tlv_record");
  // Last registered first; the one added during exit runs too; each still
  // reads the thread's own thread-local value.
  EXPECT_EQ(record(0), 342);
  EXPECT_EQ(record(1), 242);
  EXPECT_EQ(record(2), 942);
  EXPECT_EQ(record(3), 142);
}

TEST_F(DarwinMisc, UnwinderEntriesAreTheHosts) {
  EXPECT_EQ(address("_probe_unwind_resume"), reinterpret_cast<std::uintptr_t>(&::_Unwind_Resume));

  // A CIE and one FDE covering `code`, absolute pointers, then the terminator.
  alignas(8) static unsigned char code[64];
  alignas(8) std::array<unsigned char, 56> eh_frame{};
  const unsigned char cie[] = {20, 0, 0, 0, 0, 0, 0, 0, 1, 'z', 'R', 0, 1, 0x78, 16, 1, 0x00, 0x0c, 7, 8, 0x90, 1, 0, 0};
  std::memcpy(eh_frame.data(), cie, sizeof cie);
  unsigned char* fde = eh_frame.data() + sizeof cie;
  const std::uint32_t fde_length = 24, cie_pointer = sizeof cie + 4;
  const std::uint64_t begin = reinterpret_cast<std::uintptr_t>(code), range = sizeof code;
  std::memcpy(fde, &fde_length, 4);
  std::memcpy(fde + 4, &cie_pointer, 4);
  std::memcpy(fde + 8, &begin, 8);
  std::memcpy(fde + 16, &range, 8);

  dwarf_eh_bases bases{};
  ASSERT_EQ(_Unwind_Find_FDE(code + 10, &bases), nullptr);
  fn<void (*)(void*)>("_probe_register_frame")(eh_frame.data());
  EXPECT_EQ(_Unwind_Find_FDE(code + 10, &bases), fde);
  EXPECT_EQ(bases.func, code);
  fn<void (*)(void*)>("_probe_deregister_frame")(eh_frame.data());
  EXPECT_EQ(_Unwind_Find_FDE(code + 10, &bases), nullptr);
}

}  // namespace
}  // namespace nightcap::darwin

#endif
