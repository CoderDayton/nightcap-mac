// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPSCALE_KIND_H_
#define NIGHTCAP_UPSCALE_KIND_H_

namespace nightcap::upscale {

// kTaa only anti-aliases: the scene must be drawn at the display's size.
enum class UpscalerKind { kSgsr2, kFsr3, kTaa };

inline const char* UpscalerName(UpscalerKind kind) {
    switch (kind) {
    case UpscalerKind::kFsr3: return "FSR 3.1";
    case UpscalerKind::kTaa: return "TAA";
    case UpscalerKind::kSgsr2: break;
    }
    return "SGSR 2";
}

}  // namespace nightcap::upscale

#endif
