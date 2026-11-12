// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_PROCESS_DIAGNOSTICS_H_
#define NIGHTCAP_RUNTIME_PROCESS_DIAGNOSTICS_H_

namespace nightcap::runtime {

enum class ProcessDiagnosticStage { kStartup, kNativeRuntime, kShutdown };

// Installs a diagnostic handler only if SIGXCPU still has its default action.
// The handler logs to stderr and re-delivers SIGXCPU with the default action.
void InstallCpuLimitDiagnostics();
void LogProcessDiagnostics(ProcessDiagnosticStage stage);

}  // namespace nightcap::runtime

#endif  // NIGHTCAP_RUNTIME_PROCESS_DIAGNOSTICS_H_
