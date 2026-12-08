// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// AudioConverter and AudioFormatGetProperty: PCM to PCM through SDL's audio
// streams, AAC to and from PCM through libavcodec.

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "coreaudio_types.h"
#include "nightcap/loader/host_library.h"
#include "registry.h"

#ifdef NIGHTCAP_HAVE_SDL3
#include <SDL3/SDL_audio.h>
#endif

#ifdef NIGHTCAP_HAVE_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/log.h>
}
#endif

namespace nightcap::darwin {

namespace {

using ca::fourcc;

constexpr std::int32_t kNoErr = 0;
constexpr std::int32_t kParamError = -50;
constexpr std::int32_t kFormatNotSupported = static_cast<std::int32_t>(fourcc("fmt?"));
constexpr std::int32_t kPropertyNotSupported = static_cast<std::int32_t>(fourcc("prop"));
constexpr std::int32_t kBadPropertySize = static_cast<std::int32_t>(fourcc("!siz"));
constexpr std::int32_t kInvalidOutputSize = static_cast<std::int32_t>(fourcc("otsz"));
constexpr std::int32_t kUnspecified = static_cast<std::int32_t>(fourcc("what"));
constexpr std::int32_t kBadSpecifierSize = static_cast<std::int32_t>(fourcc("!spc"));

constexpr std::uint32_t kFormatHeAac = fourcc("aach");
constexpr std::uint32_t kPropBitRate = fourcc("brat");
constexpr std::uint32_t kPropCompressionCookie = fourcc("cmgc");
constexpr std::uint32_t kPropDecompressionCookie = fourcc("dmgc");
constexpr std::uint32_t kPropFormatInfo = fourcc("fmti");
constexpr std::uint32_t kEncoderClass = fourcc("aenc");

constexpr int kSampleRates[] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                22050, 16000, 12000, 11025, 8000,  7350};

// ---- MPEG-4 AudioSpecificConfig and the ES descriptor that carries it.

struct BitReader {
    const std::uint8_t* data;
    std::size_t size;
    std::size_t bit = 0;
    bool overrun = false;
    std::uint32_t read(int count) {
        std::uint32_t value = 0;
        for (int i = 0; i < count; ++i) {
            if (bit >= size * 8) {
                overrun = true;
                return 0;
            }
            value = value << 1 | ((data[bit / 8] >> (7 - bit % 8)) & 1u);
            ++bit;
        }
        return value;
    }
};

struct AudioConfig {
    int object_type = 2;
    int sample_rate = 0;  // the output rate, after SBR
    int channels = 0;
    bool sbr = false;
};

int read_rate(BitReader& bits) {
    const std::uint32_t index = bits.read(4);
    if (index == 15) return static_cast<int>(bits.read(24));
    return index < std::size(kSampleRates) ? kSampleRates[index] : 0;
}

int read_object_type(BitReader& bits) {
    const int type = static_cast<int>(bits.read(5));
    return type == 31 ? 32 + static_cast<int>(bits.read(6)) : type;
}

std::optional<AudioConfig> parse_audio_config(const std::uint8_t* data, std::size_t size) {
    BitReader bits{data, size};
    AudioConfig config;
    config.object_type = read_object_type(bits);
    config.sample_rate = read_rate(bits);
    const std::uint32_t channel_config = bits.read(4);
    config.channels = channel_config == 7 ? 8 : static_cast<int>(channel_config);
    if (config.object_type == 5 || config.object_type == 29) {
        config.sbr = true;
        config.sample_rate = read_rate(bits);
        config.object_type = read_object_type(bits);
    }
    if (bits.overrun || config.sample_rate <= 0 || config.channels <= 0) return std::nullopt;
    return config;
}

std::vector<std::uint8_t> make_audio_config(int object_type, int sample_rate, int channels) {
    std::uint32_t index = 15;
    for (std::uint32_t i = 0; i < std::size(kSampleRates); ++i) {
        if (kSampleRates[i] == sample_rate) index = i;
    }
    const std::uint32_t channel_config = channels == 8 ? 7 : static_cast<std::uint32_t>(std::clamp(channels, 1, 6));
    std::vector<std::uint8_t> out;
    std::uint64_t bits = 0;
    int count = 0;
    const auto put = [&](std::uint64_t value, int width) {
        bits = bits << width | value;
        count += width;
    };
    put(static_cast<std::uint64_t>(object_type), 5);
    put(index, 4);
    if (index == 15) put(static_cast<std::uint64_t>(sample_rate), 24);
    put(channel_config, 4);
    put(0, 3);  // GASpecificConfig: 1024-sample frames, no core coder, no extension
    const int pad = (8 - count % 8) % 8;
    put(0, pad);
    for (int shift = count - 8; shift >= 0; shift -= 8) out.push_back(static_cast<std::uint8_t>(bits >> shift));
    return out;
}

// Descriptor lengths may span up to four bytes, seven bits each.
bool read_descriptor(const std::uint8_t*& at, const std::uint8_t* end, std::uint8_t& tag, std::size_t& length) {
    if (at >= end) return false;
    tag = *at++;
    length = 0;
    for (int i = 0; i < 4; ++i) {
        if (at >= end) return false;
        const std::uint8_t byte = *at++;
        length = length << 7 | (byte & 0x7fu);
        if ((byte & 0x80u) == 0) break;
    }
    return length <= static_cast<std::size_t>(end - at);
}

// Finds the DecoderSpecificInfo (the AudioSpecificConfig) in an ES descriptor, with or without the esds version prefix.
std::optional<std::vector<std::uint8_t>> config_from_cookie(const std::uint8_t* data, std::size_t size) {
    if (data == nullptr || size == 0) return std::nullopt;
    if (data[0] != 3 && size > 4 && data[4] == 3) data += 4, size -= 4;
    const std::uint8_t* at = data;
    const std::uint8_t* end = data + size;
    std::uint8_t tag = 0;
    std::size_t length = 0;
    if (!read_descriptor(at, end, tag, length) || tag != 3 || length < 3) return std::nullopt;
    end = at + length;
    const std::uint8_t flags = at[2];
    at += 3;
    if ((flags & 0x80u) != 0) at += 2;
    if ((flags & 0x40u) != 0) {
        if (at >= end) return std::nullopt;
        at += 1 + *at;
    }
    if ((flags & 0x20u) != 0) at += 2;
    if (at > end || !read_descriptor(at, end, tag, length) || tag != 4 || length < 13) return std::nullopt;
    const std::uint8_t* config_end = at + length;
    at += 13;
    if (!read_descriptor(at, config_end, tag, length) || tag != 5) return std::nullopt;
    return std::vector<std::uint8_t>(at, at + length);
}

void put_descriptor(std::vector<std::uint8_t>& out, std::uint8_t tag, const std::vector<std::uint8_t>& body) {
    out.push_back(tag);
    const auto n = body.size();
    out.insert(out.end(),
               {static_cast<std::uint8_t>(0x80 | (n >> 21 & 0x7f)), static_cast<std::uint8_t>(0x80 | (n >> 14 & 0x7f)),
                static_cast<std::uint8_t>(0x80 | (n >> 7 & 0x7f)), static_cast<std::uint8_t>(n & 0x7f)});
    out.insert(out.end(), body.begin(), body.end());
}

std::vector<std::uint8_t> cookie_for(const std::vector<std::uint8_t>& audio_config, std::uint32_t bit_rate) {
    std::vector<std::uint8_t> specific;
    put_descriptor(specific, 5, audio_config);
    std::vector<std::uint8_t> decoder = {0x40, 0x15, 0, 0x18, 0};  // MPEG-4 audio, audio stream, 6 KiB buffer
    for (const std::uint32_t rate : {bit_rate, bit_rate}) {
        for (int shift = 24; shift >= 0; shift -= 8) decoder.push_back(static_cast<std::uint8_t>(rate >> shift));
    }
    decoder.insert(decoder.end(), specific.begin(), specific.end());
    std::vector<std::uint8_t> es = {0, 0, 0};
    put_descriptor(es, 4, decoder);
    put_descriptor(es, 6, {2});
    std::vector<std::uint8_t> out;
    put_descriptor(out, 3, es);
    return out;
}

std::int32_t format_info(const ca::Asbd& in, const std::uint8_t* cookie, std::size_t cookie_size, ca::Asbd& out) {
    out = in;
    if (in.format_id == ca::kFormatLinearPcm) {
        if (in.channels == 0 || in.bits_per_channel == 0) return kFormatNotSupported;
        const std::uint32_t bytes = (in.bits_per_channel + 7) / 8;
        const bool planar = (in.format_flags & ca::kFlagNonInterleaved) != 0;
        out.frames_per_packet = 1;
        out.bytes_per_frame = planar ? bytes : bytes * in.channels;
        out.bytes_per_packet = out.bytes_per_frame;
        return kNoErr;
    }
    if (in.format_id != ca::kFormatAac && in.format_id != kFormatHeAac) return kFormatNotSupported;
    if (cookie == nullptr || cookie_size == 0) {
        out.frames_per_packet = in.format_id == kFormatHeAac ? 2048 : 1024;
        return kNoErr;
    }
    const auto config_bytes = config_from_cookie(cookie, cookie_size);
    if (!config_bytes) return kFormatNotSupported;
    const auto config = parse_audio_config(config_bytes->data(), config_bytes->size());
    if (!config) return kFormatNotSupported;
    out = {};
    out.sample_rate = config->sample_rate;
    out.format_id = config->sbr ? kFormatHeAac : ca::kFormatAac;
    out.format_flags = static_cast<std::uint32_t>(config->object_type);
    out.frames_per_packet = config->sbr ? 2048 : 1024;
    out.channels = static_cast<std::uint32_t>(config->channels);
    return kNoErr;
}

using InputProc = std::int32_t (*)(void* converter, std::uint32_t* packets, ca::AudioBufferList* data,
                                   ca::PacketDescription** descriptions, void* user);

enum class Kind { kPcm, kDecode, kEncode };

bool is_pcm(const ca::Asbd& f) { return f.format_id == ca::kFormatLinearPcm; }
bool is_aac(const ca::Asbd& f) { return f.format_id == ca::kFormatAac || f.format_id == kFormatHeAac; }

#ifdef NIGHTCAP_HAVE_SDL3
bool sdl_spec(const ca::Asbd& f, SDL_AudioSpec& spec) {
    if (!is_pcm(f) || f.channels == 0 || f.channels > 8 || !(f.sample_rate > 0) || f.frames_per_packet != 1)
        return false;
    if (f.channels > 1 && (f.format_flags & ca::kFlagNonInterleaved) != 0) return false;
    const bool big = (f.format_flags & ca::kFlagBigEndian) != 0;
    const bool is_float = (f.format_flags & ca::kFlagFloat) != 0;
    const bool is_signed = (f.format_flags & ca::kFlagSignedInteger) != 0;
    SDL_AudioFormat format = SDL_AUDIO_UNKNOWN;
    if (is_float && f.bits_per_channel == 32)
        format = big ? SDL_AUDIO_F32BE : SDL_AUDIO_F32LE;
    else if (!is_float && f.bits_per_channel == 32)
        format = is_signed ? (big ? SDL_AUDIO_S32BE : SDL_AUDIO_S32LE) : SDL_AUDIO_UNKNOWN;
    else if (!is_float && f.bits_per_channel == 16)
        format = is_signed ? (big ? SDL_AUDIO_S16BE : SDL_AUDIO_S16LE) : SDL_AUDIO_UNKNOWN;
    else if (!is_float && f.bits_per_channel == 8)
        format = is_signed ? SDL_AUDIO_S8 : SDL_AUDIO_U8;
    if (format == SDL_AUDIO_UNKNOWN) return false;
    if (f.bytes_per_frame != f.bits_per_channel / 8 * f.channels || f.bytes_per_packet != f.bytes_per_frame)
        return false;
    spec = {format, static_cast<int>(f.channels), static_cast<int>(f.sample_rate)};
    return true;
}
#endif

struct Converter {
    Kind kind = Kind::kPcm;
    ca::Asbd in{};
    ca::Asbd out{};
    std::uint32_t bit_rate = 0;
    std::vector<std::uint8_t> cookie;
    bool input_ended = false;
    std::mutex mutex;
#ifdef NIGHTCAP_HAVE_SDL3
    SDL_AudioStream* stream =
        nullptr;                 // PCM: in to out. Decode: decoded float to out. Encode: in to the encoder's float.
    int stream_frame_bytes = 0;  // bytes per frame on the stream's output side
#endif
#ifdef NIGHTCAP_HAVE_FFMPEG
    AVCodecContext* codec = nullptr;
    AVPacket* packet = nullptr;
    AVFrame* frame = nullptr;
    bool packet_pending = false;
    bool flush_sent = false;
    std::int64_t next_pts = 0;
    int decoded_rate = 0, decoded_channels = 0;
#endif

    ~Converter() {
#ifdef NIGHTCAP_HAVE_SDL3
        if (stream != nullptr) SDL_DestroyAudioStream(stream);
#endif
#ifdef NIGHTCAP_HAVE_FFMPEG
        close_codec();
#endif
    }

#ifdef NIGHTCAP_HAVE_FFMPEG
    void close_codec() {
        avcodec_free_context(&codec);
        av_packet_free(&packet);
        av_frame_free(&frame);
        packet_pending = false;
        flush_sent = false;
        next_pts = 0;
    }
#endif
};

std::mutex g_converters_mutex;
std::vector<std::unique_ptr<Converter>> g_converters;

Converter* converter_for(void* handle) {
    std::lock_guard lock(g_converters_mutex);
    for (const auto& c : g_converters) {
        if (c.get() == handle) return c.get();
    }
    return nullptr;
}

#ifdef NIGHTCAP_HAVE_FFMPEG
void set_layout(AVCodecContext* codec, int channels) {
    av_channel_layout_uninit(&codec->ch_layout);
    av_channel_layout_default(&codec->ch_layout, channels);
}

bool open_decoder(Converter& c) {
    const AVCodec* aac = avcodec_find_decoder(AV_CODEC_ID_AAC);
    if (aac == nullptr) return false;
    c.codec = avcodec_alloc_context3(aac);
    c.packet = av_packet_alloc();
    c.frame = av_frame_alloc();
    if (c.codec == nullptr || c.packet == nullptr || c.frame == nullptr) return false;
    std::vector<std::uint8_t> config;
    if (!c.cookie.empty()) {
        if (auto found = config_from_cookie(c.cookie.data(), c.cookie.size())) config = std::move(*found);
    }
    if (config.empty()) {
        const int type = c.in.format_flags >= 1 && c.in.format_flags <= 4 ? static_cast<int>(c.in.format_flags) : 2;
        const int rate = static_cast<int>(c.in.sample_rate) / (c.in.format_id == kFormatHeAac ? 2 : 1);
        config = make_audio_config(type, rate, static_cast<int>(c.in.channels));
    }
    c.codec->extradata = static_cast<std::uint8_t*>(av_mallocz(config.size() + AV_INPUT_BUFFER_PADDING_SIZE));
    if (c.codec->extradata == nullptr) return false;
    std::memcpy(c.codec->extradata, config.data(), config.size());
    c.codec->extradata_size = static_cast<int>(config.size());
    c.codec->sample_rate = static_cast<int>(c.in.sample_rate);
    set_layout(c.codec, static_cast<int>(c.in.channels));
    return avcodec_open2(c.codec, aac, nullptr) == 0;
}

bool open_encoder(Converter& c) {
    const AVCodec* aac = avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (aac == nullptr) return false;
    c.codec = avcodec_alloc_context3(aac);
    c.packet = av_packet_alloc();
    c.frame = av_frame_alloc();
    if (c.codec == nullptr || c.packet == nullptr || c.frame == nullptr) return false;
    c.codec->sample_fmt = AV_SAMPLE_FMT_FLTP;
    c.codec->sample_rate = static_cast<int>(c.out.sample_rate);
    set_layout(c.codec, static_cast<int>(c.out.channels));
    c.codec->bit_rate = c.bit_rate != 0 ? c.bit_rate : 128000;
    c.codec->profile = AV_PROFILE_AAC_LOW;
    c.codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    return avcodec_open2(c.codec, aac, nullptr) == 0 && c.codec->extradata_size > 0;
}
#endif

#ifdef NIGHTCAP_HAVE_SDL3
// Pulls PCM from the client until the stream can give `needed` bytes. Requests stay at or under 1024 frames, which
// WebRTC's input procs rely on (they hold 5760 bytes).
std::int32_t feed_pcm(Converter& c, InputProc proc, void* user, int needed) {
    const std::uint32_t in_frame = c.in.bytes_per_frame;
    while (!c.input_ended) {
        const int available = SDL_GetAudioStreamAvailable(c.stream);
        if (available < 0) return kUnspecified;
        if (available >= needed) break;
        const double missing_frames = static_cast<double>(needed - available) / c.stream_frame_bytes;
        const double ratio = c.in.sample_rate / c.out.sample_rate;
        auto frames = static_cast<std::uint32_t>(std::clamp(missing_frames * ratio + 1.0, 1.0, 1024.0));
        ca::AudioBufferList list{1, {{c.in.channels, frames * in_frame, nullptr}}};
        ca::PacketDescription* descriptions = nullptr;
        const std::int32_t status = proc(&c, &frames, &list, &descriptions, user);
        if (status != kNoErr) return status;
        if (frames == 0 || list.buffers[0].data == nullptr) {
            c.input_ended = true;
            SDL_FlushAudioStream(c.stream);
            break;
        }
        const std::uint32_t bytes = std::min(frames * in_frame, list.buffers[0].size);
        if (!SDL_PutAudioStreamData(c.stream, list.buffers[0].data, static_cast<int>(bytes))) return kUnspecified;
    }
    return kNoErr;
}

std::int32_t fill_pcm(Converter& c, InputProc proc, void* user, std::uint32_t* packets, ca::AudioBufferList* out) {
    const std::uint32_t frame = c.out.bytes_per_frame;
    const std::uint32_t capacity = std::min(*packets, out->buffers[0].size / frame);
    const std::int32_t status = feed_pcm(c, proc, user, static_cast<int>(capacity * frame));
    const int got = SDL_GetAudioStreamData(c.stream, out->buffers[0].data, static_cast<int>(capacity * frame));
    const std::uint32_t frames = got > 0 ? static_cast<std::uint32_t>(got) / frame : 0;
    *packets = frames;
    out->buffers[0].size = frames * frame;
    return status;
}
#endif

#ifdef NIGHTCAP_HAVE_FFMPEG
// Decoded frames are planar float; the stream turns them into the client's format.
bool take_decoded(Converter& c) {
    for (;;) {
        const int result = avcodec_receive_frame(c.codec, c.frame);
        if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) return true;
        if (result < 0) return false;
        const int channels = c.frame->ch_layout.nb_channels;
        if (c.frame->format != AV_SAMPLE_FMT_FLTP || channels <= 0 || channels > 8) return false;
        if (c.frame->sample_rate != c.decoded_rate || channels != c.decoded_channels) {
            const SDL_AudioSpec from{SDL_AUDIO_F32, channels, c.frame->sample_rate};
            if (!SDL_SetAudioStreamFormat(c.stream, &from, nullptr)) return false;
            c.decoded_rate = c.frame->sample_rate;
            c.decoded_channels = channels;
        }
        std::vector<float> interleaved(static_cast<std::size_t>(c.frame->nb_samples) *
                                       static_cast<std::size_t>(channels));
        for (int s = 0; s < c.frame->nb_samples; ++s) {
            for (int ch = 0; ch < channels; ++ch) {
                interleaved[static_cast<std::size_t>(s * channels + ch)] =
                    reinterpret_cast<const float*>(c.frame->extended_data[ch])[s];
            }
        }
        if (!SDL_PutAudioStreamData(c.stream, interleaved.data(), static_cast<int>(interleaved.size() * sizeof(float))))
            return false;
        av_frame_unref(c.frame);
    }
}

std::int32_t fill_decode(Converter& c, InputProc proc, void* user, std::uint32_t* packets, ca::AudioBufferList* out) {
    const std::uint32_t frame = c.out.bytes_per_frame;
    const std::uint32_t capacity = std::min(*packets, out->buffers[0].size / frame);
    const int needed = static_cast<int>(capacity * frame);
    std::int32_t status = kNoErr;
    while (!c.input_ended && SDL_GetAudioStreamAvailable(c.stream) < needed) {
        std::uint32_t count = 1;
        ca::AudioBufferList list{1, {{c.in.channels, 0, nullptr}}};
        ca::PacketDescription* descriptions = nullptr;
        status = proc(&c, &count, &list, &descriptions, user);
        if (status != kNoErr) break;
        if (count == 0 || list.buffers[0].data == nullptr) {
            avcodec_send_packet(c.codec, nullptr);
            if (!take_decoded(c)) return kUnspecified;
            c.input_ended = true;
            SDL_FlushAudioStream(c.stream);
            break;
        }
        const std::uint32_t size = descriptions != nullptr ? descriptions[0].data_byte_size : list.buffers[0].size;
        const std::int64_t offset = descriptions != nullptr ? descriptions[0].start_offset : 0;
        if (offset < 0 || static_cast<std::uint64_t>(offset) + size > list.buffers[0].size || size == 0)
            return kParamError;
        if (av_new_packet(c.packet, static_cast<int>(size)) != 0) return kUnspecified;
        std::memcpy(c.packet->data, static_cast<const std::uint8_t*>(list.buffers[0].data) + offset, size);
        const int sent = avcodec_send_packet(c.codec, c.packet);
        av_packet_unref(c.packet);
        if (sent < 0 && sent != AVERROR_INVALIDDATA) return kUnspecified;
        if (!take_decoded(c)) return kUnspecified;
    }
    const int got = SDL_GetAudioStreamData(c.stream, out->buffers[0].data, needed);
    const std::uint32_t frames = got > 0 ? static_cast<std::uint32_t>(got) / frame : 0;
    *packets = frames;
    out->buffers[0].size = frames * frame;
    return status;
}

std::int32_t fill_encode(Converter& c, InputProc proc, void* user, std::uint32_t* packets, ca::AudioBufferList* out,
                         ca::PacketDescription* descriptions) {
    if (descriptions == nullptr) return kParamError;
    const int channels = static_cast<int>(c.out.channels);
    const int frame_bytes = channels * static_cast<int>(sizeof(float));
    const int frame_size = c.codec->frame_size > 0 ? c.codec->frame_size : 1024;
    auto* data = static_cast<std::uint8_t*>(out->buffers[0].data);
    const std::uint32_t capacity = out->buffers[0].size;
    std::uint32_t used = 0, produced = 0;
    std::int32_t status = kNoErr;
    while (produced < *packets) {
        if (!c.packet_pending) {
            const int result = avcodec_receive_packet(c.codec, c.packet);
            if (result == AVERROR_EOF) break;
            if (result == 0)
                c.packet_pending = true;
            else if (result != AVERROR(EAGAIN))
                return kUnspecified;
        }
        if (c.packet_pending) {
            const auto size = static_cast<std::uint32_t>(c.packet->size);
            if (used + size > capacity) {
                if (produced == 0) return kInvalidOutputSize;
                break;
            }
            std::memcpy(data + used, c.packet->data, size);
            descriptions[produced] = {used, 0, size};
            used += size;
            ++produced;
            av_packet_unref(c.packet);
            c.packet_pending = false;
            continue;
        }
        if (c.flush_sent) break;
        status = feed_pcm(c, proc, user, frame_size * frame_bytes);
        if (status != kNoErr) break;
        const int available = std::min(SDL_GetAudioStreamAvailable(c.stream), frame_size * frame_bytes) / frame_bytes;
        if (available <= 0) {
            if (!c.input_ended) break;
            avcodec_send_frame(c.codec, nullptr);
            c.flush_sent = true;
            continue;
        }
        std::vector<float> interleaved(static_cast<std::size_t>(available * channels));
        SDL_GetAudioStreamData(c.stream, interleaved.data(), available * frame_bytes);
        c.frame->nb_samples = available;
        c.frame->format = AV_SAMPLE_FMT_FLTP;
        c.frame->sample_rate = c.codec->sample_rate;
        if (av_channel_layout_copy(&c.frame->ch_layout, &c.codec->ch_layout) != 0 ||
            av_frame_get_buffer(c.frame, 0) != 0)
            return kUnspecified;
        for (int s = 0; s < available; ++s) {
            for (int ch = 0; ch < channels; ++ch) {
                reinterpret_cast<float*>(c.frame->extended_data[ch])[s] =
                    interleaved[static_cast<std::size_t>(s * channels + ch)];
            }
        }
        c.frame->pts = c.next_pts;
        c.next_pts += available;
        const int sent = avcodec_send_frame(c.codec, c.frame);
        av_frame_unref(c.frame);
        if (sent < 0) return kUnspecified;
    }
    *packets = produced;
    out->buffers[0].size = used;
    return status;
}
#endif

// ---- The API.

std::int32_t create(const ca::Asbd* in, const ca::Asbd* out, void** handle, bool encoder_requested) {
    if (in == nullptr || out == nullptr || handle == nullptr) return kParamError;
    auto c = std::make_unique<Converter>();
    c->in = *in;
    c->out = *out;
    if (is_pcm(*in) && is_pcm(*out) && !encoder_requested)
        c->kind = Kind::kPcm;
    else if (is_aac(*in) && is_pcm(*out))
        c->kind = Kind::kDecode;
    else if (is_pcm(*in) && is_aac(*out))
        c->kind = Kind::kEncode;
    else
        return kFormatNotSupported;
#ifdef NIGHTCAP_HAVE_SDL3
    SDL_AudioSpec from{}, to{};
    if (c->kind != Kind::kDecode && !sdl_spec(*in, from)) return kFormatNotSupported;
    if (c->kind != Kind::kEncode && !sdl_spec(*out, to)) return kFormatNotSupported;
    if (c->kind == Kind::kDecode)
        from = {
            SDL_AUDIO_F32, static_cast<int>(std::clamp<std::uint32_t>(in->channels, 1, 8)),
            static_cast<int>(in->sample_rate)};
    if (c->kind == Kind::kEncode) {
        if (out->channels == 0 || out->channels > 8 || !(out->sample_rate > 0)) return kFormatNotSupported;
        to = {SDL_AUDIO_F32, static_cast<int>(out->channels), static_cast<int>(out->sample_rate)};
    }
    c->stream = SDL_CreateAudioStream(&from, &to);
    if (c->stream == nullptr) return kUnspecified;
    c->stream_frame_bytes = c->kind == Kind::kEncode ? to.channels * static_cast<int>(sizeof(float))
                                                     : static_cast<int>(out->bytes_per_frame);
#ifdef NIGHTCAP_HAVE_FFMPEG
    if (c->kind == Kind::kDecode) {
        if (in->channels == 0 || in->channels > 8 || !(in->sample_rate > 0)) return kFormatNotSupported;
        c->decoded_rate = from.freq;
        c->decoded_channels = from.channels;
    }
    if (c->kind == Kind::kEncode) c->out.frames_per_packet = 1024;
#else
    if (c->kind != Kind::kPcm) return kFormatNotSupported;
#endif
    std::lock_guard lock(g_converters_mutex);
    *handle = c.get();
    g_converters.push_back(std::move(c));
    return kNoErr;
#else
    return kFormatNotSupported;
#endif
}

std::int32_t converter_new(const ca::Asbd* in, const ca::Asbd* out, void** handle) {
    return create(in, out, handle, false);
}

struct ClassDescription {
    std::uint32_t type;
    std::uint32_t subtype;
    std::uint32_t manufacturer;
};

std::int32_t converter_new_specific(const ca::Asbd* in, const ca::Asbd* out, std::uint32_t count,
                                    const ClassDescription* classes, void** handle) {
    if (count > 0 && classes == nullptr) return kParamError;
    for (std::uint32_t i = 0; i < count; ++i) {
        const bool usable = (classes[i].type == kEncoderClass || classes[i].type == fourcc("adec")) &&
                            (classes[i].subtype == ca::kFormatAac || classes[i].subtype == ca::kFormatLinearPcm);
        if (!usable) return kFormatNotSupported;
    }
    return create(in, out, handle, out != nullptr && is_aac(*out));
}

std::int32_t converter_dispose(void* handle) {
    std::lock_guard lock(g_converters_mutex);
    const auto found =
        std::find_if(g_converters.begin(), g_converters.end(), [handle](const auto& c) { return c.get() == handle; });
    if (found == g_converters.end()) return kParamError;
    g_converters.erase(found);
    return kNoErr;
}

std::int32_t converter_reset(void* handle) {
    Converter* c = converter_for(handle);
    if (c == nullptr) return kParamError;
    std::lock_guard lock(c->mutex);
    c->input_ended = false;
#ifdef NIGHTCAP_HAVE_SDL3
    SDL_ClearAudioStream(c->stream);
#endif
#ifdef NIGHTCAP_HAVE_FFMPEG
    if (c->kind == Kind::kDecode && c->codec != nullptr) avcodec_flush_buffers(c->codec);
    if (c->kind == Kind::kEncode && c->codec != nullptr)
        c->close_codec();  // libavcodec's AAC encoder cannot flush; it reopens on the next fill
#endif
    return kNoErr;
}

#ifdef NIGHTCAP_HAVE_FFMPEG
bool ensure_codec(Converter& c) {
    if (c.codec != nullptr) return true;
    static std::once_flag quiet;
    std::call_once(quiet, [] { av_log_set_level(AV_LOG_ERROR); });
    const bool opened = c.kind == Kind::kDecode ? open_decoder(c) : open_encoder(c);
    if (!opened) {
        std::fprintf(stderr, "[nightcap] AudioConverter: libavcodec's AAC %s did not open\n",
                     c.kind == Kind::kDecode ? "decoder" : "encoder");
        c.close_codec();
    }
    return opened;
}
#endif

std::int32_t converter_fill(void* handle, InputProc proc, void* user, std::uint32_t* packets, ca::AudioBufferList* out,
                            ca::PacketDescription* descriptions) {
    Converter* c = converter_for(handle);
    if (c == nullptr || proc == nullptr || packets == nullptr || out == nullptr || out->count < 1 ||
        out->buffers[0].data == nullptr)
        return kParamError;
    std::lock_guard lock(c->mutex);
#ifdef NIGHTCAP_HAVE_SDL3
    if (c->kind == Kind::kPcm) return fill_pcm(*c, proc, user, packets, out);
#ifdef NIGHTCAP_HAVE_FFMPEG
    if (!ensure_codec(*c)) return kFormatNotSupported;
    return c->kind == Kind::kDecode ? fill_decode(*c, proc, user, packets, out)
                                    : fill_encode(*c, proc, user, packets, out, descriptions);
#endif
#endif
    (void)user, (void)descriptions;
    return kFormatNotSupported;
}

std::vector<std::uint8_t> property_bytes(Converter& c, std::uint32_t id, std::int32_t& status) {
    status = kNoErr;
    if (id == kPropBitRate) {
        std::vector<std::uint8_t> out(4);
        const std::uint32_t rate = c.bit_rate != 0 ? c.bit_rate : 128000;
        std::memcpy(out.data(), &rate, 4);
        return out;
    }
    if (id == kPropCompressionCookie && c.kind == Kind::kEncode) {
#ifdef NIGHTCAP_HAVE_FFMPEG
        if (!ensure_codec(c)) {
            status = kUnspecified;
            return {};
        }
        return cookie_for(std::vector<std::uint8_t>(c.codec->extradata, c.codec->extradata + c.codec->extradata_size),
                          static_cast<std::uint32_t>(c.codec->bit_rate));
#endif
    }
    if (id == kPropDecompressionCookie && c.kind == Kind::kDecode) return c.cookie;
    status = kPropertyNotSupported;
    return {};
}

std::int32_t converter_get_info(void* handle, std::uint32_t id, std::uint32_t* size, unsigned char* writable) {
    Converter* c = converter_for(handle);
    if (c == nullptr) return kParamError;
    std::lock_guard lock(c->mutex);
    std::int32_t status = kNoErr;
    const std::vector<std::uint8_t> value = property_bytes(*c, id, status);
    if (status != kNoErr) return status;
    if (size != nullptr) *size = static_cast<std::uint32_t>(value.size());
    if (writable != nullptr) *writable = id == kPropBitRate || id == kPropDecompressionCookie;
    return kNoErr;
}

std::int32_t converter_get(void* handle, std::uint32_t id, std::uint32_t* size, void* data) {
    Converter* c = converter_for(handle);
    if (c == nullptr || size == nullptr || data == nullptr) return kParamError;
    std::lock_guard lock(c->mutex);
    std::int32_t status = kNoErr;
    const std::vector<std::uint8_t> value = property_bytes(*c, id, status);
    if (status != kNoErr) return status;
    if (*size < value.size()) return kBadPropertySize;
    std::memcpy(data, value.data(), value.size());
    *size = static_cast<std::uint32_t>(value.size());
    return kNoErr;
}

std::int32_t converter_set(void* handle, std::uint32_t id, std::uint32_t size, const void* data) {
    Converter* c = converter_for(handle);
    if (c == nullptr || data == nullptr) return kParamError;
    std::lock_guard lock(c->mutex);
    if (id == kPropBitRate && c->kind == Kind::kEncode) {
        if (size != 4) return kBadPropertySize;
        std::memcpy(&c->bit_rate, data, 4);
#ifdef NIGHTCAP_HAVE_FFMPEG
        if (c->codec != nullptr && c->next_pts == 0) c->close_codec();  // not yet encoding: reopen at the new rate
#endif
        return kNoErr;
    }
    if (id == kPropDecompressionCookie && c->kind == Kind::kDecode) {
        c->cookie.assign(static_cast<const std::uint8_t*>(data), static_cast<const std::uint8_t*>(data) + size);
#ifdef NIGHTCAP_HAVE_FFMPEG
        c->close_codec();
#endif
        return kNoErr;
    }
    return kPropertyNotSupported;
}

std::int32_t format_get_property(std::uint32_t id, std::uint32_t specifier_size, const void* specifier,
                                 std::uint32_t* size, void* data) {
    if (id != kPropFormatInfo) return kPropertyNotSupported;
    if (size == nullptr || data == nullptr) return kParamError;
    if (*size < sizeof(ca::Asbd)) return kBadPropertySize;
    if (specifier_size > 0 && specifier == nullptr) return kBadSpecifierSize;
    ca::Asbd in{};
    std::memcpy(&in, data, sizeof in);
    ca::Asbd out{};
    const std::int32_t status = format_info(in, static_cast<const std::uint8_t*>(specifier), specifier_size, out);
    if (status != kNoErr) return status;
    std::memcpy(data, &out, sizeof out);
    *size = sizeof out;
    return kNoErr;
}

}  // namespace

void register_audioconverter(loader::HostLibrary& library) {
    define(library, "_AudioConverterNew", &converter_new);
    define(library, "_AudioConverterNewSpecific", &converter_new_specific);
    define(library, "_AudioConverterDispose", &converter_dispose);
    define(library, "_AudioConverterReset", &converter_reset);
    define(library, "_AudioConverterFillComplexBuffer", &converter_fill);
    define(library, "_AudioConverterGetPropertyInfo", &converter_get_info);
    define(library, "_AudioConverterGetProperty", &converter_get);
    define(library, "_AudioConverterSetProperty", &converter_set);
    define(library, "_AudioFormatGetProperty", &format_get_property);
}

}  // namespace nightcap::darwin
