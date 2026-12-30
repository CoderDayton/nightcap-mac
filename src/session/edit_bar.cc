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
        const auto bitmap = [&](hud::Image image) {
            auto made = std::make_shared<graphics::OverlayBitmap>();
            made->id = ++id;
            made->width = image.width;
            made->height = image.height;
            made->rgba = std::move(image.rgba);
            return made;
        };
        if (std::optional<hud::Image> close = raster->CloseButton(look)) bar.close = bitmap(std::move(*close));
        std::optional<hud::EditBarImage> drawn = raster->EditBar(look);
        if (!drawn) return bar;
        bar.bitmap = bitmap(std::move(drawn->image));
        bar.reset = drawn->reset;
        bar.done = drawn->done;
        return bar;
    };
}

}
