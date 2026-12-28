// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// zlib as Qt calls it on a Mac, built without an SDK; z_stream is the macOS layout.

typedef struct {
    const unsigned char* next_in;
    unsigned avail_in;
    unsigned long total_in;
    unsigned char* next_out;
    unsigned avail_out;
    unsigned long total_out;
    const char* msg;
    void* state;
    void* zalloc;
    void* zfree;
    void* opaque;
    int data_type;
    unsigned long adler;
    unsigned long reserved;
} z_stream;

unsigned long crc32(unsigned long crc, const unsigned char* buffer, unsigned length);
int compress2(unsigned char* out, unsigned long* out_length, const unsigned char* in, unsigned long in_length,
              int level);
int uncompress(unsigned char* out, unsigned long* out_length, const unsigned char* in, unsigned long in_length);
int deflateInit2_(z_stream* stream, int level, int method, int window_bits, int mem_level, int strategy,
                  const char* version, int stream_size);
int deflate(z_stream* stream, int flush);
int deflateEnd(z_stream* stream);
int inflateInit2_(z_stream* stream, int window_bits, const char* version, int stream_size);
int inflate(z_stream* stream, int flush);
int inflateEnd(z_stream* stream);

static const char kVersion[] = "1.2.12";  // what the macOS 13 SDK's zlib.h passes
static const unsigned char kText[] = "Nightcap Studio packs this line, then this line, then this line again.";
enum { kTextLength = sizeof kText - 1, kFinish = 4, kStreamEnd = 1 };

static int same(const unsigned char* a, const unsigned char* b, unsigned long length) {
    for (unsigned long i = 0; i < length; ++i) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

unsigned long probe_crc32(const char* text, unsigned length) { return crc32(0, (const unsigned char*)text, length); }

// 1 when compress2 and uncompress give back the text.
int probe_round_trip(void) {
    unsigned char packed[256], back[256];
    unsigned long packed_length = sizeof packed, back_length = sizeof back;
    if (compress2(packed, &packed_length, kText, kTextLength, 9) != 0) return 0;
    if (uncompress(back, &back_length, packed, packed_length) != 0) return 0;
    return back_length == kTextLength && same(back, kText, kTextLength);
}

// 1 when a gzip stream (window bits 31) deflates and inflates back to the text.
int probe_gzip_stream(void) {
    unsigned char packed[256], back[256];
    z_stream out = {0};
    if (deflateInit2_(&out, 6, 8, 31, 8, 0, kVersion, (int)sizeof out) != 0) return 0;
    out.next_in = kText;
    out.avail_in = kTextLength;
    out.next_out = packed;
    out.avail_out = sizeof packed;
    const int deflated = deflate(&out, kFinish);
    const unsigned long packed_length = out.total_out;
    deflateEnd(&out);
    if (deflated != kStreamEnd || packed[0] != 0x1f || packed[1] != 0x8b) return 0;

    z_stream in = {0};
    if (inflateInit2_(&in, 31, kVersion, (int)sizeof in) != 0) return 0;
    in.next_in = packed;
    in.avail_in = (unsigned)packed_length;
    in.next_out = back;
    in.avail_out = sizeof back;
    const int inflated = inflate(&in, kFinish);
    const unsigned long back_length = in.total_out;
    inflateEnd(&in);
    return inflated == kStreamEnd && back_length == kTextLength && same(back, kText, kTextLength);
}

int main(void) { return 0; }
