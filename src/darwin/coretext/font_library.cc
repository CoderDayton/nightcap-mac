// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "coretext/font_library.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <utility>

#ifdef NIGHTCAP_HAVE_FONTS
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_ADVANCES_H
#include FT_OUTLINE_H
#include FT_TRUETYPE_TABLES_H
#endif

namespace nightcap::darwin::text {

double weight_from_class(int weight_class) {
    const double at = std::clamp(weight_class, 100, 900) / 100.0 - 1.0;
    const auto low = static_cast<std::size_t>(at);
    if (low >= 8) return kWeightSteps[8];
    return kWeightSteps[low] + (kWeightSteps[low + 1] - kWeightSteps[low]) * (at - static_cast<double>(low));
}

#ifdef NIGHTCAP_HAVE_FONTS

namespace {

// Recursive: a face can be dropped while the lock is held to open another.
std::recursive_mutex& freetype_mutex() {
    static std::recursive_mutex mutex;
    return mutex;
}

// Needs freetype_mutex.
FT_Library freetype() {
    static FT_Library library = [] {
        FT_Library made = nullptr;
        return FT_Init_FreeType(&made) == 0 ? made : nullptr;
    }();
    return library;
}

bool same_name(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

std::string pattern_string(FcPattern* pattern, const char* object, int n = 0) {
    FcChar8* value = nullptr;
    return FcPatternGetString(pattern, object, n, &value) == FcResultMatch ? reinterpret_cast<char*>(value) : "";
}

// The family name fontconfig lists in English, else its first.
std::string english_family(FcPattern* pattern) {
    for (int n = 0;; ++n) {
        FcChar8* lang = nullptr;
        if (FcPatternGetString(pattern, FC_FAMILYLANG, n, &lang) != FcResultMatch) break;
        if (std::string_view(reinterpret_cast<char*>(lang)) == "en") return pattern_string(pattern, FC_FAMILY, n);
    }
    return pattern_string(pattern, FC_FAMILY);
}

std::string bcp47(std::string code) {
    if (code == "zh-cn" || code == "zh-sg") return "zh-Hans";
    if (code == "zh-tw" || code == "zh-hk" || code == "zh-mo") return "zh-Hant";
    return code;
}

FaceInfo info_from_pattern(FcPattern* pattern) {
    FaceInfo info;
    info.family = english_family(pattern);
    info.style = pattern_string(pattern, FC_STYLE);
    info.postscript_name = pattern_string(pattern, FC_POSTSCRIPT_NAME);
    info.full_name = pattern_string(pattern, FC_FULLNAME);
    if (info.full_name.empty()) info.full_name = info.family + " " + info.style;
    info.path = pattern_string(pattern, FC_FILE);
    FcPatternGetInteger(pattern, FC_INDEX, 0, &info.index);
    double weight = FC_WEIGHT_REGULAR;
    FcPatternGetDouble(pattern, FC_WEIGHT, 0, &weight);
    const int weight_class = FcWeightToOpenType(static_cast<int>(weight));
    info.weight = weight_from_class(weight_class);
    info.bold = weight_class >= 600;
    double width = FC_WIDTH_NORMAL;
    FcPatternGetDouble(pattern, FC_WIDTH, 0, &width);
    info.width = std::clamp((width - FC_WIDTH_NORMAL) / 100.0, -1.0, 1.0);
    int slant = FC_SLANT_ROMAN;
    FcPatternGetInteger(pattern, FC_SLANT, 0, &slant);
    info.italic = slant != FC_SLANT_ROMAN;
    info.slant = info.italic ? 0.07 : 0.0;
    int spacing = FC_PROPORTIONAL;
    info.monospace = FcPatternGetInteger(pattern, FC_SPACING, 0, &spacing) == FcResultMatch && spacing == FC_MONO;
    FcBool color = FcFalse;
    info.color = FcPatternGetBool(pattern, FC_COLOR, 0, &color) == FcResultMatch && color;
    FcLangSet* langs = nullptr;
    if (FcPatternGetLangSet(pattern, FC_LANG, 0, &langs) == FcResultMatch) {
        FcStrSet* set = FcLangSetGetLangs(langs);
        FcStrList* list = FcStrListCreate(set);
        while (FcChar8* code = FcStrListNext(list)) info.languages.push_back(bcp47(reinterpret_cast<char*>(code)));
        FcStrListDone(list);
        FcStrSetDestroy(set);
    }
    return info;
}

bool usable(FcPattern* pattern) {
    FcBool outline = FcFalse;
    return FcPatternGetBool(pattern, FC_OUTLINE, 0, &outline) == FcResultMatch && outline &&
           !pattern_string(pattern, FC_FILE).empty();
}

const std::vector<FaceInfo>& catalogue() {
    static const std::vector<FaceInfo> faces = [] {
        std::vector<FaceInfo> out;
        if (!FcInit()) return out;
        if (const std::string folder = app_fonts_folder(); !folder.empty())
            FcConfigAppFontAddDir(nullptr, reinterpret_cast<const FcChar8*>(folder.c_str()));
        FcPattern* all = FcPatternCreate();
        FcObjectSet* objects =
            FcObjectSetBuild(FC_FAMILY, FC_FAMILYLANG, FC_STYLE, FC_POSTSCRIPT_NAME, FC_FULLNAME, FC_FILE, FC_INDEX,
                             FC_WEIGHT, FC_WIDTH, FC_SLANT, FC_SPACING, FC_COLOR, FC_LANG, FC_OUTLINE, nullptr);
        if (FcFontSet* set = FcFontList(nullptr, all, objects)) {
            for (int i = 0; i < set->nfont; ++i) {
                if (usable(set->fonts[i])) out.push_back(info_from_pattern(set->fonts[i]));
            }
            FcFontSetDestroy(set);
        }
        FcObjectSetDestroy(objects);
        FcPatternDestroy(all);
        return out;
    }();
    return faces;
}

FcPattern* request(std::string_view family, bool bold, bool italic) {
    FcPattern* pattern = FcPatternCreate();
    FcPatternAddString(pattern, FC_FAMILY, reinterpret_cast<const FcChar8*>(std::string(family).c_str()));
    FcPatternAddInteger(pattern, FC_WEIGHT, bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
    FcPatternAddInteger(pattern, FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
    FcPatternAddBool(pattern, FC_SCALABLE, FcTrue);
    FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
    FcDefaultSubstitute(pattern);
    return pattern;
}

FaceInfo info_from_face(FT_Face face, const std::string& path, int index) {
    FaceInfo info;
    info.family = face->family_name != nullptr ? face->family_name : "";
    info.style = face->style_name != nullptr ? face->style_name : "";
    const char* postscript = FT_Get_Postscript_Name(face);
    info.postscript_name = postscript != nullptr ? postscript : "";
    info.full_name = info.style.empty() ? info.family : info.family + " " + info.style;
    info.path = path;
    info.index = index;
    int weight_class = (face->style_flags & FT_STYLE_FLAG_BOLD) != 0 ? 700 : 400;
    if (auto* os2 = static_cast<TT_OS2*>(FT_Get_Sfnt_Table(face, FT_SFNT_OS2));
        os2 != nullptr && os2->version != 0xffff)
        weight_class = os2->usWeightClass;
    info.weight = weight_from_class(weight_class);
    info.bold = weight_class >= 600;
    info.italic = (face->style_flags & FT_STYLE_FLAG_ITALIC) != 0;
    info.slant = info.italic ? 0.07 : 0.0;
    info.monospace = FT_IS_FIXED_WIDTH(face);
    info.color = FT_HAS_COLOR(face);
    return info;
}

FaceMetrics read_metrics(FT_Face face) {
    FaceMetrics m;
    m.units_per_em = face->units_per_EM != 0 ? face->units_per_EM : 1000;
    m.ascent = face->ascender;
    m.descent = -face->descender;
    m.line_gap = std::max(0, face->height - face->ascender + face->descender);
    if (auto* hhea = static_cast<TT_HoriHeader*>(FT_Get_Sfnt_Table(face, FT_SFNT_HHEA))) {
        m.ascent = hhea->Ascender;
        m.descent = -hhea->Descender;
        m.line_gap = hhea->Line_Gap;
    }
    if (auto* os2 = static_cast<TT_OS2*>(FT_Get_Sfnt_Table(face, FT_SFNT_OS2));
        os2 != nullptr && os2->version != 0xffff) {
        if (os2->version >= 2) {
            m.cap_height = os2->sCapHeight;
            m.x_height = os2->sxHeight;
        }
    }
    m.underline_position = face->underline_position;
    m.underline_thickness = face->underline_thickness;
    if (auto* post = static_cast<TT_Postscript*>(FT_Get_Sfnt_Table(face, FT_SFNT_POST))) {
        m.italic_angle = static_cast<double>(post->italicAngle) / 65536.0;
        m.underline_position = post->underlinePosition;
        m.underline_thickness = post->underlineThickness;
    }
    m.x_min = static_cast<std::int32_t>(face->bbox.xMin);
    m.y_min = static_cast<std::int32_t>(face->bbox.yMin);
    m.x_max = static_cast<std::int32_t>(face->bbox.xMax);
    m.y_max = static_cast<std::int32_t>(face->bbox.yMax);
    m.glyph_count = static_cast<std::uint32_t>(face->num_glyphs);
    return m;
}

}  // namespace

struct Face::Native {
    FT_Face face = nullptr;
    std::shared_ptr<const std::vector<std::uint8_t>> bytes;
    FaceMetrics metrics;
    ~Native() {
        std::lock_guard lock(freetype_mutex());
        if (face != nullptr) FT_Done_Face(face);
    }
};

Face::Face(FaceInfo info, std::unique_ptr<Native> native)
    : info_(std::move(info)), metrics_(native->metrics), native_(std::move(native)) {}
Face::~Face() = default;

std::uint32_t Face::glyph_for(char32_t code) const {
    std::lock_guard lock(freetype_mutex());
    return FT_Get_Char_Index(native_->face, code);
}

std::int32_t Face::advance(std::uint32_t glyph) const {
    std::lock_guard lock(freetype_mutex());
    FT_Fixed advance = 0;
    if (FT_Get_Advance(native_->face, glyph, FT_LOAD_NO_SCALE, &advance) != 0) return 0;
    return static_cast<std::int32_t>(advance);
}

GlyphBox Face::bounds(std::uint32_t glyph) const {
    std::lock_guard lock(freetype_mutex());
    FT_Face face = native_->face;
    if (FT_Load_Glyph(face, glyph, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING) != 0) return {};
    if (face->glyph->format != FT_GLYPH_FORMAT_OUTLINE || face->glyph->outline.n_points == 0) return {};
    FT_BBox box{};
    FT_Outline_Get_CBox(&face->glyph->outline, &box);
    return {
        static_cast<double>(box.xMin), static_cast<double>(box.yMin), static_cast<double>(box.xMax - box.xMin),
        static_cast<double>(box.yMax - box.yMin)};
}

std::vector<OutlineSegment> Face::outline(std::uint32_t glyph) const {
    std::lock_guard lock(freetype_mutex());
    FT_Face face = native_->face;
    std::vector<OutlineSegment> out;
    if (FT_Load_Glyph(face, glyph, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING) != 0) return out;
    if (face->glyph->format != FT_GLYPH_FORMAT_OUTLINE) return out;
    using Kind = OutlineSegment::Kind;
    static constexpr auto push = [](void* user, Kind kind, std::initializer_list<const FT_Vector*> points) {
        auto& segments = *static_cast<std::vector<OutlineSegment>*>(user);
        if (kind == OutlineSegment::kMove && !segments.empty()) segments.push_back({OutlineSegment::kClose, {}, {}});
        OutlineSegment segment{kind, {}, {}};
        int i = 0;
        for (const FT_Vector* p : points) {
            segment.x[i] = static_cast<double>(p->x), segment.y[i] = static_cast<double>(p->y);
            ++i;
        }
        segments.push_back(segment);
        return 0;
    };
    static const FT_Outline_Funcs funcs = {
        [](const FT_Vector* to, void* user) { return push(user, OutlineSegment::kMove, {to}); },
        [](const FT_Vector* to, void* user) { return push(user, OutlineSegment::kLine, {to}); },
        [](const FT_Vector* control, const FT_Vector* to, void* user) {
            return push(user, OutlineSegment::kQuad, {control, to});
        },
        [](const FT_Vector* c1, const FT_Vector* c2, const FT_Vector* to, void* user) {
            return push(user, OutlineSegment::kCubic, {c1, c2, to});
        },
        0,
        0};
    if (FT_Outline_Decompose(&face->glyph->outline, &funcs, &out) != 0) out.clear();
    if (!out.empty()) out.push_back({OutlineSegment::kClose, {}, {}});
    return out;
}

std::optional<std::vector<std::uint8_t>> Face::table(std::uint32_t tag) const {
    std::lock_guard lock(freetype_mutex());
    FT_ULong length = 0;
    if (FT_Load_Sfnt_Table(native_->face, tag, 0, nullptr, &length) != 0 || length == 0) return std::nullopt;
    std::vector<std::uint8_t> bytes(length);
    if (FT_Load_Sfnt_Table(native_->face, tag, 0, bytes.data(), &length) != 0) return std::nullopt;
    return bytes;
}

const std::vector<std::string>& families() {
    static const std::vector<std::string> names = [] {
        std::set<std::string> unique;
        for (const FaceInfo& face : catalogue()) unique.insert(face.family);
        return std::vector<std::string>(unique.begin(), unique.end());
    }();
    return names;
}

std::vector<FaceInfo> faces_of(std::string_view family) {
    std::vector<FaceInfo> out;
    for (const FaceInfo& face : catalogue()) {
        if (same_name(face.family, family)) out.push_back(face);
    }
    return out;
}

std::optional<FaceInfo> face_named(std::string_view name) {
    for (const FaceInfo& face : catalogue()) {
        if (face.postscript_name == name || same_name(face.full_name, name)) return face;
    }
    return std::nullopt;
}

std::optional<FaceInfo> best_match(std::string_view family, bool bold, bool italic) {
    if (catalogue().empty()) return std::nullopt;
    FcPattern* pattern = request(family, bold, italic);
    FcResult result = FcResultNoMatch;
    FcPattern* match = FcFontMatch(nullptr, pattern, &result);
    FcPatternDestroy(pattern);
    if (match == nullptr) return std::nullopt;
    std::optional<FaceInfo> info;
    if (usable(match)) info = info_from_pattern(match);
    FcPatternDestroy(match);
    return info;
}

std::vector<FaceInfo> fallbacks(std::string_view family) {
    std::vector<FaceInfo> out;
    if (catalogue().empty()) return out;
    FcPattern* pattern = request(family, false, false);
    FcResult result = FcResultNoMatch;
    FcFontSet* sorted = FcFontSort(nullptr, pattern, FcTrue, nullptr, &result);
    if (sorted == nullptr) {
        FcPatternDestroy(pattern);
        return out;
    }
    std::set<std::string> seen{std::string(family)};
    constexpr std::size_t kMost = 24;
    for (int i = 0; i < sorted->nfont && out.size() < kMost; ++i) {
        FcPattern* rendered = FcFontRenderPrepare(nullptr, pattern, sorted->fonts[i]);
        if (rendered == nullptr) continue;
        if (usable(rendered)) {
            FaceInfo info = info_from_pattern(rendered);
            if (!same_name(info.family, family) && seen.insert(info.family).second) out.push_back(std::move(info));
        }
        FcPatternDestroy(rendered);
    }
    FcFontSetDestroy(sorted);
    FcPatternDestroy(pattern);
    return out;
}

FaceRef open_face(const FaceInfo& info) {
    if (info.path.empty()) return nullptr;
    static std::mutex cache_mutex;
    static std::map<std::pair<std::string, int>, std::weak_ptr<Face>> cache;
    std::lock_guard cache_lock(cache_mutex);
    auto& slot = cache[{info.path, info.index}];
    if (FaceRef alive = slot.lock()) return alive;
    auto native = std::make_unique<Face::Native>();
    {
        std::lock_guard lock(freetype_mutex());
        if (freetype() == nullptr || FT_New_Face(freetype(), info.path.c_str(), info.index, &native->face) != 0)
            return nullptr;
        FT_Select_Charmap(native->face, FT_ENCODING_UNICODE);
        native->metrics = read_metrics(native->face);
    }
    FaceRef face = std::make_shared<Face>(info, std::move(native));
    slot = face;
    return face;
}

std::vector<FaceInfo> faces_in_file(const std::string& path) {
    std::vector<FaceInfo> out;
    std::lock_guard lock(freetype_mutex());
    if (freetype() == nullptr) return out;
    FT_Long count = 1;
    for (FT_Long index = 0; index < count; ++index) {
        FT_Face face = nullptr;
        if (FT_New_Face(freetype(), path.c_str(), index, &face) != 0) break;
        count = face->num_faces;
        if (FT_IS_SCALABLE(face)) out.push_back(info_from_face(face, path, static_cast<int>(index)));
        FT_Done_Face(face);
    }
    return out;
}

std::vector<FaceRef> faces_in_data(std::vector<std::uint8_t> bytes) {
    std::vector<FaceRef> out;
    auto shared = std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes));
    std::lock_guard lock(freetype_mutex());
    if (freetype() == nullptr || shared->empty()) return out;
    FT_Long count = 1;
    for (FT_Long index = 0; index < count; ++index) {
        auto native = std::make_unique<Face::Native>();
        native->bytes = shared;
        if (FT_New_Memory_Face(freetype(), shared->data(), static_cast<FT_Long>(shared->size()), index,
                               &native->face) != 0) {
            native->face = nullptr;
            break;
        }
        count = native->face->num_faces;
        if (!FT_IS_SCALABLE(native->face)) continue;
        FT_Select_Charmap(native->face, FT_ENCODING_UNICODE);
        native->metrics = read_metrics(native->face);
        FaceInfo info = info_from_face(native->face, "", static_cast<int>(index));
        out.push_back(std::make_shared<Face>(std::move(info), std::move(native)));
    }
    return out;
}

#else

struct Face::Native {};
Face::Face(FaceInfo info, std::unique_ptr<Native> native) : info_(std::move(info)), native_(std::move(native)) {}
Face::~Face() = default;
std::uint32_t Face::glyph_for(char32_t) const { return 0; }
std::int32_t Face::advance(std::uint32_t) const { return 0; }
GlyphBox Face::bounds(std::uint32_t) const { return {}; }
std::vector<OutlineSegment> Face::outline(std::uint32_t) const { return {}; }
std::optional<std::vector<std::uint8_t>> Face::table(std::uint32_t) const { return std::nullopt; }
const std::vector<std::string>& families() {
    static const std::vector<std::string> none;
    return none;
}
std::vector<FaceInfo> faces_of(std::string_view) { return {}; }
std::optional<FaceInfo> face_named(std::string_view) { return std::nullopt; }
std::optional<FaceInfo> best_match(std::string_view, bool, bool) { return std::nullopt; }
std::vector<FaceInfo> fallbacks(std::string_view) { return {}; }
FaceRef open_face(const FaceInfo&) { return nullptr; }
std::vector<FaceInfo> faces_in_file(const std::string&) { return {}; }
std::vector<FaceRef> faces_in_data(std::vector<std::uint8_t>) { return {}; }

#endif

}  // namespace nightcap::darwin::text
