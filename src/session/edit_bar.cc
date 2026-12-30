// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/edit_bar.h"

#include <memory>
#include <optional>
#include <utility>

#include "hud_raster.h"

namespace nightcap::session {

overlay::EditBarPainter MakeEditBarPainter(const std::filesystem::path& font_folder) {
    return [raster = std::make_shared<hud::Raster>(font_folder),
            id = std::uint64_t{0}](const overlay::EditBarLook& look) mutable {
        overlay::EditBar bar;
        std::optional<hud::EditBarImage> drawn = raster->EditBar(look);
        if (!drawn) return bar;
        auto bitmap = std::make_shared<graphics::OverlayBitmap>();
        bitmap->id = ++id;
        bitmap->width = drawn->image.width;
        bitmap->height = drawn->image.height;
        bitmap->rgba = std::move(drawn->image.rgba);
        bar.bitmap = std::move(bitmap);
        bar.reset = drawn->reset;
        bar.done = drawn->done;
        return bar;
    };
}

}
