// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CGColorSpace, CGColor and CGPattern.

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

#include "graphics/cg.h"
#include "registry.h"

namespace nightcap::darwin::cg {
namespace {

fnd::Class g_space_class, g_color_class, g_pattern_class;

struct SpaceState {
    Model model = kRgb;
    Id base = nullptr;
    ~SpaceState() {
        if (base != nullptr) objc::release(base);
    }
};
struct ColorState {
    Id space = nullptr;
    std::vector<double> components;
    ~ColorState() {
        if (space != nullptr) objc::release(space);
    }
};
struct PatternState {
    PatternCell cell;
    void (*release_info)(void*) = nullptr;
    ~PatternState() {
        if (release_info != nullptr) release_info(cell.info);
    }
};

void ensure_classes() {
    static std::once_flag once;
    std::call_once(once, [] {
        g_space_class = fnd::Builder("CGColorSpace", &objc::g_nsobject_class)
                            .ivar("_impl")
                            .method("dealloc", dealloc_state<SpaceState>)
                            .method("_cfTypeID", type_id<kSpaceTypeId>)
                            .finish();
        g_color_class = fnd::Builder("CGColor", &objc::g_nsobject_class)
                            .ivar("_impl")
                            .method("dealloc", dealloc_state<ColorState>)
                            .method("_cfTypeID", type_id<kColorTypeId>)
                            .finish();
        g_pattern_class = fnd::Builder("CGPattern", &objc::g_nsobject_class)
                              .ivar("_impl")
                              .method("dealloc", dealloc_state<PatternState>)
                              .method("_cfTypeID", type_id<kPatternTypeId>)
                              .finish();
    });
}

SpaceState* space_of(Id space) { return fnd::is_kind(space, g_space_class) ? fnd::state<SpaceState>(space) : nullptr; }
ColorState* color_of(Id color) { return fnd::is_kind(color, g_color_class) ? fnd::state<ColorState>(color) : nullptr; }

Id new_space(Model model, Id base) {
    ensure_classes();
    Id self = fnd::make_instance(g_space_class);
    fnd::state_slot(self) = new SpaceState{model, base != nullptr ? objc::retain(base) : nullptr};
    return self;
}

Id shared_space(Model model) {
    static Id rgb = new_space(kRgb, nullptr), gray = new_space(kMonochrome, nullptr), cmyk = new_space(kCmyk, nullptr);
    return model == kMonochrome ? gray : model == kCmyk ? cmyk : rgb;
}

Id new_color(Id space, const double* components) {
    const SpaceState* state = space_of(space);
    if (state == nullptr || state->model == kPattern) return nullptr;
    const std::size_t count = model_components(state->model) + 1;
    Id self = fnd::make_instance(g_color_class);
    fnd::state_slot(self) = new ColorState{objc::retain(space), {components, components + count}};
    return self;
}

Id space_create_with_name(Id name) {
    if (name == nullptr) return nullptr;
    const std::string text = fnd::utf8_of(name);
    const Model model = text.find("Gray") != std::string::npos   ? kMonochrome
                        : text.find("CMYK") != std::string::npos ? kCmyk
                                                                 : kRgb;
    return objc::retain(shared_space(model));
}
Id space_create_pattern(Id base) { return new_space(kPattern, base); }
void release_object(Id object) {
    if (object != nullptr) objc::release(object);
}
std::int32_t space_get_model(Id space) { return space_model(space); }
Id space_copy_property_list(Id) { return nullptr; }

Id color_create(Id space, const double* components) {
    return components != nullptr ? new_color(space, components) : nullptr;
}
Id color_create_generic_rgb(double r, double g, double b, double a) {
    const double components[4] = {r, g, b, a};
    return new_color(shared_space(kRgb), components);
}
Id color_get_space(Id color) {
    const ColorState* state = color_of(color);
    return state != nullptr ? state->space : nullptr;
}
const double* color_get_components(Id color) {
    const ColorState* state = color_of(color);
    return state != nullptr ? state->components.data() : nullptr;
}
Id color_get_constant(Id name) {
    if (name == nullptr) return nullptr;
    static const double black[2] = {0, 1}, white[2] = {1, 1}, clear[2] = {0, 0};
    static Id black_color = new_color(shared_space(kMonochrome), black);
    static Id white_color = new_color(shared_space(kMonochrome), white);
    static Id clear_color = new_color(shared_space(kMonochrome), clear);
    const std::string text = fnd::utf8_of(name);
    if (text == "kCGColorWhite") return white_color;
    if (text == "kCGColorClear") return clear_color;
    return text == "kCGColorBlack" ? black_color : nullptr;
}
unsigned long color_type() { return kColorTypeId; }

struct PatternCallbacks {
    std::uint32_t version;
    void (*draw)(void* info, Id context);
    void (*release_info)(void* info);
};
Id pattern_create(void* info, Rect bounds, Affine matrix, double x_step, double y_step, std::int32_t, bool colored,
                  const PatternCallbacks* callbacks) {
    if (callbacks == nullptr || callbacks->draw == nullptr) return nullptr;
    ensure_classes();
    Id self = fnd::make_instance(g_pattern_class);
    fnd::state_slot(self) =
        new PatternState{{info, bounds, matrix, x_step, y_step, colored, callbacks->draw}, callbacks->release_info};
    return self;
}

}  // namespace

Model space_model(Id space) {
    const SpaceState* state = space_of(space);
    return state != nullptr ? state->model : kUnknown;
}

Model space_base_model(Id space) {
    const SpaceState* state = space_of(space);
    return state != nullptr && state->base != nullptr ? space_model(state->base) : kUnknown;
}

std::size_t model_components(Model model) {
    switch (model) {
    case kMonochrome: return 1;
    case kCmyk: return 4;
    case kPattern:
    case kUnknown: return 0;
    default: return 3;
    }
}

Id device_rgb_space() { return shared_space(kRgb); }
Id device_gray_space() { return shared_space(kMonochrome); }

Rgba to_rgba(Model model, const double* c) {
    const auto unit = [](double v) { return std::clamp(v, 0.0, 1.0); };
    switch (model) {
    case kMonochrome: return {unit(c[0]), unit(c[0]), unit(c[0]), unit(c[1])};
    case kCmyk: {
        const double k = 1 - unit(c[3]);
        return {(1 - unit(c[0])) * k, (1 - unit(c[1])) * k, (1 - unit(c[2])) * k, unit(c[4])};
    }
    case kRgb: return {unit(c[0]), unit(c[1]), unit(c[2]), unit(c[3])};
    default: return {0, 0, 0, 1};
    }
}

bool color_rgba(Id color, Rgba& out) {
    const ColorState* state = color_of(color);
    if (state == nullptr) return false;
    out = to_rgba(space_model(state->space), state->components.data());
    return true;
}

const PatternCell* pattern_cell(Id pattern) {
    return fnd::is_kind(pattern, g_pattern_class) ? &fnd::state<PatternState>(pattern)->cell : nullptr;
}

void define_colors(loader::HostLibrary& library) {
    ensure_classes();
    define(library, "_CGColorSpaceCreateWithName", &space_create_with_name);
    define(library, "_CGColorSpaceCreatePattern", &space_create_pattern);
    define(library, "_CGColorSpaceRelease", &release_object);
    define(library, "_CGColorSpaceGetModel", &space_get_model);
    define(library, "_CGColorSpaceCopyPropertyList", &space_copy_property_list);
    define(library, "_CGColorCreate", &color_create);
    define(library, "_CGColorCreateGenericRGB", &color_create_generic_rgb);
    define(library, "_CGColorGetColorSpace", &color_get_space);
    define(library, "_CGColorGetComponents", &color_get_components);
    define(library, "_CGColorGetConstantColor", &color_get_constant);
    define(library, "_CGColorGetTypeID", &color_type);
    define(library, "_CGPatternCreate", &pattern_create);
    define(library, "_CGPatternRelease", &release_object);
    define(library, "_CGShadingRelease", &release_object);
}

Id new_rgb_color(double r, double g, double b, double a) { return color_create_generic_rgb(r, g, b, a); }

}  // namespace nightcap::darwin::cg
