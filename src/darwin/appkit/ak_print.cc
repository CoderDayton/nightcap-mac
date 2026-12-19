// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ak_print.h"

#include <langinfo.h>
#include <locale.h>

#include <cstdint>
#include <mutex>

#include "ak.h"
#include "registry.h"

// PrintCore with no printers. Sessions, page formats, print settings and papers are real objects that keep what
// the client sets, so Qt's print dialog and page setup work; every printer query answers that there is none, and a
// print job fails to start. PM objects are CF types on macOS, so here they are Objective-C objects and PMRetain and
// PMRelease are retain and release.

namespace nightcap::darwin {
namespace {

using ak::number_prop;
using ak::object_prop;
using ak::set_number_prop;
using ak::set_object_prop;
using fnd::Id;

using OSStatus = std::int32_t;
using Boolean = unsigned char;

constexpr OSStatus kNoErr = 0;
constexpr OSStatus kParamErr = -50;
constexpr OSStatus kPMGeneralError = -30870;
constexpr OSStatus kPMOutOfScope = -30871;
constexpr OSStatus kPMNoDefaultPrinter = -30872;
constexpr OSStatus kPMInvalidPaper = -30897;

constexpr std::uint16_t kPMPortrait = 1;
constexpr std::uint16_t kPMReverseLandscape = 4;
constexpr std::uint16_t kPMDestinationPrinter = 1;
constexpr std::uint16_t kPMDestinationPreview = 4;
constexpr std::uint32_t kPMDuplexNone = 1;
constexpr std::uint32_t kPMDuplexTumble = 3;
constexpr std::uint32_t kPMPrintAllPages = 0xffffffffu;
constexpr double kMargin = 18;  // A quarter inch, as macOS gives a paper without a printer.

struct PMRect {
    double top, left, bottom, right;
};
using PMPaperMargins = PMRect;
struct PMResolution {
    double horizontal, vertical;
};

objc::Class print_class() {
    static objc::Class cls = nullptr;
    static std::once_flag once;
    std::call_once(once, [] {
        cls = fnd::Builder("NCPrintObject", &objc::g_nsobject_class)
                  .ivar("_impl")
                  .method("dealloc", ak::ak_dealloc)
                  .finish();
    });
    return cls;
}

bool is(void* object, PrintKind kind) {
    if (object == nullptr) return false;
    Id id = static_cast<Id>(object);
    return objc::class_of(id) == print_class() && number_prop(id, "kind") == static_cast<double>(kind);
}

Id new_paper(const char* name, double width, double height, const PMPaperMargins& margins) {
    Id paper = fnd::make_instance(print_class());
    set_number_prop(paper, "kind", static_cast<double>(PrintKind::paper));
    set_number_prop(paper, "width", width);
    set_number_prop(paper, "height", height);
    ak::Slot& edges = ak::slot(paper, "margins");
    edges.v[0] = margins.top, edges.v[1] = margins.left, edges.v[2] = margins.bottom, edges.v[3] = margins.right;
    if (name != nullptr) set_object_prop(paper, "name", fnd::constant_string(name));
    return paper;
}

// The desktop locale's paper (LC_PAPER): US Letter where that is the custom, A4 elsewhere.
Id new_default_paper() {
    bool letter = false;
#ifdef __GLIBC__
    if (locale_t paper = ::newlocale(LC_PAPER_MASK, "", nullptr)) {
        const auto millimetres = [&](nl_item item) {
            return static_cast<int>(reinterpret_cast<std::intptr_t>(::nl_langinfo_l(item, paper)));
        };
        letter = millimetres(_NL_PAPER_WIDTH) == 216 && millimetres(_NL_PAPER_HEIGHT) == 279;
        ::freelocale(paper);
    }
#endif
    const PMPaperMargins margins{kMargin, kMargin, kMargin, kMargin};
    return letter ? new_paper("Letter", 612, 792, margins) : new_paper("A4", 595, 842, margins);
}

void reset(Id object, PrintKind kind) {
    switch (kind) {
    case PrintKind::page_format: {
        set_number_prop(object, "orientation", kPMPortrait);
        Id paper = new_default_paper();
        set_object_prop(object, "paper", paper);
        objc::release(paper);
        break;
    }
    case PrintKind::settings:
        set_number_prop(object, "first", 1);
        set_number_prop(object, "last", kPMPrintAllPages);
        set_number_prop(object, "min", 1);
        set_number_prop(object, "max", kPMPrintAllPages);
        set_number_prop(object, "copies", 1);
        set_number_prop(object, "collate", 1);
        set_number_prop(object, "duplex", kPMDuplexNone);
        set_number_prop(object, "destination", kPMDestinationPrinter);
        set_object_prop(object, "location", nullptr);
        break;
    case PrintKind::session:
    case PrintKind::paper: break;
    }
}

template <typename T>
OSStatus put(T* out, T value) {
    if (out == nullptr) return kParamErr;
    *out = value;
    return kNoErr;
}

OSStatus pm_retain(void* object) {
    if (object != nullptr) objc::retain(static_cast<Id>(object));
    return kNoErr;
}
OSStatus pm_release(void* object) {
    if (object != nullptr) objc::release(static_cast<Id>(object));
    return kNoErr;
}

template <PrintKind kind>
OSStatus pm_create(void** out) {
    if (out == nullptr) return kParamErr;
    *out = new_print_object(kind);
    return kNoErr;
}
OSStatus pm_create_page_format_with_paper(void** out, void* paper) {
    if (out == nullptr) return kParamErr;
    *out = nullptr;
    if (!is(paper, PrintKind::paper)) return kPMInvalidPaper;
    Id format = new_print_object(PrintKind::page_format);
    set_object_prop(format, "paper", static_cast<Id>(paper));
    *out = format;
    return kNoErr;
}
OSStatus pm_copy_page_format(void* source, void* destination) {
    if (!is(source, PrintKind::page_format) || !is(destination, PrintKind::page_format)) return kParamErr;
    Id from = static_cast<Id>(source);
    Id to = static_cast<Id>(destination);
    set_number_prop(to, "orientation", number_prop(from, "orientation"));
    set_object_prop(to, "paper", object_prop(from, "paper"));
    return kNoErr;
}

OSStatus pm_get_orientation(void* format, std::uint16_t* out) {
    if (!is(format, PrintKind::page_format)) return kParamErr;
    return put(out, static_cast<std::uint16_t>(number_prop(static_cast<Id>(format), "orientation")));
}
OSStatus pm_set_orientation(void* format, std::uint16_t orientation, Boolean) {
    if (!is(format, PrintKind::page_format) || orientation < kPMPortrait || orientation > kPMReverseLandscape)
        return kParamErr;
    set_number_prop(static_cast<Id>(format), "orientation", orientation);
    return kNoErr;
}
OSStatus pm_get_page_format_paper(void* format, void** out) {
    if (!is(format, PrintKind::page_format)) return kParamErr;
    return put(out, static_cast<void*>(object_prop(static_cast<Id>(format), "paper")));
}
PMPaperMargins margins_of(Id paper) {
    const ak::Slot& edges = ak::slot(paper, "margins");
    return {edges.v[0], edges.v[1], edges.v[2], edges.v[3]};
}
// The whole sheet, measured from the top left of the printable area and turned with the page.
OSStatus pm_get_unadjusted_paper_rect(void* format, PMRect* out) {
    if (!is(format, PrintKind::page_format) || out == nullptr) return kParamErr;
    Id paper = object_prop(static_cast<Id>(format), "paper");
    double width = number_prop(paper, "width");
    double height = number_prop(paper, "height");
    PMPaperMargins margins = margins_of(paper);
    if (static_cast<int>(number_prop(static_cast<Id>(format), "orientation")) % 2 == 0) {
        std::swap(width, height);
        margins = {margins.left, margins.bottom, margins.right, margins.top};
    }
    *out = {-margins.top, -margins.left, height - margins.top, width - margins.left};
    return kNoErr;
}
OSStatus pm_paper_get_width(void* paper, double* out) {
    if (!is(paper, PrintKind::paper)) return kPMInvalidPaper;
    return put(out, number_prop(static_cast<Id>(paper), "width"));
}
OSStatus pm_paper_get_height(void* paper, double* out) {
    if (!is(paper, PrintKind::paper)) return kPMInvalidPaper;
    return put(out, number_prop(static_cast<Id>(paper), "height"));
}
OSStatus pm_paper_get_margins(void* paper, PMPaperMargins* out) {
    if (!is(paper, PrintKind::paper)) return kPMInvalidPaper;
    return put(out, margins_of(static_cast<Id>(paper)));
}
OSStatus pm_paper_get_ppd_name(void* paper, Id* out) {
    if (!is(paper, PrintKind::paper)) return kPMInvalidPaper;
    return put(out, object_prop(static_cast<Id>(paper), "name"));
}
OSStatus pm_paper_create_localized_name(void* paper, void*, Id* out) {
    if (!is(paper, PrintKind::paper)) return kPMInvalidPaper;
    Id name = object_prop(static_cast<Id>(paper), "name");
    return put(out, name != nullptr ? objc::retain(name) : nullptr);
}
OSStatus pm_paper_create_custom(void*, Id id, Id name, double width, double height, const PMPaperMargins* margins,
                                void** out) {
    if (out == nullptr || margins == nullptr || width <= 0 || height <= 0) return kParamErr;
    Id paper = new_paper(nullptr, width, height, *margins);
    Id label = name != nullptr ? name : id;
    if (label != nullptr) set_object_prop(paper, "name", label);
    *out = paper;
    return kNoErr;
}

OSStatus get_setting(void* settings, const char* key, std::uint32_t* out) {
    if (!is(settings, PrintKind::settings)) return kParamErr;
    return put(out, static_cast<std::uint32_t>(number_prop(static_cast<Id>(settings), key)));
}
OSStatus set_setting(void* settings, const char* key, double value) {
    if (!is(settings, PrintKind::settings)) return kParamErr;
    set_number_prop(static_cast<Id>(settings), key, value);
    return kNoErr;
}
OSStatus pm_get_first_page(void* settings, std::uint32_t* out) { return get_setting(settings, "first", out); }
OSStatus pm_get_last_page(void* settings, std::uint32_t* out) { return get_setting(settings, "last", out); }
OSStatus pm_set_first_page(void* settings, std::uint32_t first, Boolean) {
    return set_setting(settings, "first", first);
}
OSStatus pm_set_last_page(void* settings, std::uint32_t last, Boolean) { return set_setting(settings, "last", last); }
OSStatus pm_set_page_range(void* settings, std::uint32_t min, std::uint32_t max) {
    if (!is(settings, PrintKind::settings) || min < 1 || max < min) return kParamErr;
    set_setting(settings, "min", min);
    return set_setting(settings, "max", max);
}
OSStatus pm_get_copies(void* settings, std::uint32_t* out) { return get_setting(settings, "copies", out); }
OSStatus pm_set_copies(void* settings, std::uint32_t copies, Boolean) {
    return copies < 1 ? kParamErr : set_setting(settings, "copies", copies);
}
OSStatus pm_get_collate(void* settings, Boolean* out) {
    if (!is(settings, PrintKind::settings)) return kParamErr;
    return put(out, static_cast<Boolean>(number_prop(static_cast<Id>(settings), "collate") != 0));
}
OSStatus pm_set_collate(void* settings, Boolean collate) { return set_setting(settings, "collate", collate != 0); }
OSStatus pm_get_duplex(void* settings, std::uint32_t* out) { return get_setting(settings, "duplex", out); }
OSStatus pm_set_duplex(void* settings, std::uint32_t mode) {
    return mode < kPMDuplexNone || mode > kPMDuplexTumble ? kParamErr : set_setting(settings, "duplex", mode);
}
OSStatus pm_get_job_name(void* settings, Id* out) {
    if (!is(settings, PrintKind::settings)) return kParamErr;
    return put(out, object_prop(static_cast<Id>(settings), "jobName"));
}
OSStatus pm_set_job_name(void* settings, Id name) {
    if (!is(settings, PrintKind::settings)) return kParamErr;
    Id copy = name != nullptr ? fnd::msg(name, "copy") : nullptr;
    set_object_prop(static_cast<Id>(settings), "jobName", copy);
    if (copy != nullptr) objc::release(copy);
    return kNoErr;
}

OSStatus pm_session_error(void* session) {
    return is(session, PrintKind::session) ? static_cast<OSStatus>(number_prop(static_cast<Id>(session), "error"))
                                           : kParamErr;
}
OSStatus pm_session_default_page_format(void* session, void* format) {
    if (!is(session, PrintKind::session) || !is(format, PrintKind::page_format)) return kParamErr;
    reset(static_cast<Id>(format), PrintKind::page_format);
    return kNoErr;
}
OSStatus pm_session_default_print_settings(void* session, void* settings) {
    if (!is(session, PrintKind::session) || !is(settings, PrintKind::settings)) return kParamErr;
    reset(static_cast<Id>(settings), PrintKind::settings);
    return kNoErr;
}
OSStatus pm_session_validate(void* session, void* object, Boolean* changed) {
    if (!is(session, PrintKind::session) || object == nullptr) return kParamErr;
    if (changed != nullptr) *changed = 0;
    return kNoErr;
}
OSStatus pm_session_get_current_printer(void* session, void** out) {
    if (!is(session, PrintKind::session) || out == nullptr) return kParamErr;
    *out = nullptr;
    return kPMNoDefaultPrinter;
}
OSStatus pm_session_set_current_printer(void* session, void*) {
    return is(session, PrintKind::session) ? kPMNoDefaultPrinter : kParamErr;
}
OSStatus pm_session_set_destination(void* session, void* settings, std::uint16_t type, Id, Id location) {
    if (!is(session, PrintKind::session) || !is(settings, PrintKind::settings)) return kParamErr;
    if (type < kPMDestinationPrinter || type > kPMDestinationPreview + 1) return kParamErr;
    set_number_prop(static_cast<Id>(settings), "destination", type);
    set_object_prop(static_cast<Id>(settings), "location", location);
    return kNoErr;
}
OSStatus pm_session_get_destination_type(void* session, void* settings, std::uint16_t* out) {
    if (!is(session, PrintKind::session) || !is(settings, PrintKind::settings)) return kParamErr;
    return put(out, static_cast<std::uint16_t>(number_prop(static_cast<Id>(settings), "destination")));
}
OSStatus pm_session_copy_destination_location(void* session, void* settings, Id* out) {
    if (!is(session, PrintKind::session) || !is(settings, PrintKind::settings)) return kParamErr;
    Id location = object_prop(static_cast<Id>(settings), "location");
    return put(out, location != nullptr ? objc::retain(location) : nullptr);
}
// There is nothing to print to, so a job never starts and pages are always out of scope.
OSStatus pm_session_begin_document(void* session, void*, void*) {
    if (!is(session, PrintKind::session)) return kParamErr;
    set_number_prop(static_cast<Id>(session), "error", kPMNoDefaultPrinter);
    return kPMNoDefaultPrinter;
}
OSStatus pm_session_begin_page(void* session, void*, const PMRect*) {
    return is(session, PrintKind::session) ? kPMOutOfScope : kParamErr;
}
OSStatus pm_session_end(void* session) { return is(session, PrintKind::session) ? kPMOutOfScope : kParamErr; }
OSStatus pm_session_get_context(void* session, void** out) {
    if (!is(session, PrintKind::session) || out == nullptr) return kParamErr;
    *out = nullptr;
    return kPMOutOfScope;
}

// ---- Printers: there are none, so no printer reference is ever valid.

OSStatus pm_server_create_printer_list(void*, Id* out) { return put(out, fnd::new_array({})); }
void* pm_printer_create_from_id(Id) { return nullptr; }
Id pm_printer_string(void*) { return nullptr; }
Boolean pm_printer_is_default(void*) { return 0; }
OSStatus pm_printer_out(void*, void** out) {
    if (out != nullptr) *out = nullptr;
    return kParamErr;
}
OSStatus pm_printer_out_with(void*, void*, void** out) {
    if (out != nullptr) *out = nullptr;
    return kParamErr;
}
OSStatus pm_printer_count(void*, std::uint32_t* out) {
    if (out != nullptr) *out = 0;
    return kParamErr;
}
OSStatus pm_printer_state(void*, std::uint16_t* out) {
    if (out != nullptr) *out = 0;
    return kParamErr;
}
OSStatus pm_printer_is_remote(void*, Boolean* out) {
    if (out != nullptr) *out = 0;
    return kParamErr;
}
OSStatus pm_printer_indexed_resolution(void*, std::uint32_t, PMResolution*) { return kParamErr; }
OSStatus pm_printer_output_resolution(void*, void*, PMResolution*) { return kParamErr; }
OSStatus pm_printer_set_output_resolution(void*, void*, const PMResolution*) { return kParamErr; }
OSStatus pm_printer_copy_description_url(void*, Id, void** out) {
    if (out != nullptr) *out = nullptr;
    return kPMGeneralError;
}

}  // namespace

Id new_print_object(PrintKind kind) {
    if (kind == PrintKind::paper) return new_default_paper();
    Id object = fnd::make_instance(print_class());
    set_number_prop(object, "kind", static_cast<double>(kind));
    reset(object, kind);
    return object;
}

void register_printing(loader::HostLibrary& library) {
    print_class();
    define(library, "_PMRetain", &pm_retain);
    define(library, "_PMRelease", &pm_release);
    define(library, "_PMCreateSession", &pm_create<PrintKind::session>);
    define(library, "_PMCreatePageFormat", &pm_create<PrintKind::page_format>);
    define(library, "_PMCreatePrintSettings", &pm_create<PrintKind::settings>);
    define(library, "_PMCreatePageFormatWithPMPaper", &pm_create_page_format_with_paper);
    define(library, "_PMCopyPageFormat", &pm_copy_page_format);
    define(library, "_PMGetOrientation", &pm_get_orientation);
    define(library, "_PMSetOrientation", &pm_set_orientation);
    define(library, "_PMGetPageFormatPaper", &pm_get_page_format_paper);
    define(library, "_PMGetUnadjustedPaperRect", &pm_get_unadjusted_paper_rect);
    define(library, "_PMPaperGetWidth", &pm_paper_get_width);
    define(library, "_PMPaperGetHeight", &pm_paper_get_height);
    define(library, "_PMPaperGetMargins", &pm_paper_get_margins);
    define(library, "_PMPaperGetPPDPaperName", &pm_paper_get_ppd_name);
    define(library, "_PMPaperCreateLocalizedName", &pm_paper_create_localized_name);
    define(library, "_PMPaperCreateCustom", &pm_paper_create_custom);
    define(library, "_PMGetFirstPage", &pm_get_first_page);
    define(library, "_PMGetLastPage", &pm_get_last_page);
    define(library, "_PMSetFirstPage", &pm_set_first_page);
    define(library, "_PMSetLastPage", &pm_set_last_page);
    define(library, "_PMSetPageRange", &pm_set_page_range);
    define(library, "_PMGetCopies", &pm_get_copies);
    define(library, "_PMSetCopies", &pm_set_copies);
    define(library, "_PMGetCollate", &pm_get_collate);
    define(library, "_PMSetCollate", &pm_set_collate);
    define(library, "_PMGetDuplex", &pm_get_duplex);
    define(library, "_PMSetDuplex", &pm_set_duplex);
    define(library, "_PMPrintSettingsGetJobName", &pm_get_job_name);
    define(library, "_PMPrintSettingsSetJobName", &pm_set_job_name);
    define(library, "_PMSessionError", &pm_session_error);
    define(library, "_PMSessionDefaultPageFormat", &pm_session_default_page_format);
    define(library, "_PMSessionDefaultPrintSettings", &pm_session_default_print_settings);
    define(library, "_PMSessionValidatePageFormat", &pm_session_validate);
    define(library, "_PMSessionValidatePrintSettings", &pm_session_validate);
    define(library, "_PMSessionGetCurrentPrinter", &pm_session_get_current_printer);
    define(library, "_PMSessionSetCurrentPMPrinter", &pm_session_set_current_printer);
    define(library, "_PMSessionSetDestination", &pm_session_set_destination);
    define(library, "_PMSessionGetDestinationType", &pm_session_get_destination_type);
    define(library, "_PMSessionCopyDestinationLocation", &pm_session_copy_destination_location);
    define(library, "_PMSessionBeginCGDocumentNoDialog", &pm_session_begin_document);
    define(library, "_PMSessionBeginPageNoDialog", &pm_session_begin_page);
    define(library, "_PMSessionEndPageNoDialog", &pm_session_end);
    define(library, "_PMSessionEndDocumentNoDialog", &pm_session_end);
    define(library, "_PMSessionGetCGGraphicsContext", &pm_session_get_context);
    define(library, "_PMServerCreatePrinterList", &pm_server_create_printer_list);
    define(library, "_PMPrinterCreateFromPrinterID", &pm_printer_create_from_id);
    define(library, "_PMPrinterGetID", &pm_printer_string);
    define(library, "_PMPrinterGetName", &pm_printer_string);
    define(library, "_PMPrinterGetLocation", &pm_printer_string);
    define(library, "_PMPrinterIsDefault", &pm_printer_is_default);
    define(library, "_PMPrinterIsRemote", &pm_printer_is_remote);
    define(library, "_PMPrinterGetState", &pm_printer_state);
    define(library, "_PMPrinterGetMakeAndModelName", &pm_printer_out);
    define(library, "_PMPrinterGetPaperList", &pm_printer_out);
    define(library, "_PMPrinterGetMimeTypes", &pm_printer_out_with);
    define(library, "_PMPrinterGetPrinterResolutionCount", &pm_printer_count);
    define(library, "_PMPrinterGetIndexedPrinterResolution", &pm_printer_indexed_resolution);
    define(library, "_PMPrinterGetOutputResolution", &pm_printer_output_resolution);
    define(library, "_PMPrinterSetOutputResolution", &pm_printer_set_output_resolution);
    define(library, "_PMPrinterCopyDescriptionURL", &pm_printer_copy_description_url);
}

}  // namespace nightcap::darwin
