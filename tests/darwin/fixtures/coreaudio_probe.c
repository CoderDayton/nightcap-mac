// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Drives CoreAudio and AudioToolbox the way the client's FMOD, WebRTC and
// AAC code does. Host headers are unavailable, so the types are declared here.

typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;
typedef long long s64;

int usleep(unsigned);
double sin(double);

#define FOURCC(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))

typedef struct {
    u32 selector, scope, element;
} Address;
typedef struct {
    double rate;
    u32 id, flags, bytes_per_packet, frames_per_packet, bytes_per_frame, channels, bits, reserved;
} Asbd;
typedef struct {
    u32 channels, size;
    void* data;
} Buffer;
typedef struct {
    u32 count;
    Buffer buffers[1];
} BufferList;
typedef struct {
    double sample_time;
    u64 host_time;
    double rate;
    u64 word_clock;
    unsigned char smpte[24];
    u32 flags, reserved;
} TimeStamp;
typedef struct {
    s64 offset;
    u32 variable_frames, size;
} PacketDesc;
typedef struct {
    u32 type, subtype, manufacturer, flags, mask;
} ComponentDesc;
typedef struct {
    u32 type, subtype, manufacturer;
} ClassDesc;
typedef s32 (*IoProc)(u32, const TimeStamp*, const BufferList*, const TimeStamp*, BufferList*, const TimeStamp*, void*);
typedef s32 (*RenderProc)(void*, u32*, const TimeStamp*, u32, u32, BufferList*);
typedef struct {
    RenderProc proc;
    void* ref;
} Callback;
typedef s32 (*InputProc)(void*, u32*, BufferList*, PacketDesc**, void*);

s32 AudioObjectGetPropertyData(u32, const Address*, u32, const void*, u32*, void*);
s32 AudioObjectGetPropertyDataSize(u32, const Address*, u32, const void*, u32*);
s32 AudioObjectSetPropertyData(u32, const Address*, u32, const void*, u32, const void*);
unsigned char AudioObjectHasProperty(u32, const Address*);
s32 AudioDeviceCreateIOProcID(u32, IoProc, void*, void**);
s32 AudioDeviceDestroyIOProcID(u32, void*);
s32 AudioDeviceStart(u32, void*);
s32 AudioDeviceStop(u32, void*);
void* AudioComponentFindNext(void*, const ComponentDesc*);
s32 AudioComponentInstanceNew(void*, void**);
s32 AudioComponentInstanceDispose(void*);
s32 AudioUnitInitialize(void*);
s32 AudioUnitSetProperty(void*, u32, u32, u32, const void*, u32);
s32 AudioUnitGetProperty(void*, u32, u32, u32, void*, u32*);
s32 AudioOutputUnitStart(void*);
s32 AudioOutputUnitStop(void*);
s32 AudioConverterNew(const Asbd*, const Asbd*, void**);
s32 AudioConverterNewSpecific(const Asbd*, const Asbd*, u32, const ClassDesc*, void**);
s32 AudioConverterDispose(void*);
s32 AudioConverterFillComplexBuffer(void*, InputProc, void*, u32*, BufferList*, PacketDesc*);
s32 AudioConverterGetPropertyInfo(void*, u32, u32*, unsigned char*);
s32 AudioConverterGetProperty(void*, u32, u32*, void*);
s32 AudioConverterSetProperty(void*, u32, u32, const void*);
s32 AudioFormatGetProperty(u32, u32, const void*, u32*, void*);

#define GLOB FOURCC('g', 'l', 'o', 'b')
#define OUTP FOURCC('o', 'u', 't', 'p')
#define INPT FOURCC('i', 'n', 'p', 't')
#define LPCM FOURCC('l', 'p', 'c', 'm')
#define AAC FOURCC('a', 'a', 'c', ' ')

static u32 u32_property(u32 object, u32 selector, u32 scope, s32* status) {
    Address a = {selector, scope, 0};
    u32 value = 0, size = 4;
    *status = AudioObjectGetPropertyData(object, &a, 0, 0, &size, &value);
    return value;
}

u32 probe_default_output(void) {
    s32 status;
    const u32 id = u32_property(1, FOURCC('d', 'O', 'u', 't'), GLOB, &status);
    return status == 0 ? id : 0;
}

// The checks FMOD and WebRTC make before they open a device: 0 when all pass, else the failing step.
int probe_device_queries(u32 device) {
    Address a = {FOURCC('d', 'e', 'v', '#'), GLOB, 0};
    u32 size = 0;
    if (AudioObjectGetPropertyDataSize(1, &a, 0, 0, &size) != 0 || size < 4 || size % 4 != 0) return 1;
    u32 ids[16] = {0};
    size = sizeof ids;
    if (AudioObjectGetPropertyData(1, &a, 0, 0, &size, ids) != 0) return 2;
    int found = 0;
    for (u32 i = 0; i < size / 4; ++i) found |= ids[i] == device;
    if (!found) return 3;
    for (int s = 0; s < 2; ++s) {
        a = (Address){FOURCC('s', 't', 'm', '#'), s ? OUTP : INPT, 0};
        if (AudioObjectGetPropertyDataSize(device, &a, 0, 0, &size) != 0) return 4;
    }
    a = (Address){FOURCC('s', 't', 'm', '#'), OUTP, 0};
    if (AudioObjectGetPropertyDataSize(device, &a, 0, 0, &size) != 0 || size != 4) return 5;
    Asbd format;
    a = (Address){FOURCC('s', 'f', 'm', 't'), OUTP, 0};
    size = sizeof format;
    if (AudioObjectGetPropertyData(device, &a, 0, 0, &size, &format) != 0 || size != 40) return 6;
    if (format.id != LPCM || format.flags != 9 || format.bits != 32 || format.channels == 0 ||
        format.bytes_per_frame != format.channels * 4)
        return 7;
    char name[128];
    a = (Address){FOURCC('n', 'a', 'm', 'e'), GLOB, 0};
    size = sizeof name;
    if (AudioObjectGetPropertyData(device, &a, 0, 0, &size, name) != 0 || name[0] == 0) return 8;
    a = (Address){FOURCC('m', 'a', 'k', 'r'), GLOB, 0};
    size = sizeof name;
    if (AudioObjectGetPropertyData(device, &a, 0, 0, &size, name) != 0) return 9;
    s32 status;
    if (u32_property(device, FOURCC('l', 'i', 'v', 'n'), GLOB, &status) != 1 || status != 0) return 10;
    u32 layout[8];
    a = (Address){FOURCC('s', 'r', 'n', 'd'), OUTP, 0};
    size = sizeof layout;
    if (AudioObjectGetPropertyData(device, &a, 0, 0, &size, layout) != 0 || (layout[0] & 0xffff) != format.channels)
        return 11;
    void* run_loop = 0;
    a = (Address){FOURCC('r', 'n', 'l', 'p'), GLOB, 0};
    if (AudioObjectSetPropertyData(1, &a, 0, 0, sizeof run_loop, &run_loop) != 0) return 12;
    a = (Address){FOURCC('z', 'z', 'z', 'z'), GLOB, 0};
    if (AudioObjectHasProperty(device, &a)) return 13;
    a = (Address){FOURCC('v', 'o', 'l', 'm'), OUTP, 0};
    float volume = 0.25f;
    if (AudioObjectSetPropertyData(device, &a, 0, 0, 4, &volume) != 0) return 14;
    volume = 0;
    size = 4;
    if (AudioObjectGetPropertyData(device, &a, 0, 0, &size, &volume) != 0 || volume != 0.25f) return 15;
    volume = 1;
    AudioObjectSetPropertyData(device, &a, 0, 0, 4, &volume);
    return 0;
}

// ---- IOProc: run until `stop_after` callbacks, then stop from inside the proc as WebRTC does.

static volatile int g_calls, g_stop_after, g_bad_buffer;
static void* g_proc_id;

static s32 io_proc(u32 device, const TimeStamp* now, const BufferList* in, const TimeStamp* in_time, BufferList* out,
                   const TimeStamp* out_time, void* data) {
    (void)now, (void)in, (void)in_time, (void)data;
    if (out == 0 || out->count != 1 || out->buffers[0].data == 0 || out->buffers[0].size == 0 ||
        out_time->host_time == 0)
        g_bad_buffer = 1;
    const int calls = __atomic_add_fetch(&g_calls, 1, __ATOMIC_SEQ_CST);
    if (calls == g_stop_after) AudioDeviceStop(device, g_proc_id);
    return 0;
}

int probe_ioproc(u32 device, int stop_inside) {
    g_calls = 0;
    g_bad_buffer = 0;
    g_stop_after = stop_inside ? 3 : -1;
    Address a = {FOURCC('b', 's', 'i', 'z'), OUTP, 0};
    u32 bytes = 256 * 8;
    if (AudioObjectSetPropertyData(device, &a, 0, 0, 4, &bytes) != 0) return -1;
    if (AudioDeviceCreateIOProcID(device, io_proc, 0, &g_proc_id) != 0) return -2;
    if (AudioDeviceStart(device, g_proc_id) != 0) return -3;
    for (int i = 0; i < 200 && g_calls < 3; ++i) usleep(10000);
    if (!stop_inside && AudioDeviceStop(device, g_proc_id) != 0) return -4;
    const int seen = g_calls;
    usleep(50000);
    if (g_calls > seen + 1) return -5;  // still running after the stop
    if (AudioDeviceDestroyIOProcID(device, g_proc_id) != 0) return -6;
    return g_bad_buffer ? -7 : seen;
}

// ---- AUHAL output, set up as FMOD does.

static volatile int g_renders, g_bad_render;

static s32 render(void* ref, u32* flags, const TimeStamp* time, u32 bus, u32 frames, BufferList* data) {
    (void)ref, (void)flags;
    if (bus != 0 || frames == 0 || data->buffers[0].size != frames * 8 || time->host_time == 0) g_bad_render = 1;
    float* samples = data->buffers[0].data;
    for (u32 i = 0; i < frames * 2; ++i) samples[i] = 0;
    __atomic_add_fetch(&g_renders, 1, __ATOMIC_SEQ_CST);
    return 0;
}

int probe_auhal(u32 device) {
    ComponentDesc wanted = {FOURCC('a', 'u', 'o', 'u'), FOURCC('a', 'h', 'a', 'l'), FOURCC('a', 'p', 'p', 'l'), 0, 0};
    void* component = AudioComponentFindNext(0, &wanted);
    if (component == 0 || AudioComponentFindNext(component, &wanted) != 0) return -1;
    void* unit = 0;
    if (AudioComponentInstanceNew(component, &unit) != 0) return -2;
    u32 on = 1, off = 0;
    if (AudioUnitSetProperty(unit, 2003, 2, 0, &on, 4) != 0 || AudioUnitSetProperty(unit, 2003, 1, 1, &off, 4) != 0)
        return -3;
    if (AudioUnitSetProperty(unit, 2000, 0, 0, &device, 4) != 0) return -4;
    Asbd device_format;
    u32 size = sizeof device_format;
    if (AudioUnitGetProperty(unit, 8, 2, 0, &device_format, &size) != 0 || device_format.id != LPCM) return -5;
    Asbd format = {device_format.rate, LPCM, 9, 8, 1, 8, 2, 32, 0};
    if (AudioUnitSetProperty(unit, 8, 1, 0, &format, sizeof format) != 0) return -6;
    Asbd bad = format;
    bad.flags |= 32;
    if (AudioUnitSetProperty(unit, 8, 1, 0, &bad, sizeof bad) == 0) return -7;
    u32 layout[8] = {0x650002};
    if (AudioUnitSetProperty(unit, 0x13, 1, 0, layout, sizeof layout) != 0) return -8;
    Callback callback = {render, 0};
    if (AudioUnitSetProperty(unit, 0x17, 1, 0, &callback, sizeof callback) != 0) return -9;
    if (AudioOutputUnitStart(unit) == 0) return -10;  // not initialized yet
    if (AudioUnitInitialize(unit) != 0) return -11;
    g_renders = 0;
    g_bad_render = 0;
    if (AudioOutputUnitStart(unit) != 0) return -12;
    for (int i = 0; i < 200 && g_renders < 3; ++i) usleep(10000);
    if (AudioOutputUnitStop(unit) != 0) return -13;
    const int seen = g_renders;
    if (AudioComponentInstanceDispose(unit) != 0) return -14;
    return g_bad_render ? -15 : seen;
}

u32 probe_default_input(void) {
    s32 status;
    const u32 id = u32_property(1, FOURCC('d', 'I', 'n', ' '), GLOB, &status);
    return status == 0 ? id : 0;
}

static volatile int g_inputs, g_bad_input;

static s32 input_proc(u32 device, const TimeStamp* now, const BufferList* in, const TimeStamp* in_time, BufferList* out,
                      const TimeStamp* out_time, void* data) {
    (void)device, (void)now, (void)out, (void)out_time, (void)data;
    if (in == 0 || in->count != 1 || in->buffers[0].data == 0 || in->buffers[0].size == 0 || in_time->host_time == 0)
        g_bad_input = 1;
    __atomic_add_fetch(&g_inputs, 1, __ATOMIC_SEQ_CST);
    return 0;
}

int probe_input_ioproc(u32 device) {
    g_inputs = 0;
    g_bad_input = 0;
    void* id = 0;
    if (AudioDeviceCreateIOProcID(device, input_proc, 0, &id) != 0) return -1;
    if (AudioDeviceStart(device, id) != 0) return -2;
    for (int i = 0; i < 200 && g_inputs < 3; ++i) usleep(10000);
    if (AudioDeviceStop(device, id) != 0 || AudioDeviceDestroyIOProcID(device, id) != 0) return -3;
    return g_bad_input ? -4 : g_inputs;
}

// AUHAL capture as WebRTC sets it up: the input callback pulls the samples with AudioUnitRender on bus 1.
s32 AudioUnitRender(void*, u32*, const TimeStamp*, u32, u32, BufferList*);
static void* g_capture_unit;
static volatile int g_captures, g_bad_capture;
static short g_captured[8192 * 2];

static s32 capture_callback(void* ref, u32* flags, const TimeStamp* time, u32 bus, u32 frames, BufferList* unused) {
    (void)ref, (void)unused;
    BufferList list = {1, {{2, sizeof g_captured, g_captured}}};
    if (bus != 1 || frames == 0 || AudioUnitRender(g_capture_unit, flags, time, 1, frames, &list) != 0 ||
        list.buffers[0].size != frames * 4) {
        g_bad_capture = 1;
    }
    __atomic_add_fetch(&g_captures, 1, __ATOMIC_SEQ_CST);
    return 0;
}

int probe_auhal_capture(u32 device) {
    ComponentDesc wanted = {FOURCC('a', 'u', 'o', 'u'), FOURCC('a', 'h', 'a', 'l'), FOURCC('a', 'p', 'p', 'l'), 0, 0};
    void* unit = 0;
    if (AudioComponentInstanceNew(AudioComponentFindNext(0, &wanted), &unit) != 0) return -1;
    g_capture_unit = unit;
    u32 on = 1, off = 0;
    if (AudioUnitSetProperty(unit, 2003, 1, 1, &on, 4) != 0 || AudioUnitSetProperty(unit, 2003, 2, 0, &off, 4) != 0)
        return -2;
    if (AudioUnitSetProperty(unit, 2000, 0, 0, &device, 4) != 0) return -3;
    Asbd format = {48000, LPCM, 12, 4, 1, 4, 2, 16, 0};
    if (AudioUnitSetProperty(unit, 8, 2, 1, &format, sizeof format) != 0) return -4;
    Callback callback = {capture_callback, 0};
    if (AudioUnitSetProperty(unit, 2005, 0, 0, &callback, sizeof callback) != 0) return -5;
    BufferList list = {1, {{2, sizeof g_captured, g_captured}}};
    if (AudioUnitRender(unit, 0, 0, 1, 512, &list) == 0) return -6;  // only inside the input callback
    if (AudioUnitInitialize(unit) != 0) return -7;
    g_captures = 0;
    g_bad_capture = 0;
    if (AudioOutputUnitStart(unit) != 0) return -8;
    for (int i = 0; i < 200 && g_captures < 3; ++i) usleep(10000);
    if (AudioOutputUnitStop(unit) != 0 || AudioComponentInstanceDispose(unit) != 0) return -9;
    return g_bad_capture ? -10 : g_captures;
}

// ---- AudioConverter.

typedef struct {
    short* samples;
    u32 frames, at, chunk, max_request;
    unsigned char* packets;
    PacketDesc* descs;
    u32 count, next;
    PacketDesc one;
} Source;

static s32 pcm_input(void* converter, u32* packets, BufferList* data, PacketDesc** descs, void* user) {
    (void)converter, (void)descs;
    Source* s = user;
    if (*packets > s->max_request) s->max_request = *packets;
    u32 n = *packets < s->chunk ? *packets : s->chunk;
    if (n > s->frames - s->at) n = s->frames - s->at;
    data->buffers[0].data = n ? s->samples + s->at * 2 : 0;
    data->buffers[0].size = n * 4;
    s->at += n;
    *packets = n;
    return 0;
}

static short g_pcm[48000 * 2];
static float g_out[48000];

static void fill_tone(void) {
    for (int i = 0; i < 48000; ++i)
        g_pcm[2 * i] = g_pcm[2 * i + 1] = (short)(8000 * sin(i * 2 * 3.14159265 * 440 / 48000));
}

// S16 48 kHz stereo to F32 44.1 kHz mono, in 512-frame pulls. Returns frames out, or a negative step.
int probe_pcm_convert(void) {
    fill_tone();
    Asbd in = {48000, LPCM, 12, 4, 1, 4, 2, 16, 0};
    Asbd out = {44100, LPCM, 9, 4, 1, 4, 1, 32, 0};
    void* c = 0;
    if (AudioConverterNew(&in, &out, &c) != 0) return -1;
    Source s = {g_pcm, 48000, 0, 4096, 0, 0, 0, 0, 0, {0, 0, 0}};
    int total = 0;
    for (;;) {
        u32 frames = 512;
        BufferList list = {1, {{1, 512 * 4, g_out}}};
        if (AudioConverterFillComplexBuffer(c, pcm_input, &s, &frames, &list, 0) != 0) return -2;
        if (frames == 0) break;
        total += (int)frames;
        if (total > 50000) return -3;
    }
    AudioConverterDispose(c);
    return s.max_request > 1024 ? -4 : total;
}

static unsigned char g_aac[64 * 1024];
static PacketDesc g_descs[128];

static s32 packet_input(void* converter, u32* packets, BufferList* data, PacketDesc** descs, void* user) {
    (void)converter;
    Source* s = user;
    if (s->next >= s->count) {
        *packets = 0;
        data->buffers[0].data = 0;
        data->buffers[0].size = 0;
        return 0;
    }
    s->one = s->descs[s->next];
    data->buffers[0].data = s->packets + s->one.offset;
    data->buffers[0].size = s->one.size;
    s->one.offset = 0;
    if (descs) *descs = &s->one;
    *packets = 1;
    s->next++;
    return 0;
}

// Encodes a second of tone to AAC, reads its cookie into an ASBD with 'fmti', decodes it back.
// Returns decoded frames times 100 plus 1 when the decoded audio has energy, or a negative step.
int probe_aac_roundtrip(void) {
    fill_tone();
    Asbd pcm = {48000, LPCM, 12, 4, 1, 4, 2, 16, 0};
    Asbd aac = {48000, AAC, 0, 0, 1024, 0, 2, 0, 0};
    ClassDesc encoder = {FOURCC('a', 'e', 'n', 'c'), AAC, FOURCC('a', 'p', 'p', 'l')};
    void* enc = 0;
    if (AudioConverterNewSpecific(&pcm, &aac, 1, &encoder, &enc) != 0) return -1;
    u32 rate = 96000;
    if (AudioConverterSetProperty(enc, FOURCC('b', 'r', 'a', 't'), 4, &rate) != 0) return -2;
    Source s = {g_pcm, 48000, 0, 1024, 0, 0, 0, 0, 0, {0, 0, 0}};
    u32 used = 0, count = 0;
    for (;;) {
        u32 packets = 8;
        BufferList list = {1, {{2, (u32)sizeof g_aac - used, g_aac + used}}};
        if (AudioConverterFillComplexBuffer(enc, pcm_input, &s, &packets, &list, g_descs + count) != 0) return -3;
        if (packets == 0) break;
        for (u32 i = 0; i < packets; ++i) g_descs[count + i].offset += used;
        used += list.buffers[0].size;
        count += packets;
        if (count > 120) return -4;
    }
    if (count < 40) return -5;
    u32 cookie_size = 0;
    if (AudioConverterGetPropertyInfo(enc, FOURCC('c', 'm', 'g', 'c'), &cookie_size, 0) != 0 || cookie_size == 0)
        return -6;
    unsigned char cookie[128];
    if (cookie_size > sizeof cookie ||
        AudioConverterGetProperty(enc, FOURCC('c', 'm', 'g', 'c'), &cookie_size, cookie) != 0)
        return -7;
    if (cookie[0] != 3) return -8;
    AudioConverterDispose(enc);

    Asbd info = {0, AAC, 0, 0, 0, 0, 0, 0, 0};
    u32 size = sizeof info;
    if (AudioFormatGetProperty(FOURCC('f', 'm', 't', 'i'), cookie_size, cookie, &size, &info) != 0) return -9;
    if (info.rate != 48000 || info.channels != 2 || info.frames_per_packet != 1024) return -10;
    Asbd out = {48000, LPCM, 12, 4, 1, 4, 2, 16, 0};
    void* dec = 0;
    if (AudioConverterNew(&info, &out, &dec) != 0) return -11;
    Source p = {0, 0, 0, 0, 0, g_aac, g_descs, count, 0, {0, 0, 0}};
    int total = 0;
    long long energy = 0;
    for (;;) {
        u32 frames = 2048;
        BufferList list = {1, {{2, 2048 * 4, g_pcm}}};
        if (AudioConverterFillComplexBuffer(dec, packet_input, &p, &frames, &list, 0) != 0) return -12;
        if (frames == 0) break;
        for (u32 i = 0; i < frames * 2; ++i) energy += g_pcm[i] < 0 ? -g_pcm[i] : g_pcm[i];
        total += (int)frames;
        if (total > 60000) return -13;
    }
    AudioConverterDispose(dec);
    return total * 100 + (energy > 1000000 ? 1 : 0);
}

int main(void) { return 0; }
