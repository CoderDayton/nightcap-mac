// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <signal.h>
#include <sys/socket.h>

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/loader/host_library.h"
#include "nightcap/loader/linker.h"

namespace nightcap::darwin {

inline constexpr std::string_view kLibSystemInstallName = "/usr/lib/libSystem.B.dylib";

// Nightcap's libSystem: what Mach-O code imports from it, with Darwin's ABI.
// Where Darwin and glibc differ (errno numbers, struct layouts, flag values)
// the functions translate; elsewhere they are the host's own.
loader::HostLibrary make_libsystem();

// Gives the calling host thread Darwin's per-thread state: GS points at a
// TSD block whose slot 0 is pthread_self(). Call it on every thread before
// it runs Mach-O code; threads from Darwin pthread_create attach themselves.
void attach_thread();

// Tells libSystem which images are loaded, main executable first, for
// _NSGetExecutablePath, _dyld_image_count and the process's own sysctl
// entries. Call it with Linker::images() after load_executable, before
// Mach-O code runs.
void set_loaded_images(std::span<const loader::ImageInfo> images);

// What _NSGetArgc and _NSGetArgv return. `arguments` must outlive Mach-O code.
void set_program_arguments(int count, char** arguments);

// Lets dlopen, dlsym and dladdr search what the linker loaded, and dlopen load
// more. The Linker must outlive Mach-O code; pass nullptr to detach.
void set_linker(loader::Linker* linker);

// Reads of files under `guest_dir` come from the same place under `host_dir`
// where it has the file: how the asset overlay sits over the client's own.
// Writes, listings and other paths are left alone. Set before Mach-O code runs.
void overlay_directory(const std::filesystem::path& guest_dir, const std::filesystem::path& host_dir);
// Reads of `guest_file` come from `host_file`, whether the first exists or not.
void overlay_file(const std::filesystem::path& guest_file, const std::filesystem::path& host_file);

// Studio tells AI tools to run the StudioMCP beside it, which Linux can't. It names `launcher` instead, a file also
// called StudioMCP. Set before Mach-O code runs.
void set_helper_launcher(const std::filesystem::path& launcher);
bool overlay_replaces(const std::filesystem::path& guest_file);

// The folder Mach-O code gets as TMPDIR, which macOS always sets, and from NSTemporaryDirectory(). Without one, TMPDIR
// is the host's. Set before Mach-O code runs.
void set_temporary_directory(const std::filesystem::path& directory);
const std::string& temporary_directory();

// The HOME Mach-O code gets in place of the host's, so Studio's Library and Documents are its own. Set before Mach-O
// code runs.
void set_home_directory(const std::filesystem::path& home);
// It, or else the host's HOME; null when neither is set.
const char* home_directory();

// While set, IPv4 and IPv6 sockets, loopback included, can't connect, bind or send (EPERM), names resolve
// only as literal addresses, and URL loads fail as offline, as in a macOS sandbox without network. Local
// sockets still work.
void set_network_denied(bool denied);
bool network_denied();

// The port of the user's own proxy on 127.0.0.1, 0 for none. The program listening there may read this process's
// memory once Mach-O code connects to it, as if it had started the process.
void set_local_proxy(std::uint16_t port);

void chain_host_handler(int host_signal);

// For a host signal handler. A kernel-signalled fault goes to the Mach exception ports first: true when
// a handler took it and the thread resumes from context. raise_mach_crash tells the EXC_CRASH handler
// the process is about to die of host_signal.
bool raise_mach_exception(int host_signal, siginfo_t* info, void* context);
void raise_mach_crash(int host_signal, siginfo_t* info, void* context);

using ExitObserver = void (*)(int status);
void set_exit_observer(ExitObserver observer);

void set_spawn_runner(std::vector<std::string> command);
// Hands `descriptor` to each program named `program` that is started, with its number in `variable`.
void set_spawn_descriptor(std::string program, std::string variable, int descriptor);
// Joins this process to the session's Mach messaging: the top process hosts it, a child links to it.
void set_mach_session(const std::filesystem::path& instance_dir, bool child);
// Hosts it in this process from now, for one that runs no client. False if it cannot listen. `restored` takes over
// from a host that died: children tell it what they hold before it answers anyone.
bool host_mach_session(const std::filesystem::path& instance_dir, bool restored);
// Whether that host still gets through what it's sent. Asked at intervals; false once it has missed several.
bool mach_session_serving();
// Whether a child would find a host. True when that can't be told.
bool mach_session_answers();
// Lets a child outlive its session's host: called with no lock held, it starts another, or returns false to give up.
using MachSessionRestorer = bool (*)();
void set_mach_session_restorer(MachSessionRestorer restorer);

struct SpawnRequest {
    std::string program;
    std::vector<std::string> arguments;
    std::vector<std::string> environment;
    std::string directory;
    bool search_path = false;
    int input_fd = -1, output_fd = -1, error_fd = -1;
};

// Starts a host process, wrapping Mach-O programs in the runner; returns an errno.
int spawn_process(const SpawnRequest& request, pid_t* pid);

}
