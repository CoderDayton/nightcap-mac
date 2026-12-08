// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// VideoToolbox sessions on libavcodec. Decoding and encoding run in software
// on the caller's thread, so every callback has run by the time a call returns.

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "media_types.h"
#include "nightcap/darwin/media.h"
#include "registry.h"

#ifdef NIGHTCAP_HAVE_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}
#endif

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using fnd::Id;
using media::FormatDescription;
using media::PixelBuffer;
using media::Time;

constexpr std::int32_t kNoErr = 0;
constexpr std::int32_t kPropertyNotSupported = -12900, kParameter = -12902, kInvalidSession = -12903,
                       kAllocationFailed = -12904;
constexpr std::int32_t kNoDecoder = -12906, kNoEncoder = -12908, kBadData = -12909, kUnsupportedFormat = -12910,
                       kDecoderMalfunction = -12911, kEncoderMalfunction = -12912;
constexpr std::uint32_t kInfoFrameDropped = 2, kDecodeDoNotOutputFrame = 2;

using DecodeCallback = void (*)(void* refcon, void* frame_refcon, std::int32_t status, std::uint32_t info, Id image,
                                Time presentation, Time duration);
using EncodeCallback = void (*)(void* refcon, void* frame_refcon, std::int32_t status, std::uint32_t info, Id sample);

struct CallbackRecord {
    DecodeCallback callback;
    void* refcon;
};

struct Pending {
    void* refcon;
    Time presentation, duration;
    bool skip = false;  // decode it, but hand back no picture
};

struct Session {
    bool encoder = false;
    std::recursive_mutex mutex;
    bool invalid = false;
    std::map<std::string, Id> properties;
    std::map<std::int64_t, Pending> pending;
    std::int64_t next_id = 1;
    std::uint32_t codec = 0;
    int width = 0, height = 0;
    std::uint32_t pixel_format = media::kPixelNv12Video;
    // Decoder.
    Id format = nullptr;
    DecodeCallback decoded = nullptr;
    // Encoder.
    EncodeCallback encoded = nullptr;
    Id pool = nullptr;
    Id output_format = nullptr;
    void* refcon = nullptr;
#ifdef NIGHTCAP_HAVE_FFMPEG
    AVCodecContext* context = nullptr;
    AVPacket* packet = nullptr;
    AVFrame* frame = nullptr;
    SwsContext* scaler = nullptr;
#endif
};

fnd::Class g_session_class;
Id g_keys[14];
constexpr const char* kKeyNames[14] = {
    "AllowFrameReordering",
    "AverageBitRate",
    "MaxKeyFrameInterval",
    "RealTime",
    "UsingHardwareAcceleratedVideoEncoder",
    "RealTime",
    "UsingHardwareAcceleratedVideoDecoder",
    "EnableHardwareAcceleratedVideoDecoder",
    "RequireHardwareAcceleratedVideoDecoder",
    "CodecType",
    "EncoderName",
    "IsHardwareAccelerated",
    "EnableHardwareAcceleratedVideoEncoder",
    "RequireHardwareAcceleratedVideoEncoder"};
constexpr const char* kKeySymbols[14] = {
    "_kVTCompressionPropertyKey_AllowFrameReordering",
    "_kVTCompressionPropertyKey_AverageBitRate",
    "_kVTCompressionPropertyKey_MaxKeyFrameInterval",
    "_kVTCompressionPropertyKey_RealTime",
    "_kVTCompressionPropertyKey_UsingHardwareAcceleratedVideoEncoder",
    "_kVTDecompressionPropertyKey_RealTime",
    "_kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder",
    "_kVTVideoDecoderSpecification_EnableHardwareAcceleratedVideoDecoder",
    "_kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder",
    "_kVTVideoEncoderList_CodecType",
    "_kVTVideoEncoderList_EncoderName",
    "_kVTVideoEncoderList_IsHardwareAccelerated",
    "_kVTVideoEncoderSpecification_EnableHardwareAcceleratedVideoEncoder",
    "_kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder"};

void close_codec(Session& s) {
#ifdef NIGHTCAP_HAVE_FFMPEG
    avcodec_free_context(&s.context);
    av_packet_free(&s.packet);
    av_frame_free(&s.frame);
    sws_freeContext(s.scaler);
    s.scaler = nullptr;
#else
    (void)s;
#endif
}

void session_dealloc(Id self, objc::Sel) {
    if (auto* s = fnd::state<Session>(self)) {
        close_codec(*s);
        for (const auto& [key, value] : s->properties) objc::release(value);
        for (Id held : {s->format, s->pool, s->output_format}) {
            if (held != nullptr) objc::release(held);
        }
        delete s;
    }
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

void define_classes() {
    static std::once_flag once;
    std::call_once(once, [] {
        ensure_foundation_defined();
        g_session_class = fnd::Builder("VTSession", &objc::g_nsobject_class)
                              .ivar("_impl")
                              .method("dealloc", session_dealloc)
                              .finish();
        for (int i = 0; i < 14; ++i) g_keys[i] = fnd::constant_string(kKeyNames[i]);
    });
}

Session* session_of(Id object, bool encoder) {
    if (!fnd::is_kind(object, g_session_class)) return nullptr;
    Session* s = fnd::state<Session>(object);
    return s != nullptr && s->encoder == encoder ? s : nullptr;
}

bool is_hevc(std::uint32_t codec) { return codec == media::kCodecHevc || codec == media::kCodecHevcInBand; }
bool is_h264(std::uint32_t codec) { return codec == media::kCodecH264; }

bool truthy(Id dictionary, const char* key) {
    if (dictionary == nullptr) return false;
    const Id value = fnd::msg(dictionary, "objectForKey:", fnd::constant_string(key));
    return value != nullptr && fnd::msg<signed char>(value, "boolValue") != 0;
}

// The buffer attributes name one format or an array of acceptable ones; the first we hold wins.
std::uint32_t wanted_pixel_format(Id attributes, std::uint32_t fallback) {
    if (attributes == nullptr) return fallback;
    const Id value = fnd::msg(attributes, "objectForKey:", media::key_pixel_format());
    if (value == nullptr) return fallback;
    std::vector<Id> choices{value};
    if (const std::vector<Id>* items = fnd::array_items(value)) choices = *items;
    for (Id choice : choices) {
        if (!fnd::is_kind(choice, fnd::g_classes.number)) continue;
        const auto format = fnd::msg<std::uint32_t>(choice, "unsignedIntValue");
        if (media::pixel_format_known(format)) return format;
    }
    return 0;
}

#ifdef NIGHTCAP_HAVE_FFMPEG

constexpr std::uint8_t kStartCode[4] = {0, 0, 0, 1};

AVPixelFormat av_format(std::uint32_t format) {
    switch (format) {
    case media::kPixelNv12Video:
    case media::kPixelNv12Full: return AV_PIX_FMT_NV12;
    case media::kPixelI420:
    case media::kPixelI420Full: return AV_PIX_FMT_YUV420P;
    case media::kPixelBgra: return AV_PIX_FMT_BGRA;
    case media::kPixelRgba: return AV_PIX_FMT_RGBA;
    case media::kPixelArgb: return AV_PIX_FMT_ARGB;
    default: return AV_PIX_FMT_NONE;
    }
}
bool full_range(std::uint32_t format) { return format == media::kPixelNv12Full || format == media::kPixelI420Full; }

void quiet_log() {
    static std::once_flag once;
    std::call_once(once, [] { av_log_set_level(AV_LOG_ERROR); });
}

bool convert(Session& s, AVPixelFormat from, bool from_full, const std::uint8_t* const* from_data,
             const int* from_stride, int width, int height, AVPixelFormat to, bool to_full,
             std::uint8_t* const* to_data, const int* to_stride) {
    s.scaler =
        sws_getCachedContext(s.scaler, width, height, from, width, height, to, SWS_POINT, nullptr, nullptr, nullptr);
    if (s.scaler == nullptr) return false;
    const int* coefficients = sws_getCoefficients(height >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601);
    sws_setColorspaceDetails(s.scaler, coefficients, from_full ? 1 : 0, coefficients, to_full ? 1 : 0, 0, 1 << 16,
                             1 << 16);
    return sws_scale(s.scaler, from_data, from_stride, 0, height, to_data, to_stride) == height;
}

// ---- Decoding.

bool open_decoder(Session& s, const FormatDescription& format) {
    quiet_log();
    const AVCodec* codec = avcodec_find_decoder(is_hevc(format.codec) ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264);
    if (codec == nullptr) return false;
    s.context = avcodec_alloc_context3(codec);
    s.packet = av_packet_alloc();
    s.frame = av_frame_alloc();
    if (s.context == nullptr || s.packet == nullptr || s.frame == nullptr) return false;
    std::vector<std::uint8_t> extradata;
    for (const auto& set : format.parameter_sets) {
        extradata.insert(extradata.end(), kStartCode, kStartCode + 4);
        extradata.insert(extradata.end(), set.begin(), set.end());
    }
    if (!extradata.empty()) {
        s.context->extradata = static_cast<std::uint8_t*>(av_mallocz(extradata.size() + AV_INPUT_BUFFER_PADDING_SIZE));
        if (s.context->extradata == nullptr) return false;
        std::memcpy(s.context->extradata, extradata.data(), extradata.size());
        s.context->extradata_size = static_cast<int>(extradata.size());
    }
    // Frame threads would hold frames back; slices keep one frame in, one out.
    s.context->thread_type = FF_THREAD_SLICE;
    s.context->thread_count = 0;
    s.context->flags |= AV_CODEC_FLAG_LOW_DELAY | AV_CODEC_FLAG_COPY_OPAQUE;
    return avcodec_open2(s.context, codec, nullptr) == 0;
}

Id image_from_frame(Session& s, const AVFrame& frame) {
    const auto from = static_cast<AVPixelFormat>(frame.format);
    const bool from_full = frame.color_range == AVCOL_RANGE_JPEG || from == AV_PIX_FMT_YUVJ420P;
    const AVPixelFormat to = av_format(s.pixel_format);
    Id image = media::pixel_buffer_new(s.pixel_format, static_cast<std::size_t>(frame.width),
                                       static_cast<std::size_t>(frame.height));
    if (image == nullptr) return nullptr;
    const PixelBuffer& buffer = *media::pixel_buffer(image);
    std::uint8_t* data[4] = {};
    int stride[4] = {};
    for (std::size_t i = 0; i < buffer.planes.size(); ++i) {
        data[i] = buffer.planes[i].data;
        stride[i] = static_cast<int>(buffer.planes[i].stride);
    }
    const bool planar_420 = from == AV_PIX_FMT_YUV420P || from == AV_PIX_FMT_YUVJ420P;
    if (planar_420 && to == AV_PIX_FMT_NV12 && from_full == full_range(s.pixel_format)) {
        // The common case, done by hand: copy luma, interleave chroma.
        const int half_w = (frame.width + 1) / 2, half_h = (frame.height + 1) / 2;
        for (int y = 0; y < frame.height; ++y)
            std::memcpy(data[0] + y * stride[0], frame.data[0] + y * frame.linesize[0],
                        static_cast<std::size_t>(frame.width));
        for (int y = 0; y < half_h; ++y) {
            std::uint8_t* out = data[1] + y * stride[1];
            const std::uint8_t* u = frame.data[1] + y * frame.linesize[1];
            const std::uint8_t* v = frame.data[2] + y * frame.linesize[2];
            for (int x = 0; x < half_w; ++x) {
                out[2 * x] = u[x];
                out[2 * x + 1] = v[x];
            }
        }
        return image;
    }
    if (!convert(s, from, from_full, frame.data, frame.linesize, frame.width, frame.height, to,
                 full_range(s.pixel_format), data, stride)) {
        objc::release(image);
        return nullptr;
    }
    return image;
}

void emit_decoded(Session& s) {
    while (avcodec_receive_frame(s.context, s.frame) == 0) {
        const auto found = s.pending.find(reinterpret_cast<std::intptr_t>(s.frame->opaque));
        if (found == s.pending.end()) {  // already answered as lost
            av_frame_unref(s.frame);
            continue;
        }
        const Pending pending = found->second;
        s.pending.erase(found);
        Id image = pending.skip ? nullptr : image_from_frame(s, *s.frame);
        av_frame_unref(s.frame);
        const std::int32_t status = image != nullptr || pending.skip ? kNoErr : kAllocationFailed;
        s.decoded(s.refcon, pending.refcon, status, pending.skip ? kInfoFrameDropped : 0, image, pending.presentation,
                  pending.duration);
        if (image != nullptr) objc::release(image);
    }
    // A packet with no picture in it (parameter sets, SEI) never comes out, yet the client counts one callback per
    // packet: answer those once they are older than the decoder can still be holding.
    const std::int64_t oldest = s.next_id - s.context->has_b_frames - 6;
    while (!s.pending.empty() && s.pending.begin()->first < oldest) {
        const Pending lost = s.pending.begin()->second;
        s.pending.erase(s.pending.begin());
        s.decoded(s.refcon, lost.refcon, kNoErr, kInfoFrameDropped, nullptr, lost.presentation, lost.duration);
    }
}

bool starts_with_start_code(const std::uint8_t* data, std::size_t size) {
    return size >= 4 && data[0] == 0 && data[1] == 0 && (data[2] == 1 || (data[2] == 0 && data[3] == 1));
}

// Length-prefixed NAL units become start-code ones, which libavcodec takes for both codecs.
bool to_annex_b(const std::uint8_t* data, std::size_t size, std::size_t prefix, std::vector<std::uint8_t>& out) {
    out.reserve(size + 16);
    for (std::size_t at = 0; at < size;) {
        if (size - at < prefix) return false;
        std::size_t length = 0;
        for (std::size_t i = 0; i < prefix; ++i) length = length << 8 | data[at + i];
        at += prefix;
        if (length > size - at) return false;
        out.insert(out.end(), kStartCode, kStartCode + 4);
        out.insert(out.end(), data + at, data + at + length);
        at += length;
    }
    return !out.empty();
}

// Frames the decoder will never return still owe the client their callback.
void drop_pending(Session& s, std::int32_t status) {
    std::map<std::int64_t, Pending> dropped;
    dropped.swap(s.pending);
    for (const auto& [id, pending] : dropped)
        s.decoded(s.refcon, pending.refcon, status, kInfoFrameDropped, nullptr, pending.presentation, pending.duration);
}

void drain_decoder(Session& s) {
    if (s.context == nullptr) return;
    avcodec_send_packet(s.context, nullptr);
    emit_decoded(s);
    avcodec_flush_buffers(s.context);
    drop_pending(s, kBadData);
}

#endif  // NIGHTCAP_HAVE_FFMPEG

std::int32_t decoder_create(void*, Id description, Id specification, Id attributes, const CallbackRecord* record,
                            Id* out) {
    if (out == nullptr) return kParameter;
    *out = nullptr;
    const FormatDescription* format = media::format_description(description);
    if (format == nullptr || record == nullptr || record->callback == nullptr) return kParameter;
    if (!is_h264(format->codec) && !is_hevc(format->codec)) return kUnsupportedFormat;
    // A specification that requires hardware is still served: the client's preferred decoder entries all ask for it.
    (void)specification;
    const std::uint32_t pixel_format = wanted_pixel_format(attributes, media::kPixelNv12Video);
    if (pixel_format == 0) return kUnsupportedFormat;
#ifdef NIGHTCAP_HAVE_FFMPEG
    auto s = std::make_unique<Session>();
    s->codec = format->codec;
    s->width = format->width;
    s->height = format->height;
    s->pixel_format = pixel_format;
    s->decoded = record->callback;
    s->refcon = record->refcon;
    if (!open_decoder(*s, *format)) {
        close_codec(*s);
        return kNoDecoder;
    }
    s->format = objc::retain(description);
    std::fprintf(stderr, "[nightcap] VideoToolbox: software %s decode, %dx%d\n",
                 is_hevc(format->codec) ? "HEVC" : "H.264", format->width, format->height);
    Id object = fnd::make_instance(g_session_class);
    fnd::state_slot(object) = s.release();
    *out = object;
    return kNoErr;
#else
    return kNoDecoder;
#endif
}

std::int32_t decoder_decode(Id session, Id sample_object, std::uint32_t flags, void* frame_refcon,
                            std::uint32_t* info_out) {
    Session* s = session_of(session, false);
    const media::SampleBuffer* sample = media::sample_buffer(sample_object);
    if (s == nullptr) return kInvalidSession;
    if (info_out != nullptr) *info_out = 0;
    if (sample == nullptr) return kParameter;
#ifdef NIGHTCAP_HAVE_FFMPEG
    std::lock_guard lock(s->mutex);
    if (s->invalid) return kInvalidSession;
    const Time presentation = !sample->timing.empty() ? sample->timing.front().presentation : Time{};
    const Time duration = !sample->timing.empty() ? sample->timing.front().duration : Time{};
    const auto fail = [&](std::int32_t status) {
        s->decoded(s->refcon, frame_refcon, status, 0, nullptr, presentation, duration);
        return status;
    };
    const std::uint8_t* data = nullptr;
    std::size_t size = 0;
    const FormatDescription* format = media::format_description(sample->format != nullptr ? sample->format : s->format);
    if (!media::block_bytes(sample->data, &data, &size) || format == nullptr) return fail(kBadData);
    std::vector<std::uint8_t> annex_b;
    if (!to_annex_b(data, size, static_cast<std::size_t>(format->nal_length_size), annex_b)) {
        // Not length-prefixed after all: a start-code stream goes through as it is.
        if (!starts_with_start_code(data, size)) return fail(kBadData);
        annex_b.assign(data, data + size);
    }
    if (av_new_packet(s->packet, static_cast<int>(annex_b.size())) != 0) return fail(kBadData);
    std::memcpy(s->packet->data, annex_b.data(), annex_b.size());
    const std::int64_t id = s->next_id++;
    s->packet->opaque = reinterpret_cast<void*>(static_cast<std::intptr_t>(id));
    s->pending[id] = {frame_refcon, presentation, duration, (flags & kDecodeDoNotOutputFrame) != 0};
    const int sent = avcodec_send_packet(s->context, s->packet);
    av_packet_unref(s->packet);
    if (sent < 0) {
        s->pending.erase(id);
        return fail(sent == AVERROR_INVALIDDATA ? kBadData : kDecoderMalfunction);
    }
    emit_decoded(*s);
    return kNoErr;
#else
    (void)frame_refcon;
    return kInvalidSession;
#endif
}

std::int32_t decoder_finish(Id session) {
    Session* s = session_of(session, false);
    if (s == nullptr) return kInvalidSession;
#ifdef NIGHTCAP_HAVE_FFMPEG
    std::lock_guard lock(s->mutex);
    if (!s->invalid) drain_decoder(*s);
#endif
    return kNoErr;
}

std::int32_t decoder_wait(Id session) { return session_of(session, false) != nullptr ? kNoErr : kInvalidSession; }

void decoder_invalidate(Id session) {
    Session* s = session_of(session, false);
    if (s == nullptr) return;
    std::lock_guard lock(s->mutex);
    if (s->invalid) return;
#ifdef NIGHTCAP_HAVE_FFMPEG
    drain_decoder(*s);
#endif
    s->invalid = true;
    close_codec(*s);
}

// A new stream needs a new session unless its parameter sets are the ones this decoder was opened with.
unsigned char decoder_accepts(Id session, Id description) {
    const Session* s = session_of(session, false);
    const FormatDescription* next = media::format_description(description);
    const FormatDescription* current = s != nullptr ? media::format_description(s->format) : nullptr;
    if (current == nullptr || next == nullptr) return 0;
    return current->codec == next->codec && current->parameter_sets == next->parameter_sets ? 1 : 0;
}

unsigned char hardware_decode_supported(std::uint32_t) { return 0; }
void register_supplemental_decoder(std::uint32_t) {}

// ---- Encoding.

std::int64_t number_property(const Session& s, const char* key, std::int64_t fallback) {
    const auto found = s.properties.find(key);
    return found != s.properties.end() ? fnd::msg<std::int64_t>(found->second, "longLongValue") : fallback;
}
bool flag_property(const Session& s, const char* key, bool fallback) {
    const auto found = s.properties.find(key);
    return found != s.properties.end() ? fnd::msg<signed char>(found->second, "boolValue") != 0 : fallback;
}

#ifdef NIGHTCAP_HAVE_FFMPEG

constexpr AVRational kMicroseconds{1, 1000000};

const AVCodec* find_encoder(std::uint32_t codec) {
    if (const AVCodec* named = avcodec_find_encoder_by_name(is_hevc(codec) ? "libx265" : "libx264")) return named;
    return nullptr;
}

std::vector<std::vector<std::uint8_t>> split_annex_b(const std::uint8_t* data, std::size_t size) {
    std::vector<std::vector<std::uint8_t>> units;
    std::size_t start = size;
    for (std::size_t i = 0; i + 3 <= size; ++i) {
        if (data[i] != 0 || data[i + 1] != 0 || data[i + 2] != 1) continue;
        if (start < size) {
            std::size_t end = i;
            while (end > start && data[end - 1] == 0) --end;
            units.emplace_back(data + start, data + end);
        }
        start = i + 3;
        i += 2;
    }
    if (start < size) units.emplace_back(data + start, data + size);
    return units;
}

bool is_parameter_set(std::uint32_t codec, const std::vector<std::uint8_t>& unit) {
    if (unit.empty()) return false;
    if (is_hevc(codec)) {
        const int type = (unit[0] >> 1) & 0x3f;
        return type >= 32 && type <= 34;
    }
    const int type = unit[0] & 0x1f;
    return type == 7 || type == 8;
}

bool open_encoder(Session& s) {
    if (s.context != nullptr) return true;
    quiet_log();
    const AVCodec* codec = find_encoder(s.codec);
    if (codec == nullptr) return false;
    s.context = avcodec_alloc_context3(codec);
    s.packet = av_packet_alloc();
    s.frame = av_frame_alloc();
    if (s.context == nullptr || s.packet == nullptr || s.frame == nullptr) return false;
    const bool reorder = flag_property(s, "AllowFrameReordering", false);
    s.context->width = s.width;
    s.context->height = s.height;
    s.context->pix_fmt = AV_PIX_FMT_YUV420P;
    s.context->time_base = kMicroseconds;
    // Rate control spreads the bit rate over this many frames a second; without it the time base is taken as the rate.
    s.context->framerate =
        AVRational{static_cast<int>(std::clamp<std::int64_t>(number_property(s, "ExpectedFrameRate", 30), 1, 240)), 1};
    s.context->bit_rate = number_property(s, "AverageBitRate", static_cast<std::int64_t>(s.width) * s.height * 3);
    // The client sends 0 for "encoder's choice".
    const std::int64_t interval = number_property(s, "MaxKeyFrameInterval", 0);
    s.context->gop_size = interval > 0 ? static_cast<int>(std::min<std::int64_t>(interval, 100000)) : 240;
    s.context->max_b_frames = reorder ? 2 : 0;
    s.context->flags |= AV_CODEC_FLAG_GLOBAL_HEADER | AV_CODEC_FLAG_COPY_OPAQUE;
    av_opt_set(s.context->priv_data, "preset", "veryfast", 0);
    if (!reorder) av_opt_set(s.context->priv_data, "tune", "zerolatency", 0);
    if (is_hevc(s.codec)) av_opt_set(s.context->priv_data, "x265-params", "log-level=error", 0);
    if (avcodec_open2(s.context, codec, nullptr) != 0 || s.context->extradata_size <= 0) return false;
    FormatDescription format;
    format.codec = s.codec;
    format.width = s.width;
    format.height = s.height;
    for (auto& unit : split_annex_b(s.context->extradata, static_cast<std::size_t>(s.context->extradata_size))) {
        if (is_parameter_set(s.codec, unit)) format.parameter_sets.push_back(std::move(unit));
    }
    if (format.parameter_sets.size() < (is_hevc(s.codec) ? 3u : 2u)) return false;
    if (s.output_format != nullptr) objc::release(s.output_format);
    s.output_format = media::format_description_new(std::move(format));
    std::fprintf(stderr, "[nightcap] VideoToolbox: software %s encode (%s), %dx%d at %lld bit/s\n",
                 is_hevc(s.codec) ? "HEVC" : "H.264", codec->name, s.width, s.height,
                 static_cast<long long>(s.context->bit_rate));
    return true;
}

void emit_encoded(Session& s) {
    while (avcodec_receive_packet(s.context, s.packet) == 0) {
        const auto id = reinterpret_cast<std::intptr_t>(s.packet->opaque);
        Pending pending{};
        if (const auto found = s.pending.find(id); found != s.pending.end()) {
            pending = found->second;
            s.pending.erase(found);
        }
        // Start codes become 4-byte lengths; parameter sets travel in the format description.
        std::vector<std::uint8_t> avcc;
        for (const auto& unit : split_annex_b(s.packet->data, static_cast<std::size_t>(s.packet->size))) {
            if (is_parameter_set(s.codec, unit)) continue;
            const auto length = static_cast<std::uint32_t>(unit.size());
            avcc.insert(avcc.end(), {static_cast<std::uint8_t>(length >> 24), static_cast<std::uint8_t>(length >> 16),
                                     static_cast<std::uint8_t>(length >> 8), static_cast<std::uint8_t>(length)});
            avcc.insert(avcc.end(), unit.begin(), unit.end());
        }
        const bool key = (s.packet->flags & AV_PKT_FLAG_KEY) != 0;
        av_packet_unref(s.packet);
        Id block = media::block_buffer_copy(avcc.data(), avcc.size());
        Id sample = block != nullptr ? media::sample_buffer_new(block, s.output_format, pending.presentation,
                                                                pending.duration, avcc.size())
                                     : nullptr;
        if (block != nullptr) objc::release(block);
        if (sample != nullptr) {
            // Every sample carries the dictionary: a key frame is one whose dictionary lacks NotSync.
            const Id attachments = media::sample_attachments(sample, true);
            if (!key) fnd::msg<void>(attachments, "setObject:forKey:", fnd::number_bool(true), media::key_not_sync());
        }
        s.encoded(s.refcon, pending.refcon, sample != nullptr ? kNoErr : kAllocationFailed, 0, sample);
        if (sample != nullptr) objc::release(sample);
    }
}

bool fill_frame(Session& s, const PixelBuffer& image) {
    s.frame->format = AV_PIX_FMT_YUV420P;
    s.frame->width = s.width;
    s.frame->height = s.height;
    if (av_frame_get_buffer(s.frame, 0) != 0) return false;
    const std::uint8_t* data[4] = {};
    int stride[4] = {};
    for (std::size_t i = 0; i < image.planes.size(); ++i) {
        data[i] = image.planes[i].data;
        stride[i] = static_cast<int>(image.planes[i].stride);
    }
    return convert(s, av_format(image.format), full_range(image.format), data, stride, s.width, s.height,
                   AV_PIX_FMT_YUV420P, false, s.frame->data, s.frame->linesize);
}

#endif  // NIGHTCAP_HAVE_FFMPEG

std::int32_t encoder_create(void*, std::int32_t width, std::int32_t height, std::uint32_t codec, Id specification,
                            Id attributes, void*, EncodeCallback callback, void* refcon, Id* out) {
    if (out == nullptr) return kParameter;
    *out = nullptr;
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384) return kParameter;
    if (!is_h264(codec) && !is_hevc(codec)) return kNoEncoder;
    // Served even when hardware is required: recording asks for nothing else.
    (void)specification;
#ifdef NIGHTCAP_HAVE_FFMPEG
    if (find_encoder(codec) == nullptr) return kNoEncoder;
    auto s = std::make_unique<Session>();
    s->encoder = true;
    s->codec = codec;
    s->width = width;
    s->height = height;
    s->encoded = callback;
    s->refcon = refcon;
    const std::uint32_t pixel_format = wanted_pixel_format(attributes, media::kPixelNv12Video);
    s->pixel_format = pixel_format != 0 ? pixel_format : media::kPixelNv12Video;
    s->pool = media::pixel_pool_new(s->pixel_format, static_cast<std::size_t>(width), static_cast<std::size_t>(height));
    Id object = fnd::make_instance(g_session_class);
    fnd::state_slot(object) = s.release();
    *out = object;
    return kNoErr;
#else
    (void)attributes, (void)callback, (void)refcon;
    return kNoEncoder;
#endif
}

std::int32_t encoder_prepare(Id session) {
    Session* s = session_of(session, true);
    if (s == nullptr) return kInvalidSession;
#ifdef NIGHTCAP_HAVE_FFMPEG
    std::lock_guard lock(s->mutex);
    if (s->invalid) return kInvalidSession;
    if (open_encoder(*s)) return kNoErr;
    close_codec(*s);
#endif
    return kEncoderMalfunction;
}

std::int32_t encoder_encode(Id session, Id image_object, Time presentation, Time duration, Id frame_properties,
                            void* frame_refcon, std::uint32_t* info_out) {
    Session* s = session_of(session, true);
    if (s == nullptr) return kInvalidSession;
    if (info_out != nullptr) *info_out = 0;
    const PixelBuffer* image = media::pixel_buffer(image_object);
    if (image == nullptr || (presentation.flags & media::kTimeValid) == 0 || presentation.timescale <= 0)
        return kParameter;
#ifdef NIGHTCAP_HAVE_FFMPEG
    std::lock_guard lock(s->mutex);
    if (s->invalid) return kInvalidSession;
    if (static_cast<int>(image->width) != s->width || static_cast<int>(image->height) != s->height) return kParameter;
    if (!open_encoder(*s)) {
        close_codec(*s);
        return kEncoderMalfunction;
    }
    if (s->encoded == nullptr) return kParameter;
    // libx264 picks up a changed bit rate on the next frame.
    s->context->bit_rate = number_property(*s, "AverageBitRate", s->context->bit_rate);
    if (!fill_frame(*s, *image)) {
        av_frame_unref(s->frame);
        return kAllocationFailed;
    }
    const std::int64_t id = s->next_id++;
    s->frame->pts = av_rescale_q(presentation.value, AVRational{1, presentation.timescale}, kMicroseconds);
    s->frame->pict_type = truthy(frame_properties, "ForceKeyFrame") ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
    s->frame->opaque = reinterpret_cast<void*>(static_cast<std::intptr_t>(id));
    s->pending[id] = {frame_refcon, presentation, duration};
    const int sent = avcodec_send_frame(s->context, s->frame);
    av_frame_unref(s->frame);
    if (sent < 0) {
        s->pending.erase(id);
        return kEncoderMalfunction;
    }
    emit_encoded(*s);
    return kNoErr;
#else
    (void)duration, (void)frame_properties, (void)frame_refcon;
    return kInvalidSession;
#endif
}

// Sends out what the encoder still holds; it reopens on the next frame, since a drained encoder takes no more input.
void finish_encoder(Session& s) {
#ifdef NIGHTCAP_HAVE_FFMPEG
    if (s.context == nullptr) return;
    if (s.context->max_b_frames > 0 || !s.pending.empty()) {
        avcodec_send_frame(s.context, nullptr);
        emit_encoded(s);
        close_codec(s);
    }
    std::map<std::int64_t, Pending> dropped;
    dropped.swap(s.pending);
    for (const auto& [id, pending] : dropped)
        s.encoded(s.refcon, pending.refcon, kEncoderMalfunction, kInfoFrameDropped, nullptr);
#else
    (void)s;
#endif
}

std::int32_t encoder_complete(Id session, Time) {
    Session* s = session_of(session, true);
    if (s == nullptr) return kInvalidSession;
    std::lock_guard lock(s->mutex);
    if (!s->invalid) finish_encoder(*s);
    return kNoErr;
}

void encoder_invalidate(Id session) {
    Session* s = session_of(session, true);
    if (s == nullptr) return;
    std::lock_guard lock(s->mutex);
    if (s->invalid) return;
    finish_encoder(*s);
    s->invalid = true;
    close_codec(*s);
}

Id encoder_pool(Id session) {
    const Session* s = session_of(session, true);
    return s != nullptr ? s->pool : nullptr;
}

std::int32_t copy_encoder_list(Id, Id* out) {
    if (out == nullptr) return kParameter;
    std::vector<Id> entries;
#ifdef NIGHTCAP_HAVE_FFMPEG
    for (const std::uint32_t codec : {media::kCodecH264, media::kCodecHevc}) {
        const AVCodec* encoder = find_encoder(codec);
        if (encoder == nullptr) continue;
        entries.push_back(fnd::dictionary_from(
            {{g_keys[9], fnd::number_integer(codec)},
             {g_keys[10], fnd::string_utf8(encoder->long_name != nullptr ? encoder->long_name : encoder->name)},
             {g_keys[11], fnd::number_bool(false)}}));
    }
#endif
    *out = fnd::new_array(entries);
    return kNoErr;
}

// ---- Properties, shared by both session kinds.

constexpr const char* kEncoderProperties[] = {
    "AverageBitRate",
    "MaxKeyFrameInterval",
    "MaxKeyFrameIntervalDuration",
    "RealTime",
    "AllowFrameReordering",
    "ProfileLevel",
    "ExpectedFrameRate",
    "DataRateLimits",
    "H264EntropyMode",
    "MaxFrameDelayCount",
    "PrioritizeEncodingSpeedOverQuality"};
constexpr const char* kDecoderProperties[] = {
    "RealTime", "ThreadCount", "FieldMode", "DeinterlaceMode", "MaxNumberOfFramesBeforeOutput"};

Session* any_session(Id object) {
    return fnd::is_kind(object, g_session_class) ? fnd::state<Session>(object) : nullptr;
}

bool settable(const Session& s, const std::string& key) {
    if (s.encoder)
        return std::find(std::begin(kEncoderProperties), std::end(kEncoderProperties), key) !=
               std::end(kEncoderProperties);
    return std::find(std::begin(kDecoderProperties), std::end(kDecoderProperties), key) != std::end(kDecoderProperties);
}

std::int32_t session_set_property(Id session, Id key, Id value) {
    Session* s = any_session(session);
    if (s == nullptr) return kInvalidSession;
    if (key == nullptr || !fnd::is_kind(key, fnd::g_classes.string)) return kParameter;
    const std::string name = fnd::utf8_of(key);
    if (!settable(*s, name)) return kPropertyNotSupported;
    std::lock_guard lock(s->mutex);
    if (const auto found = s->properties.find(name); found != s->properties.end()) {
        objc::release(found->second);
        s->properties.erase(found);
    }
    if (value != nullptr) s->properties[name] = objc::retain(value);
    return kNoErr;
}

std::int32_t session_copy_property(Id session, Id key, void*, Id* out) {
    Session* s = any_session(session);
    if (out != nullptr) *out = nullptr;
    if (s == nullptr) return kInvalidSession;
    if (key == nullptr || out == nullptr || !fnd::is_kind(key, fnd::g_classes.string)) return kParameter;
    const std::string name = fnd::utf8_of(key);
    if (name == (s->encoder ? "UsingHardwareAcceleratedVideoEncoder" : "UsingHardwareAcceleratedVideoDecoder")) {
        *out = objc::retain(fnd::number_bool(false));
        return kNoErr;
    }
    std::lock_guard lock(s->mutex);
    const auto found = s->properties.find(name);
    if (found == s->properties.end()) return settable(*s, name) ? kNoErr : kPropertyNotSupported;
    *out = objc::retain(found->second);
    return kNoErr;
}

}  // namespace

loader::HostLibrary make_videotoolbox() {
    define_classes();
    loader::HostLibrary library{std::string(kVideoToolboxInstallName)};
    define(library, "_VTDecompressionSessionCreate", &decoder_create);
    define(library, "_VTDecompressionSessionDecodeFrame", &decoder_decode);
    define(library, "_VTDecompressionSessionFinishDelayedFrames", &decoder_finish);
    define(library, "_VTDecompressionSessionWaitForAsynchronousFrames", &decoder_wait);
    define(library, "_VTDecompressionSessionInvalidate", &decoder_invalidate);
    define(library, "_VTDecompressionSessionCanAcceptFormatDescription", &decoder_accepts);
    define(library, "_VTIsHardwareDecodeSupported", &hardware_decode_supported);
    define(library, "_VTRegisterSupplementalVideoDecoderIfAvailable", &register_supplemental_decoder);
    define(library, "_VTCompressionSessionCreate", &encoder_create);
    define(library, "_VTCompressionSessionPrepareToEncodeFrames", &encoder_prepare);
    define(library, "_VTCompressionSessionEncodeFrame", &encoder_encode);
    define(library, "_VTCompressionSessionCompleteFrames", &encoder_complete);
    define(library, "_VTCompressionSessionInvalidate", &encoder_invalidate);
    define(library, "_VTCompressionSessionGetPixelBufferPool", &encoder_pool);
    define(library, "_VTCopyVideoEncoderList", &copy_encoder_list);
    define(library, "_VTSessionSetProperty", &session_set_property);
    define(library, "_VTSessionCopyProperty", &session_copy_property);
    for (int i = 0; i < 14; ++i) define(library, kKeySymbols[i], &g_keys[i]);
    return library;
}

}  // namespace nightcap::darwin
