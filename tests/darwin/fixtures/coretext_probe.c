// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CoreText font calls in the order Qt's font database makes them, built without an SDK.

typedef unsigned long size_t;
typedef const void* CFTypeRef;
typedef const struct __CFString* CFStringRef;
typedef const struct __CFData* CFDataRef;
typedef const struct __CFArray* CFArrayRef;
typedef const struct __CFDictionary* CFDictionaryRef;
typedef const struct __CFNumber* CFNumberRef;
typedef const struct __CTFont* CTFontRef;
typedef const struct __CTFontDescriptor* CTFontDescriptorRef;
typedef const struct CGFont* CGFontRef;
typedef unsigned long CFTypeID;
typedef long CFIndex;
typedef unsigned char Boolean;
typedef unsigned short UniChar;
typedef unsigned short CGGlyph;
typedef double CGFloat;
typedef struct {
    CGFloat width, height;
} CGSize;
typedef struct {
    CGFloat x, y;
} CGPoint;
typedef struct {
    CGPoint origin;
    CGSize size;
} CGRect;

extern const void* kCFTypeDictionaryKeyCallBacks;
extern const void* kCFTypeDictionaryValueCallBacks;
extern const CFStringRef kCTFontFamilyNameAttribute;
extern const CFStringRef kCTFontTraitsAttribute;
extern const CFStringRef kCTFontWeightTrait;
extern const CFStringRef kCTFontSymbolicTrait;
extern const CFStringRef kCTFontURLAttribute;
extern const CGFloat NSFontWeightRegular;
extern const CGFloat NSFontWeightBold;

extern CFDictionaryRef CFDictionaryCreate(CFTypeRef allocator, const void** keys, const void** values, CFIndex count,
                                          const void* key_callbacks, const void* value_callbacks);
extern const void* CFDictionaryGetValue(CFDictionaryRef dictionary, const void* key);
extern CFStringRef CFStringCreateWithCString(CFTypeRef allocator, const char* text, unsigned encoding);
extern Boolean CFStringGetCString(CFStringRef string, char* buffer, CFIndex size, unsigned encoding);
extern Boolean CFNumberGetValue(CFNumberRef number, int type, void* out);
extern CFIndex CFArrayGetCount(CFArrayRef array);
extern const void* CFArrayGetValueAtIndex(CFArrayRef array, CFIndex index);
extern CFIndex CFDataGetLength(CFDataRef data);
extern void CFRelease(CFTypeRef object);
extern CFTypeID CFGetTypeID(CFTypeRef object);

extern CFTypeID CTFontGetTypeID(void);
extern CFArrayRef CTFontManagerCopyAvailableFontFamilyNames(void);
extern CTFontRef CTFontCreateUIFontForLanguage(unsigned type, CGFloat size, CFStringRef language);
extern CTFontDescriptorRef CTFontCopyFontDescriptor(CTFontRef font);
extern CTFontDescriptorRef CTFontDescriptorCreateWithAttributes(CFDictionaryRef attributes);
extern CFArrayRef CTFontDescriptorCreateMatchingFontDescriptors(CTFontDescriptorRef descriptor, CFTypeRef mandatory);
extern CTFontDescriptorRef CTFontDescriptorCreateMatchingFontDescriptor(CTFontDescriptorRef descriptor,
                                                                        CFTypeRef mandatory);
extern CFTypeRef CTFontDescriptorCopyAttribute(CTFontDescriptorRef descriptor, CFStringRef attribute);
extern CTFontRef CTFontCreateWithFontDescriptor(CTFontDescriptorRef descriptor, CGFloat size, const void* matrix);
extern CFStringRef CTFontCopyFamilyName(CTFontRef font);
extern CGFloat CTFontGetSize(CTFontRef font);
extern CGFloat CTFontGetAscent(CTFontRef font);
extern CGFloat CTFontGetDescent(CTFontRef font);
extern CGFloat CTFontGetCapHeight(CTFontRef font);
extern unsigned CTFontGetUnitsPerEm(CTFontRef font);
extern Boolean CTFontGetGlyphsForCharacters(CTFontRef font, const UniChar* characters, CGGlyph* glyphs, CFIndex count);
extern double CTFontGetAdvancesForGlyphs(CTFontRef font, unsigned orientation, const CGGlyph* glyphs, CGSize* advances,
                                         CFIndex count);
extern CGRect CTFontGetBoundingRectsForGlyphs(CTFontRef font, unsigned orientation, const CGGlyph* glyphs,
                                              CGRect* rects, CFIndex count);
extern CFDataRef CTFontCopyTable(CTFontRef font, unsigned tag, unsigned options);
extern CGFontRef CTFontCopyGraphicsFont(CTFontRef font, CTFontDescriptorRef* attributes);
extern CFDataRef CGFontCopyTableForTag(CGFontRef font, unsigned tag);
extern CFArrayRef CTFontCopyDefaultCascadeListForLanguages(CTFontRef font, CFArrayRef languages);

enum { kUtf8 = 0x08000100, kFloat64 = 6, kSInt32 = 3, kSystemFont = 2 };
#define TAG(a, b, c, d) (((unsigned)(a) << 24) | ((unsigned)(b) << 16) | ((unsigned)(c) << 8) | (unsigned)(d))

static CTFontDescriptorRef family_descriptor(const char* family) {
    CFStringRef name = CFStringCreateWithCString(0, family, kUtf8);
    const void* keys[] = {kCTFontFamilyNameAttribute};
    const void* values[] = {name};
    CFDictionaryRef attributes =
        CFDictionaryCreate(0, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CTFontDescriptorRef descriptor = CTFontDescriptorCreateWithAttributes(attributes);
    CFRelease(attributes);
    CFRelease(name);
    return descriptor;
}

int probe_family_count(void) {
    CFArrayRef families = CTFontManagerCopyAvailableFontFamilyNames();
    if (families == 0) return -1;
    const int count = (int)CFArrayGetCount(families);
    CFRelease(families);
    return count;
}

// The system font's family into `out`; 0 on success, else the step that failed.
int probe_system_font(char* out, int size) {
    CTFontRef font = CTFontCreateUIFontForLanguage(kSystemFont, 0, 0);
    if (font == 0) return 1;
    if (CFGetTypeID(font) != CTFontGetTypeID()) return 2;
    if (CTFontGetSize(font) != 13.0) return 3;
    if (!(CTFontGetAscent(font) > 0 && CTFontGetDescent(font) > 0 && CTFontGetCapHeight(font) > 0)) return 4;
    CFStringRef family = CTFontCopyFamilyName(font);
    if (family == 0 || !CFStringGetCString(family, out, size, kUtf8)) return 5;
    CFRelease(family);
    CTFontDescriptorRef descriptor = CTFontCopyFontDescriptor(font);
    if (descriptor == 0) return 6;
    CFDictionaryRef traits = (CFDictionaryRef)CTFontDescriptorCopyAttribute(descriptor, kCTFontTraitsAttribute);
    double weight = 9;
    int symbolic = -1;
    if (traits == 0 ||
        !CFNumberGetValue((CFNumberRef)CFDictionaryGetValue(traits, kCTFontWeightTrait), kFloat64, &weight) ||
        !CFNumberGetValue((CFNumberRef)CFDictionaryGetValue(traits, kCTFontSymbolicTrait), kSInt32, &symbolic))
        return 7;
    if (weight < -1 || weight > 1 || symbolic < 0) return 8;
    CFRelease(traits);
    CFTypeRef url = CTFontDescriptorCopyAttribute(descriptor, kCTFontURLAttribute);
    if (url == 0) return 9;
    CFRelease(url);
    CFRelease(descriptor);
    CFRelease(font);
    return 0;
}

// Every face of `family`, then a font from the first, measured as Qt's engine does.
int probe_family_faces(const char* family) {
    CTFontDescriptorRef wanted = family_descriptor(family);
    CFArrayRef faces = CTFontDescriptorCreateMatchingFontDescriptors(wanted, 0);
    CFRelease(wanted);
    if (faces == 0 || CFArrayGetCount(faces) == 0) return 1;
    CTFontRef font = CTFontCreateWithFontDescriptor((CTFontDescriptorRef)CFArrayGetValueAtIndex(faces, 0), 24.0, 0);
    CFRelease(faces);
    if (font == 0) return 2;
    const UniChar text[] = {'H', 'i', 0xd83d, 0xde00};
    CGGlyph glyphs[4] = {0, 0, 7, 7};
    CTFontGetGlyphsForCharacters(font, text, glyphs, 4);
    if (glyphs[0] == 0 || glyphs[1] == 0 || glyphs[3] != 0) return 3;
    CGSize advances[2];
    const double total = CTFontGetAdvancesForGlyphs(font, 0, glyphs, advances, 2);
    if (!(advances[0].width > 0 && total == advances[0].width + advances[1].width)) return 4;
    if (!(advances[0].width < 24.0 * 1.5)) return 5;
    CGRect rects[1];
    const CGRect box = CTFontGetBoundingRectsForGlyphs(font, 0, glyphs, rects, 1);
    if (!(box.size.height > 0 && box.size.height <= 24.0 && box.origin.y >= -1.0)) return 6;
    CFDataRef os2 = CTFontCopyTable(font, TAG('O', 'S', '/', '2'), 0);
    if (os2 == 0 || CFDataGetLength(os2) < 86) return 7;
    CFRelease(os2);
    CGFontRef graphics = CTFontCopyGraphicsFont(font, 0);
    CFDataRef head = graphics != 0 ? CGFontCopyTableForTag(graphics, TAG('h', 'e', 'a', 'd')) : 0;
    if (head == 0 || CFDataGetLength(head) != 54) return 8;
    CFRelease(head);
    CFRelease(graphics);
    if (CTFontGetUnitsPerEm(font) == 0) return 9;
    CFRelease(font);
    return 0;
}

int probe_missing_family(void) {
    CTFontDescriptorRef wanted = family_descriptor("Nightcap Missing Family");
    CTFontDescriptorRef match = CTFontDescriptorCreateMatchingFontDescriptor(wanted, 0);
    CTFontRef substitute = CTFontCreateWithFontDescriptor(wanted, 0, 0);
    CFRelease(wanted);
    if (match != 0) return 1;
    if (substitute == 0) return 2;
    CFRelease(substitute);
    return 0;
}

int probe_cascade(void) {
    CTFontRef font = CTFontCreateUIFontForLanguage(kSystemFont, 0, 0);
    CFArrayRef cascade = CTFontCopyDefaultCascadeListForLanguages(font, 0);
    const int count = cascade != 0 ? (int)CFArrayGetCount(cascade) : -1;
    if (cascade != 0) CFRelease(cascade);
    CFRelease(font);
    return count;
}

extern void* objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void* pool);

void probe_descriptor_cycles(int count) {
    void* pool = objc_autoreleasePoolPush();
    for (int i = 0; i < count; ++i) {
        CTFontRef font = CTFontCreateUIFontForLanguage(kSystemFont, 0, 0);
        CTFontDescriptorRef descriptor = CTFontCopyFontDescriptor(font);
        CFRelease(descriptor);
        CFRelease(font);
    }
    objc_autoreleasePoolPop(pool);
}

int probe_weights(void) { return NSFontWeightBold > NSFontWeightRegular && NSFontWeightRegular == 0.0; }

typedef const struct __CFAttributedString* CFAttributedStringRef;
extern const CFStringRef kCTFontAttributeName;
extern const CFTypeRef kCGColorSpaceSRGB;
extern CFAttributedStringRef CFAttributedStringCreate(CFTypeRef allocator, CFStringRef string,
                                                      CFDictionaryRef attributes);
extern CFTypeRef CTLineCreateWithAttributedString(CFAttributedStringRef string);
extern CFArrayRef CTLineGetGlyphRuns(CFTypeRef line);
extern double CTLineGetTrailingWhitespaceWidth(CFTypeRef line);
extern CFIndex CTRunGetGlyphCount(CFTypeRef run);
extern const CGPoint* CTRunGetPositionsPtr(CFTypeRef run);
extern CFDictionaryRef CTRunGetAttributes(CFTypeRef run);
extern CFTypeRef CTFontCreatePathForGlyph(CTFontRef font, CGGlyph glyph, const void* matrix);
extern CGRect CGPathGetBoundingBox(CFTypeRef path);
extern void CTFontDrawGlyphs(CTFontRef font, const CGGlyph* glyphs, const CGPoint* positions, size_t count,
                             CFTypeRef context);
extern CFTypeRef CGColorSpaceCreateWithName(CFTypeRef name);
extern void CGColorSpaceRelease(CFTypeRef space);
extern CFTypeRef CGBitmapContextCreate(void* data, size_t width, size_t height, size_t bpc, size_t bpr, CFTypeRef space,
                                       unsigned info);
extern void CGContextRelease(CFTypeRef context);

// Qt's text layout: one line, its runs, and the font each run ended up with.
int probe_line(void) {
    CTFontRef font = CTFontCreateUIFontForLanguage(kSystemFont, 24, 0);
    const void* keys[] = {kCTFontAttributeName};
    const void* values[] = {font};
    CFDictionaryRef attributes =
        CFDictionaryCreate(0, keys, values, 1, kCFTypeDictionaryKeyCallBacks, kCFTypeDictionaryValueCallBacks);
    CFStringRef text = CFStringCreateWithCString(0, "Hi  ", kUtf8);
    CFAttributedStringRef string = CFAttributedStringCreate(0, text, attributes);
    CFTypeRef line = CTLineCreateWithAttributedString(string);
    CFArrayRef runs = CTLineGetGlyphRuns(line);
    const CFIndex run_count = CFArrayGetCount(runs);
    CFIndex glyphs = 0;
    for (CFIndex i = 0; i < run_count; ++i) glyphs += CTRunGetGlyphCount(CFArrayGetValueAtIndex(runs, i));
    CFTypeRef first = run_count > 0 ? CFArrayGetValueAtIndex(runs, 0) : 0;
    const CGPoint* positions = first != 0 ? CTRunGetPositionsPtr(first) : 0;
    const int advancing = positions != 0 && CTRunGetGlyphCount(first) > 1 && positions[1].x > positions[0].x;
    const int same_font = first != 0 && CFDictionaryGetValue(CTRunGetAttributes(first), kCTFontAttributeName) == font;
    const int result = (run_count > 0) + 2 * (glyphs == 4) + 4 * advancing +
                       8 * (CTLineGetTrailingWhitespaceWidth(line) > 0) + 16 * same_font;
    CFRelease(line);
    CFRelease(string);
    CFRelease(text);
    CFRelease(attributes);
    CFRelease(font);
    return result;
}

// What Qt's glyph cache does: outline paths, and glyphs drawn into a bitmap.
int probe_glyph_draw(void) {
    CTFontRef font = CTFontCreateUIFontForLanguage(kSystemFont, 24, 0);
    const UniChar h = 'H';
    CGGlyph glyph = 0;
    CTFontGetGlyphsForCharacters(font, &h, &glyph, 1);
    CFTypeRef path = CTFontCreatePathForGlyph(font, glyph, 0);
    const CGRect box = CGPathGetBoundingBox(path);
    CFRelease(path);
    static unsigned px[32 * 32];
    for (int i = 0; i < 32 * 32; ++i) px[i] = 0;
    CFTypeRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CFTypeRef context = CGBitmapContextCreate(px, 32, 32, 8, 128, space, 2 | (2 << 12));
    CGColorSpaceRelease(space);
    const CGPoint at = {4, 4};
    CTFontDrawGlyphs(font, &glyph, &at, 1, context);
    CGContextRelease(context);
    CFRelease(font);
    int inked = 0;
    for (int i = 0; i < 32 * 32; ++i) inked += px[i] != 0;
    return (box.size.width > 0 && box.size.height > 0) + 2 * (inked > 20);
}

// An H with its baseline `y` up a 32 by 32 bitmap.
int probe_glyph_at(double y, unsigned* px) {
    CTFontRef font = CTFontCreateUIFontForLanguage(kSystemFont, 16, 0);
    const UniChar letter = 'H';
    CGGlyph glyph = 0;
    CTFontGetGlyphsForCharacters(font, &letter, &glyph, 1);
    CFTypeRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CFTypeRef context = CGBitmapContextCreate(px, 32, 32, 8, 128, space, 2 | (2 << 12));
    CGColorSpaceRelease(space);
    const CGPoint at = {4, y};
    CTFontDrawGlyphs(font, &glyph, &at, 1, context);
    CGContextRelease(context);
    CFRelease(font);
    return glyph != 0;
}

int main(void) { return 0; }
