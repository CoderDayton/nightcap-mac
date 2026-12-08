// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Drives CoreMedia, CoreVideo and VideoToolbox the way a WebRTC-style codec
// wrapper does. Host headers are unavailable, so the types are declared here.

typedef unsigned int u32;
typedef int s32;
typedef unsigned char u8;
typedef unsigned long size_t;
typedef long long s64;
typedef const void* Ref;

typedef struct {
    s64 value;
    s32 timescale;
    u32 flags;
    s64 epoch;
} CMTime;
typedef struct {
    CMTime duration, pts, dts;
} Timing;
typedef struct {
    s32 width, height;
} Dimensions;
typedef struct {
    double width, height;
} Size;
typedef void (*DecodeCallback)(void*, void*, s32, u32, Ref, CMTime, CMTime);
typedef struct {
    DecodeCallback callback;
    void* refcon;
} CallbackRecord;
typedef void (*EncodeCallback)(void*, void*, s32, u32, Ref);

void* memcpy(void*, const void*, size_t);
void* malloc(size_t);
void free(void*);

extern const CMTime kCMTimeInvalid;
extern Ref kCFAllocatorNull, kCFBooleanTrue, kCFBooleanFalse;
extern Ref kCMSampleAttachmentKey_NotSync, kCVPixelBufferPixelFormatTypeKey;
extern const void* kCFTypeDictionaryKeyCallBacks;
extern const void* kCFTypeDictionaryValueCallBacks;

typedef struct {
    long version;
    void* info;
    void *retain, *release, *describe;
    void* (*allocate)(long, unsigned long, void*);
    void* reallocate;
    void (*deallocate)(void*, void*);
    void* preferred_size;
} AllocatorContext;
Ref CFAllocatorCreate(Ref, const AllocatorContext*);
Ref CFDictionaryCreate(Ref, const void**, const void**, long, const void*, const void*);
Ref CFNumberCreate(Ref, long, const void*);
void CFRelease(Ref);
long CFArrayGetCount(Ref);
Ref CFArrayGetValueAtIndex(Ref, long);
u8 CFDictionaryContainsKey(Ref, Ref);

CMTime CMTimeMake(s64, s32);
double CMTimeGetSeconds(CMTime);
s32 CMBlockBufferCreateWithMemoryBlock(Ref, void*, size_t, Ref, const void*, size_t, size_t, u32, Ref*);
s32 CMBlockBufferCreateContiguous(Ref, Ref, Ref, const void*, size_t, size_t, u32, Ref*);
s32 CMBlockBufferGetDataPointer(Ref, size_t, size_t*, size_t*, char**);
s32 CMBlockBufferReplaceDataBytes(const void*, Ref, size_t, size_t);
s32 CMSampleBufferCreate(Ref, Ref, u8, void*, void*, Ref, long, long, const Timing*, long, const size_t*, Ref*);
Ref CMSampleBufferGetDataBuffer(Ref);
Ref CMSampleBufferGetFormatDescription(Ref);
Ref CMSampleBufferGetSampleAttachmentsArray(Ref, u8);
CMTime CMSampleBufferGetPresentationTimeStamp(Ref);
long CMSampleBufferGetNumSamples(Ref);
u8 CMSampleBufferIsValid(Ref);
u8 CMSampleBufferDataIsReady(Ref);
s32 CMVideoFormatDescriptionCreateFromH264ParameterSets(Ref, size_t, const u8* const*, const size_t*, int, Ref*);
s32 CMVideoFormatDescriptionGetH264ParameterSetAtIndex(Ref, size_t, const u8**, size_t*, size_t*, int*);
s32 CMVideoFormatDescriptionCreateFromHEVCParameterSets(Ref, size_t, const u8* const*, const size_t*, int, Ref, Ref*);
s32 CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(Ref, size_t, const u8**, size_t*, size_t*, int*);
Dimensions CMVideoFormatDescriptionGetDimensions(Ref);
u32 CMFormatDescriptionGetMediaSubType(Ref);

s32 CVPixelBufferCreate(Ref, size_t, size_t, u32, Ref, Ref*);
s32 CVPixelBufferPoolCreatePixelBuffer(Ref, Ref, Ref*);
s32 CVPixelBufferLockBaseAddress(Ref, unsigned long long);
s32 CVPixelBufferUnlockBaseAddress(Ref, unsigned long long);
void* CVPixelBufferGetBaseAddressOfPlane(Ref, size_t);
void* CVPixelBufferGetBaseAddress(Ref);
size_t CVPixelBufferGetBytesPerRowOfPlane(Ref, size_t);
size_t CVPixelBufferGetBytesPerRow(Ref);
size_t CVPixelBufferGetWidthOfPlane(Ref, size_t);
size_t CVPixelBufferGetHeightOfPlane(Ref, size_t);
size_t CVPixelBufferGetWidth(Ref);
size_t CVPixelBufferGetHeight(Ref);
u32 CVPixelBufferGetPixelFormatType(Ref);
Ref CVPixelBufferGetIOSurface(Ref);
Size CVImageBufferGetEncodedSize(Ref);
void CVPixelBufferRelease(Ref);
s32 CVMetalTextureCacheCreate(Ref, Ref, Ref, Ref, Ref*);
size_t IOSurfaceGetAllocSize(Ref);

s32 VTCompressionSessionCreate(Ref, s32, s32, u32, Ref, Ref, Ref, EncodeCallback, void*, Ref*);
s32 VTCompressionSessionPrepareToEncodeFrames(Ref);
s32 VTCompressionSessionEncodeFrame(Ref, Ref, CMTime, CMTime, Ref, void*, u32*);
s32 VTCompressionSessionCompleteFrames(Ref, CMTime);
void VTCompressionSessionInvalidate(Ref);
Ref VTCompressionSessionGetPixelBufferPool(Ref);
s32 VTDecompressionSessionCreate(Ref, Ref, Ref, Ref, const CallbackRecord*, Ref*);
s32 VTDecompressionSessionDecodeFrame(Ref, Ref, u32, void*, u32*);
s32 VTDecompressionSessionFinishDelayedFrames(Ref);
s32 VTDecompressionSessionWaitForAsynchronousFrames(Ref);
void VTDecompressionSessionInvalidate(Ref);
u8 VTDecompressionSessionCanAcceptFormatDescription(Ref, Ref);
s32 VTSessionSetProperty(Ref, Ref, Ref);
s32 VTSessionCopyProperty(Ref, Ref, Ref, Ref*);
s32 VTCopyVideoEncoderList(Ref, Ref*);
extern Ref kVTCompressionPropertyKey_AverageBitRate, kVTCompressionPropertyKey_RealTime,
    kVTCompressionPropertyKey_MaxKeyFrameInterval;
extern Ref kVTCompressionPropertyKey_UsingHardwareAcceleratedVideoEncoder, kVTVideoEncoderList_CodecType;
extern Ref kVTCompressionPropertyKey_AllowFrameReordering, kCVPixelBufferIOSurfacePropertiesKey;
extern Ref kVTVideoEncoderSpecification_EnableHardwareAcceleratedVideoEncoder,
    kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder;
extern Ref kVTVideoDecoderSpecification_EnableHardwareAcceleratedVideoDecoder,
    kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder;

#define FOURCC(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))
#define AVC1 FOURCC('a', 'v', 'c', '1')
#define HVC1 FOURCC('h', 'v', 'c', '1')
#define NV12 FOURCC('4', '2', '0', 'v')
#define BGRA FOURCC('B', 'G', 'R', 'A')
#define RGBA FOURCC('R', 'G', 'B', 'A')
#define I420 FOURCC('y', '4', '2', '0')
// H.264 decodes to the three-plane format the client asks for, HEVC to NV12.
#define DECODED_FORMAT (g_hevc ? NV12 : I420)

// The client's decoder and encoder specifications both insist on hardware.
static Ref hardware_specification(Ref enable, Ref require) {
    const void* keys[2] = {enable, require};
    const void* values[2] = {kCFBooleanTrue, kCFBooleanTrue};
    return CFDictionaryCreate(0, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

static int g_allocated, g_freed;
static void* counted_allocate(long size, unsigned long hint, void* info) {
    (void)hint;
    if (info != (void*)0x77) return 0;
    g_allocated++;
    return malloc((size_t)size);
}
static void counted_deallocate(void* pointer, void* info) {
    if (info == (void*)0x77) g_freed++;
    free(pointer);
}

int probe_time(void) {
    const CMTime t = CMTimeMake(3000, 600);
    if (t.value != 3000 || t.timescale != 600 || t.flags != 1 || t.epoch != 0) return 1;
    if (CMTimeGetSeconds(t) != 5.0) return 2;
    if (kCMTimeInvalid.flags != 0) return 3;
    const double invalid = CMTimeGetSeconds(kCMTimeInvalid);
    return invalid == invalid ? 4 : 0;
}

int probe_block_buffer(void) {
    Ref block = 0;
    if (CMBlockBufferCreateWithMemoryBlock(0, 0, 64, 0, 0, 0, 64, 1, &block) != 0 || block == 0) return 1;
    u8 bytes[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    if (CMBlockBufferReplaceDataBytes(bytes, block, 8, 8) != 0) return 2;
    if (CMBlockBufferReplaceDataBytes(bytes, block, 60, 8) == 0) return 3;
    size_t at = 0, total = 0;
    char* pointer = 0;
    if (CMBlockBufferGetDataPointer(block, 8, &at, &total, &pointer) != 0 || at != 56 || total != 64 || pointer[7] != 8)
        return 4;
    if (CMBlockBufferGetDataPointer(block, 64, 0, 0, &pointer) == 0) return 5;
    Ref view = 0;
    if (CMBlockBufferCreateContiguous(0, block, 0, 0, 8, 8, 0, &view) != 0) return 6;
    CFRelease(block);  // the view keeps the memory alive
    if (CMBlockBufferGetDataPointer(view, 0, &at, &total, &pointer) != 0 || total != 8 || pointer[0] != 1 ||
        pointer[7] != 8)
        return 7;
    CFRelease(view);
    // Client memory with the null allocator is never freed by the buffer.
    static u8 fixed[16];
    if (CMBlockBufferCreateWithMemoryBlock(0, fixed, 16, kCFAllocatorNull, 0, 4, 12, 0, &block) != 0) return 8;
    if (CMBlockBufferGetDataPointer(block, 0, 0, &total, &pointer) != 0 || total != 12 || (u8*)pointer != fixed + 4)
        return 9;
    CFRelease(block);
    fixed[0] = 1;
    // Client memory with the default allocator is freed with the buffer.
    if (CMBlockBufferCreateWithMemoryBlock(0, malloc(32), 32, 0, 0, 0, 32, 0, &block) != 0) return 10;
    CFRelease(block);
    // A client allocator both makes and frees the block, and outlives its own release while a block uses it.
    const AllocatorContext context = {0, (void*)0x77, 0, 0, 0, counted_allocate, 0, counted_deallocate, 0};
    Ref allocator = CFAllocatorCreate(0, &context);
    if (allocator == 0) return 11;
    if (CMBlockBufferCreateWithMemoryBlock(0, 0, 24, allocator, 0, 0, 24, 1, &block) != 0 || g_allocated != 1)
        return 12;
    CFRelease(allocator);
    if (CMBlockBufferReplaceDataBytes(bytes, block, 0, 8) != 0) return 13;
    if (CMBlockBufferGetDataPointer(block, 0, 0, &total, &pointer) != 0 || total != 24 || pointer[7] != 8 ||
        g_freed != 0)
        return 14;
    CFRelease(block);
    return g_freed == 1 ? 0 : 15;
}

int probe_pixel_buffer(void) {
    Ref buffer = 0;
    if (CVPixelBufferCreate(0, 321, 241, NV12, 0, &buffer) != 0 || buffer == 0) return 1;
    if (CVPixelBufferGetWidth(buffer) != 321 || CVPixelBufferGetHeight(buffer) != 241 ||
        CVPixelBufferGetPixelFormatType(buffer) != NV12)
        return 2;
    if (CVPixelBufferGetWidthOfPlane(buffer, 1) != 161 || CVPixelBufferGetHeightOfPlane(buffer, 1) != 121) return 3;
    if (CVPixelBufferGetBytesPerRowOfPlane(buffer, 0) < 321 || CVPixelBufferGetBytesPerRowOfPlane(buffer, 1) < 322)
        return 4;
    if (CVPixelBufferLockBaseAddress(buffer, 0) != 0) return 5;
    u8* luma = CVPixelBufferGetBaseAddressOfPlane(buffer, 0);
    u8* chroma = CVPixelBufferGetBaseAddressOfPlane(buffer, 1);
    if (luma == 0 || chroma == 0 || chroma < luma + CVPixelBufferGetBytesPerRowOfPlane(buffer, 0) * 241) return 6;
    if (CVPixelBufferGetBaseAddressOfPlane(buffer, 2) != 0) return 7;
    chroma[CVPixelBufferGetBytesPerRowOfPlane(buffer, 1) * 120 + 321] = 9;
    CVPixelBufferUnlockBaseAddress(buffer, 0);
    const Size size = CVImageBufferGetEncodedSize(buffer);
    if (size.width != 321 || size.height != 241) return 8;
    if (CVPixelBufferGetIOSurface(buffer) != 0 || IOSurfaceGetAllocSize(0) != 0) return 9;
    CVPixelBufferRelease(buffer);
    if (CVPixelBufferCreate(0, 64, 48, BGRA, 0, &buffer) != 0) return 10;
    if (CVPixelBufferGetBaseAddress(buffer) == 0 || CVPixelBufferGetBytesPerRow(buffer) < 256 ||
        CVPixelBufferGetBaseAddressOfPlane(buffer, 0) != 0)
        return 11;
    if (CVPixelBufferGetWidthOfPlane(buffer, 0) != 64 || CVPixelBufferGetHeightOfPlane(buffer, 0) != 48) return 14;
    CVPixelBufferRelease(buffer);
    if (CVPixelBufferCreate(0, 64, 48, RGBA, 0, &buffer) != 0 || CVPixelBufferGetPixelFormatType(buffer) != RGBA)
        return 15;
    CVPixelBufferRelease(buffer);
    if (CVPixelBufferCreate(0, 64, 48, FOURCC('z', 'z', 'z', 'z'), 0, &buffer) == 0 || buffer != 0) return 12;
    Ref cache = (Ref)1;
    if (CVMetalTextureCacheCreate(0, 0, 0, 0, &cache) == 0 || cache != 0) return 13;
    return 0;
}

// ---- Encode a moving gradient, then decode what came out.

// Not multiples of 16, so the parameter sets carry cropping.
enum { kWidth = 326, kHeight = 246, kFrames = 12, kSkipped = 4, kMaxPacket = 256 * 1024 };

static struct {
    u8* data;
    size_t size;
    int sync;
    CMTime pts;
} g_packets[kFrames];
static int g_packet_count, g_encode_error;
static u8 g_sets[3][512];
static size_t g_set_sizes[3];
static int g_nal_length, g_hevc;

static void encoded(void* refcon, void* frame_refcon, s32 status, u32 info, Ref sample) {
    (void)info;
    if (refcon != (void*)0x1234 || status != 0 || sample == 0 || !CMSampleBufferIsValid(sample) ||
        !CMSampleBufferDataIsReady(sample) || CMSampleBufferGetNumSamples(sample) != 1) {
        g_encode_error = 1;
        return;
    }
    if (g_packet_count >= kFrames || (long)frame_refcon != g_packet_count + 100) {
        g_encode_error = 2;
        return;
    }
    Ref format = CMSampleBufferGetFormatDescription(sample);
    // As WebRTC does: ask for the count with no out-pointers, then read each set.
    size_t count = 0;
    const s32 counted =
        g_hevc ? CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(format, 0, 0, 0, &count, &g_nal_length)
               : CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, 0, 0, 0, &count, &g_nal_length);
    if (counted != 0 || count != (g_hevc ? 3u : 2u)) {
        g_encode_error = 3;
        return;
    }
    for (size_t i = 0; i < count; ++i) {
        const u8* set = 0;
        size_t size = 0;
        const s32 status = g_hevc ? CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(format, i, &set, &size, 0, 0)
                                  : CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, i, &set, &size, 0, 0);
        if (status != 0 || size == 0 || size > sizeof g_sets[0]) {
            g_encode_error = 4;
            return;
        }
        memcpy(g_sets[i], set, size);
        g_set_sizes[i] = size;
    }
    if ((g_hevc ? CMVideoFormatDescriptionGetH264ParameterSetAtIndex
                : CMVideoFormatDescriptionGetHEVCParameterSetAtIndex)(format, 0, 0, 0, &count, 0) == 0) {
        g_encode_error = 6;  // the other codec's getter must refuse this description
        return;
    }
    // The client takes a missing array as "not a key frame", so key frames need one too.
    Ref attachments = CMSampleBufferGetSampleAttachmentsArray(sample, 0);
    if (attachments == 0 || CFArrayGetCount(attachments) != 1) {
        g_encode_error = 7;
        return;
    }
    const int not_sync =
        CFDictionaryContainsKey(CFArrayGetValueAtIndex(attachments, 0), kCMSampleAttachmentKey_NotSync);
    size_t total = 0;
    char* bytes = 0;
    if (CMBlockBufferGetDataPointer(CMSampleBufferGetDataBuffer(sample), 0, 0, &total, &bytes) != 0 || total == 0 ||
        total > kMaxPacket) {
        g_encode_error = 5;
        return;
    }
    g_packets[g_packet_count].data = malloc(total);
    memcpy(g_packets[g_packet_count].data, bytes, total);
    g_packets[g_packet_count].size = total;
    g_packets[g_packet_count].sync = !not_sync;
    g_packets[g_packet_count].pts = CMSampleBufferGetPresentationTimeStamp(sample);
    g_packet_count++;
}

static u8 luma_at(int frame, int x, int y) { return (u8)(16 + ((x + y + frame * 8) % 200)); }

int probe_encode(int hevc) {
    g_hevc = hevc;
    g_packet_count = 0;
    g_encode_error = 0;
    Ref session = 0;
    Ref specification = hardware_specification(kVTVideoEncoderSpecification_EnableHardwareAcceleratedVideoEncoder,
                                               kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder);
    const s32 created = VTCompressionSessionCreate(0, kWidth, kHeight, hevc ? HVC1 : AVC1, specification, 0, 0, encoded,
                                                   (void*)0x1234, &session);
    CFRelease(specification);
    if (created != 0) return -1;
    if (VTSessionSetProperty(session, kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse) != 0) return -12;
    s32 rate = 600000, interval = 6;
    Ref number = CFNumberCreate(0, 3, &rate);
    if (VTSessionSetProperty(session, kVTCompressionPropertyKey_AverageBitRate, number) != 0) return -2;
    CFRelease(number);
    number = CFNumberCreate(0, 3, &interval);
    if (VTSessionSetProperty(session, kVTCompressionPropertyKey_MaxKeyFrameInterval, number) != 0) return -3;
    CFRelease(number);
    if (VTSessionSetProperty(session, kVTCompressionPropertyKey_RealTime, kCFBooleanTrue) != 0) return -4;
    if (VTSessionSetProperty(session, kCVPixelBufferPixelFormatTypeKey, kCFBooleanTrue) == 0) return -5;
    Ref hardware = 0;
    if (VTSessionCopyProperty(session, kVTCompressionPropertyKey_UsingHardwareAcceleratedVideoEncoder, 0, &hardware) !=
            0 ||
        hardware == kCFBooleanTrue)
        return -6;
    if (VTCompressionSessionPrepareToEncodeFrames(session) != 0) return -7;
    Ref pool = VTCompressionSessionGetPixelBufferPool(session);
    if (pool == 0) return -8;
    for (int frame = 0; frame < kFrames; ++frame) {
        Ref image = 0;
        if (CVPixelBufferPoolCreatePixelBuffer(0, pool, &image) != 0 || CVPixelBufferGetPixelFormatType(image) != NV12)
            return -9;
        CVPixelBufferLockBaseAddress(image, 0);
        u8* luma = CVPixelBufferGetBaseAddressOfPlane(image, 0);
        u8* chroma = CVPixelBufferGetBaseAddressOfPlane(image, 1);
        const size_t luma_stride = CVPixelBufferGetBytesPerRowOfPlane(image, 0),
                     chroma_stride = CVPixelBufferGetBytesPerRowOfPlane(image, 1);
        for (int y = 0; y < kHeight; ++y) {
            for (int x = 0; x < kWidth; ++x) luma[y * luma_stride + x] = luma_at(frame, x, y);
        }
        for (int y = 0; y < kHeight / 2; ++y) {
            for (int x = 0; x < kWidth; ++x) chroma[y * chroma_stride + x] = 128;
        }
        CVPixelBufferUnlockBaseAddress(image, 0);
        u32 info = 99;
        if (VTCompressionSessionEncodeFrame(session, image, CMTimeMake(frame * 3000, 90000), kCMTimeInvalid, 0,
                                            (void*)(long)(frame + 100), &info) != 0)
            return -10;
        CVPixelBufferRelease(image);
    }
    if (VTCompressionSessionCompleteFrames(session, kCMTimeInvalid) != 0) return -11;
    VTCompressionSessionInvalidate(session);
    CFRelease(session);
    if (g_encode_error) return -20 - g_encode_error;
    if (g_packet_count != kFrames || !g_packets[0].sync || g_packets[1].sync || !g_packets[6].sync) return -30;
    if (g_packets[3].pts.value != 9000 || g_packets[3].pts.timescale != 90000 || g_nal_length != 4) return -31;
    Ref list = 0;
    if (VTCopyVideoEncoderList(0, &list) != 0 || CFArrayGetCount(list) < 1 ||
        !CFDictionaryContainsKey(CFArrayGetValueAtIndex(list, 0), kVTVideoEncoderList_CodecType)) {
        return -32;
    }
    CFRelease(list);
    return g_packet_count;
}

static int g_decoded, g_decode_error, g_skipped;
static long g_luma_error;

static void decoded(void* refcon, void* frame_refcon, s32 status, u32 info, Ref image, CMTime pts, CMTime duration) {
    (void)duration;
    const int frame = (int)(long)frame_refcon;
    if (refcon == (void*)0x5678 && status == 0 && image == 0 && (info & 2) != 0 && frame == kSkipped &&
        pts.value == frame * 3000) {
        g_skipped++;  // decoded for reference, no picture handed back
        g_decoded++;
        return;
    }
    if (refcon != (void*)0x5678 || status != 0 || image == 0 || frame != g_decoded || pts.value != frame * 3000) {
        g_decode_error = 1;
        return;
    }
    if (CVPixelBufferGetWidth(image) != kWidth || CVPixelBufferGetHeight(image) != kHeight ||
        CVPixelBufferGetPixelFormatType(image) != DECODED_FORMAT ||
        (CVPixelBufferGetBaseAddressOfPlane(image, 2) != 0) != !g_hevc ||
        CVImageBufferGetEncodedSize(image).width != kWidth) {
        g_decode_error = 2;
        return;
    }
    CVPixelBufferLockBaseAddress(image, 1);
    const u8* luma = CVPixelBufferGetBaseAddressOfPlane(image, 0);
    const size_t stride = CVPixelBufferGetBytesPerRowOfPlane(image, 0);
    long error = 0;
    for (int y = 0; y < kHeight; y += 7) {
        for (int x = 0; x < kWidth; x += 7) {
            const int difference = luma[y * stride + x] - luma_at(frame, x, y);
            error += difference < 0 ? -difference : difference;
        }
    }
    CVPixelBufferUnlockBaseAddress(image, 1);
    if (error > g_luma_error) g_luma_error = error;
    g_decoded++;
}

// Returns the frames decoded, or a negative step. *worst is the largest summed luma error of a frame's samples.
int probe_decode(long* worst) {
    const u8* sets[3] = {g_sets[0], g_sets[1], g_sets[2]};
    g_decoded = 0;
    g_skipped = 0;
    g_decode_error = 0;
    g_luma_error = 0;
    Ref format = 0;
    const s32 made = g_hevc
                         ? CMVideoFormatDescriptionCreateFromHEVCParameterSets(0, 3, sets, g_set_sizes, 4, 0, &format)
                         : CMVideoFormatDescriptionCreateFromH264ParameterSets(0, 2, sets, g_set_sizes, 4, &format);
    if (made != 0) return -1;
    const Dimensions dimensions = CMVideoFormatDescriptionGetDimensions(format);
    if (dimensions.width != kWidth || dimensions.height != kHeight ||
        CMFormatDescriptionGetMediaSubType(format) != (g_hevc ? HVC1 : AVC1))
        return -2;
    u32 pixel_format = DECODED_FORMAT;
    Ref number = CFNumberCreate(0, 3, &pixel_format);
    Ref surface = CFDictionaryCreate(0, 0, 0, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const void* keys[2] = {kCVPixelBufferPixelFormatTypeKey, kCVPixelBufferIOSurfacePropertiesKey};
    const void* values[2] = {number, surface};
    Ref attributes =
        CFDictionaryCreate(0, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFRelease(number);
    CFRelease(surface);
    Ref specification = hardware_specification(kVTVideoDecoderSpecification_EnableHardwareAcceleratedVideoDecoder,
                                               kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder);
    const CallbackRecord record = {decoded, (void*)0x5678};
    Ref session = 0;
    if (VTDecompressionSessionCreate(0, format, specification, attributes, &record, &session) != 0) return -3;
    CFRelease(specification);
    CFRelease(attributes);
    if (!VTDecompressionSessionCanAcceptFormatDescription(session, format)) return -4;
    for (int i = 0; i < g_packet_count; ++i) {
        Ref block = 0;
        if (CMBlockBufferCreateWithMemoryBlock(0, g_packets[i].data, g_packets[i].size, kCFAllocatorNull, 0, 0,
                                               g_packets[i].size, 0, &block) != 0)
            return -5;
        const Timing timing = {kCMTimeInvalid, g_packets[i].pts, kCMTimeInvalid};
        Ref sample = 0;
        if (CMSampleBufferCreate(0, block, 1, 0, 0, format, 1, 1, &timing, 0, 0, &sample) != 0) return -6;
        CFRelease(block);
        u32 info = 99;
        if (VTDecompressionSessionDecodeFrame(session, sample, i == kSkipped ? 9 | 2 : 9, (void*)(long)i, &info) != 0)
            return -7;
        CFRelease(sample);
        if (g_decoded != i + 1) return -8;  // one frame out per frame in, before the call returns
    }
    // A truncated frame reports its error through the callback and the return value.
    Ref block = 0;
    static u8 bad[8] = {0, 0, 0, 9, 0x65, 1, 2, 3};
    CMBlockBufferCreateWithMemoryBlock(0, bad, 8, kCFAllocatorNull, 0, 0, 8, 0, &block);
    const Timing timing = {kCMTimeInvalid, CMTimeMake(0, 90000), kCMTimeInvalid};
    const size_t size = 8;
    Ref sample = 0;
    CMSampleBufferCreate(0, block, 1, 0, 0, format, 1, 1, &timing, 1, &size, &sample);
    g_decode_error = 0;
    if (VTDecompressionSessionDecodeFrame(session, sample, 0, (void*)99, 0) == 0 || g_decode_error != 1) return -9;
    g_decode_error = 0;
    CFRelease(sample);
    CFRelease(block);
    if (VTDecompressionSessionFinishDelayedFrames(session) != 0 ||
        VTDecompressionSessionWaitForAsynchronousFrames(session) != 0)
        return -10;
    VTDecompressionSessionInvalidate(session);
    CFRelease(session);
    CFRelease(format);
    for (int i = 0; i < g_packet_count; ++i) free(g_packets[i].data);
    *worst = g_luma_error;
    if (g_skipped != 1) return -12;
    return g_decode_error ? -11 : g_decoded;
}

int main(void) { return 0; }
