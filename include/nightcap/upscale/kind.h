// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPSCALE_KIND_H_
#define NIGHTCAP_UPSCALE_KIND_H_

namespace nightcap::upscale {

enum class UpscalerKind { kSgsr2, kFsr3 };

inline const char* UpscalerName(UpscalerKind kind) { return kind == UpscalerKind::kFsr3 ? "FSR 3.1" : "SGSR 2"; }

}  // namespace nightcap::upscale

#endif
