// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Metal as the client's start-up uses it, built without an SDK.

typedef struct objc_class* Class;
typedef struct objc_object* id;
typedef signed char BOOL;
typedef unsigned long NSUInteger;
#define nil ((id)0)
#define YES ((BOOL)1)
#define NO ((BOOL)0)

@interface NSObject {
    Class isa;
}
+ (id)alloc;
- (id)init;
- (void)release;
@end

@interface NSString : NSObject
- (NSUInteger)length;
@end

@interface NSArray : NSObject
- (NSUInteger)count;
- (id)objectAtIndex:(NSUInteger)index;
@end

@interface MTLTextureDescriptor : NSObject
+ (id)texture2DDescriptorWithPixelFormat:(NSUInteger)format
                                   width:(NSUInteger)width
                                  height:(NSUInteger)height
                               mipmapped:(BOOL)mipmapped;
+ (id)textureCubeDescriptorWithPixelFormat:(NSUInteger)format size:(NSUInteger)size mipmapped:(BOOL)mipmapped;
@property NSUInteger textureType, pixelFormat, width, height, depth, mipmapLevelCount, sampleCount, arrayLength, usage,
    storageMode;
@end

typedef struct {
    NSUInteger x, y, z;
} MTLOrigin;
typedef struct {
    NSUInteger width, height, depth;
} MTLSize;
typedef struct {
    MTLOrigin origin;
    MTLSize size;
} MTLRegion;
typedef struct {
    double red, green, blue, alpha;
} MTLClearColor;
typedef struct {
    double x, y;
} NSPoint;
typedef struct {
    double width, height;
} NSSize;
typedef struct {
    NSPoint origin;
    NSSize size;
} NSRect;

@protocol MTLDevice;
@protocol MTLTexture;
@protocol MTLBuffer;
@protocol MTLCommandBuffer;

@interface MTLRenderPassAttachmentDescriptor : NSObject
@property(retain) id texture;
@property(retain) id resolveTexture;
@property NSUInteger level, slice, loadAction, storeAction, clearStencil;
@property MTLClearColor clearColor;
@property double clearDepth;
@end

@interface MTLRenderPassColorAttachmentDescriptorArray : NSObject
- (MTLRenderPassAttachmentDescriptor*)objectAtIndexedSubscript:(NSUInteger)index;
- (void)setObject:(MTLRenderPassAttachmentDescriptor*)attachment atIndexedSubscript:(NSUInteger)index;
@end

@interface MTLRenderPassDescriptor : NSObject
+ (MTLRenderPassDescriptor*)renderPassDescriptor;
- (MTLRenderPassColorAttachmentDescriptorArray*)colorAttachments;
- (MTLRenderPassAttachmentDescriptor*)depthAttachment;
- (MTLRenderPassAttachmentDescriptor*)stencilAttachment;
@end

@protocol MTLRenderCommandEncoder
- (void)endEncoding;
@end

@protocol MTLBlitCommandEncoder
- (void)copyFromTexture:(id)texture
                 sourceSlice:(NSUInteger)slice
                 sourceLevel:(NSUInteger)level
                sourceOrigin:(MTLOrigin)origin
                  sourceSize:(MTLSize)size
                    toBuffer:(id)buffer
           destinationOffset:(NSUInteger)offset
      destinationBytesPerRow:(NSUInteger)bytesPerRow
    destinationBytesPerImage:(NSUInteger)bytesPerImage;
- (void)copyFromBuffer:(id)buffer
           sourceOffset:(NSUInteger)offset
      sourceBytesPerRow:(NSUInteger)bytesPerRow
    sourceBytesPerImage:(NSUInteger)bytesPerImage
             sourceSize:(MTLSize)size
              toTexture:(id)texture
       destinationSlice:(NSUInteger)slice
       destinationLevel:(NSUInteger)level
      destinationOrigin:(MTLOrigin)origin;
- (void)copyFromBuffer:(id)source
          sourceOffset:(NSUInteger)sourceOffset
              toBuffer:(id)target
     destinationOffset:(NSUInteger)targetOffset
                  size:(NSUInteger)size;
- (void)endEncoding;
@end

@protocol MTLCommandBuffer
- (id)device;
- (id)commandQueue;
- (id<MTLRenderCommandEncoder>)renderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor*)descriptor;
- (id<MTLBlitCommandEncoder>)blitCommandEncoder;
- (void)presentDrawable:(id)drawable;
- (void)presentDrawable:(id)drawable atTime:(double)time;
- (void)presentDrawable:(id)drawable afterMinimumDuration:(double)duration;
- (void)addScheduledHandler:(void (^)(id<MTLCommandBuffer>))handler;
- (void)addCompletedHandler:(void (^)(id<MTLCommandBuffer>))handler;
- (void)commit;
- (void)waitUntilCompleted;
- (NSUInteger)status;
- (id)error;
@end

@protocol CAMetalDrawable
- (id<MTLTexture>)texture;
- (id)layer;
- (void)present;
- (double)presentedTime;
- (void)addPresentedHandler:(void (^)(id))handler;
@end

@interface CAMetalLayer : NSObject
+ (id)layer;
@property(retain) id device;
@property NSUInteger pixelFormat;
@property NSSize drawableSize;
@property BOOL framebufferOnly;
@property(getter=isOpaque) BOOL opaque;
- (id<CAMetalDrawable>)nextDrawable;
@end

@interface NSView : NSObject
- (id)initWithFrame:(NSRect)frame;
- (void)setLayer:(id)layer;
- (void)setWantsLayer:(BOOL)wants;
- (id)layer;
- (void)addSubview:(id)view;
- (void)removeFromSuperview;
- (void)setHidden:(BOOL)hidden;
@end

@interface NSApplication : NSObject
+ (id)sharedApplication;
- (id)nextEventMatchingMask:(unsigned long long)mask untilDate:(id)date inMode:(id)mode dequeue:(BOOL)dequeue;
@end

static void pump_events(void) {
    [[NSApplication sharedApplication] nextEventMatchingMask:~0ULL untilDate:nil inMode:nil dequeue:YES];
}

@interface NSWindow : NSObject
- (id)initWithContentRect:(NSRect)rect styleMask:(NSUInteger)style backing:(NSUInteger)backing defer:(BOOL)defer;
- (void)setContentView:(id)view;
- (id)contentView;
- (void)close;
- (void)makeKeyAndOrderFront:(id)sender;
- (void)setContentSize:(NSSize)size;
@end

@protocol MTLTexture
- (id)device;
- (NSUInteger)allocatedSize;
- (NSUInteger)width;
- (NSUInteger)height;
- (NSUInteger)depth;
- (NSUInteger)pixelFormat;
- (NSUInteger)textureType;
- (NSUInteger)mipmapLevelCount;
- (NSUInteger)storageMode;
- (BOOL)isFramebufferOnly;
- (void)setLabel:(id)label;
- (void)replaceRegion:(MTLRegion)region
          mipmapLevel:(NSUInteger)level
            withBytes:(const void*)bytes
          bytesPerRow:(NSUInteger)bytesPerRow;
- (void)release;
@end

@protocol MTLBuffer
- (id)device;
- (void*)contents;
- (NSUInteger)length;
- (NSUInteger)storageMode;
- (void)release;
@end

@protocol MTLCommandQueue
- (id)device;
- (id<MTLCommandBuffer>)commandBuffer;
- (void)release;
@end

@protocol MTLDevice
- (NSString*)name;
- (BOOL)supportsFeatureSet:(NSUInteger)set;
- (BOOL)supportsFamily:(NSUInteger)family;
- (BOOL)supportsTextureSampleCount:(NSUInteger)count;
- (BOOL)isDepth24Stencil8PixelFormatSupported;
- (BOOL)isLowPower;
- (BOOL)hasUnifiedMemory;
- (NSUInteger)maxBufferLength;
- (NSUInteger)recommendedMaxWorkingSetSize;
- (NSUInteger)currentAllocatedSize;
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor*)descriptor;
- (id<MTLBuffer>)newBufferWithLength:(NSUInteger)length options:(NSUInteger)options;
- (id<MTLBuffer>)newBufferWithBytes:(const void*)bytes length:(NSUInteger)length options:(NSUInteger)options;
- (id<MTLCommandQueue>)newCommandQueue;
- (NSUInteger)argumentBuffersSupport;
- (id)newSharedEventWithNoSuchThing;
- (void)release;
@end

extern id<MTLDevice> MTLCreateSystemDefaultDevice(void);
extern NSArray* MTLCopyAllDevices(void);

static id<MTLDevice> device(void) {
    static id<MTLDevice> made;
    if (made == nil) made = MTLCreateSystemDefaultDevice();
    return made;
}

int probe_has_device(void) { return device() != nil; }

int probe_all_devices(void) {
    NSArray* all = MTLCopyAllDevices();
    int count = (int)[all count];
    if (count == 1 && [all objectAtIndex:0] != (id)device()) count = -1;
    [all release];
    return count;
}

// One bit per answer the client's start-up reads.
int probe_capabilities(void) {
    id<MTLDevice> d = device();
    int bits = 0;
    if ([d supportsFeatureSet:10001]) bits |= 1 << 0;
    if ([d supportsFeatureSet:10000]) bits |= 1 << 1;
    if ([d supportsFeatureSet:10005]) bits |= 1 << 2;
    if ([d supportsFamily:3002]) bits |= 1 << 3;
    if ([d supportsFamily:2002]) bits |= 1 << 4;
    if (![d supportsFamily:1002] && ![d supportsFamily:1006] && ![d supportsFamily:1007]) bits |= 1 << 5;
    if ([d supportsTextureSampleCount:1] && ![d supportsTextureSampleCount:3]) bits |= 1 << 6;
    if ([d maxBufferLength] > 0 && [d recommendedMaxWorkingSetSize] >= [d maxBufferLength]) bits |= 1 << 7;
    if ([[d name] length] > 0) bits |= 1 << 8;
    if ([d argumentBuffersSupport] == 0) bits |= 1 << 9;
    return bits;
}

int probe_descriptor_defaults(void) {
    MTLTextureDescriptor* t = [[MTLTextureDescriptor alloc] init];
    int ok = t.textureType == 2 && t.width == 1 && t.height == 1 && t.depth == 1 && t.mipmapLevelCount == 1 &&
             t.sampleCount == 1 && t.arrayLength == 1 && t.usage == 1 && t.storageMode == 1 && t.pixelFormat == 0;
    [t release];
    return ok;
}

int probe_descriptor_factories(void) {
    MTLTextureDescriptor* flat = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:80
                                                                                    width:256
                                                                                   height:64
                                                                                mipmapped:YES];
    MTLTextureDescriptor* cube = [MTLTextureDescriptor textureCubeDescriptorWithPixelFormat:70 size:32 mipmapped:NO];
    return flat.textureType == 2 && flat.pixelFormat == 80 && flat.width == 256 && flat.height == 64 &&
           flat.mipmapLevelCount == 9 && cube.textureType == 5 && cube.width == 32 && cube.height == 32 &&
           cube.mipmapLevelCount == 1;
}

// What the client makes first: 3x3, BGRA8 here so every GPU can make it.
int probe_texture(void) {
    MTLTextureDescriptor* t = [[MTLTextureDescriptor alloc] init];
    t.textureType = 2;
    t.pixelFormat = 80;
    t.width = 3;
    t.height = 3;
    t.storageMode = 2;
    const NSUInteger before = [device() currentAllocatedSize];
    id<MTLTexture> texture = [device() newTextureWithDescriptor:t];
    [t release];
    if (texture == nil) return 0;
    [texture setLabel:nil];
    int ok = [texture width] == 3 && [texture height] == 3 && [texture depth] == 1 && [texture pixelFormat] == 80 &&
             [texture textureType] == 2 && [texture mipmapLevelCount] == 1 && [texture storageMode] == 2 &&
             ![texture isFramebufferOnly] && [texture device] == (id)device() &&
             [device() currentAllocatedSize] > before && [texture allocatedSize] >= 3 * 3 * 4 &&
             [texture allocatedSize] <= [device() currentAllocatedSize] - before;
    [texture release];
    return ok && [device() currentAllocatedSize] == before;
}

int probe_bad_texture(void) {
    MTLTextureDescriptor* t = [[MTLTextureDescriptor alloc] init];
    t.pixelFormat = 160;
    id<MTLTexture> texture = [device() newTextureWithDescriptor:t];
    [t release];
    return texture == nil && [device() newTextureWithDescriptor:nil] == nil;
}

int probe_buffers(void) {
    id<MTLBuffer> shared = [device() newBufferWithLength:64 options:0];
    if (shared == nil || [shared contents] == 0 || [shared length] != 64 || [shared storageMode] != 0) return 0;
    ((unsigned char*)[shared contents])[63] = 9;
    [shared release];

    const unsigned char bytes[4] = {1, 2, 3, 4};
    id<MTLBuffer> copied = [device() newBufferWithBytes:bytes length:4 options:0];
    if (copied == nil || ((unsigned char*)[copied contents])[3] != 4) return 0;
    [copied release];

    id<MTLBuffer> hidden = [device() newBufferWithLength:64 options:2 << 4];
    if (hidden == nil || [hidden contents] != 0 || [hidden storageMode] != 2) return 0;
    [hidden release];

    return [device() newBufferWithLength:0 options:0] == nil &&
           [device() newBufferWithBytes:bytes length:4 options:2 << 4] == nil &&
           [device() newBufferWithBytes:0 length:4 options:0] == nil;
}

int probe_queue(void) {
    id<MTLCommandQueue> queue = [device() newCommandQueue];
    int ok = queue != nil && [queue device] == (id)device();
    [queue release];
    return ok;
}

int probe_unknown_message(void) { return [device() newSharedEventWithNoSuchThing] == nil; }

static id<MTLCommandQueue> queue(void) {
    static id<MTLCommandQueue> made;
    if (made == nil) made = [device() newCommandQueue];
    return made;
}

static id<MTLTexture> target(NSUInteger size) {
    MTLTextureDescriptor* t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:70
                                                                                 width:size
                                                                                height:size
                                                                             mipmapped:NO];
    t.usage = 1 | 4;
    return [device() newTextureWithDescriptor:t];
}

static MTLRenderPassDescriptor* clear_pass(id texture, double red, double green, double blue) {
    MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
    MTLRenderPassAttachmentDescriptor* colour = [pass colorAttachments][0];
    colour.texture = texture;
    colour.loadAction = 2;
    colour.clearColor = (MTLClearColor){red, green, blue, 1.0};
    return pass;
}

static void read_back(id<MTLCommandBuffer> commands, id texture, NSUInteger size, id buffer) {
    id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
    [blit copyFromTexture:texture
                     sourceSlice:0
                     sourceLevel:0
                    sourceOrigin:(MTLOrigin){0, 0, 0}
                      sourceSize:(MTLSize){size, size, 1}
                        toBuffer:buffer
               destinationOffset:0
          destinationBytesPerRow:size * 4
        destinationBytesPerImage:size * size * 4];
    [blit endEncoding];
}

int probe_pass_defaults(void) {
    MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
    MTLRenderPassAttachmentDescriptor* colour = [pass colorAttachments][0];
    MTLRenderPassAttachmentDescriptor* depth = [pass depthAttachment];
    MTLRenderPassAttachmentDescriptor* replaced = [[MTLRenderPassAttachmentDescriptor alloc] init];
    [pass colorAttachments][1] = replaced;
    [replaced release];
    return colour != nil && colour == [pass colorAttachments][0] && [pass colorAttachments][1] == replaced &&
           [pass colorAttachments][8] == nil && colour.loadAction == 0 && colour.storeAction == 1 &&
           colour.clearColor.alpha == 1.0 && colour.texture == nil && depth.loadAction == 2 && depth.storeAction == 0 &&
           depth.clearDepth == 1.0 && [pass stencilAttachment].loadAction == 2;
}

static int g_scheduled, g_completed, g_completed_status;

// Clears a texture, copies it out, and counts the handlers: 1 when the
// pixels, the status and both handlers are right.
int probe_clear_and_read(void) {
    id<MTLTexture> texture = target(8);
    id<MTLBuffer> pixels = [device() newBufferWithLength:8 * 8 * 4 options:0];
    id<MTLCommandBuffer> commands = [queue() commandBuffer];
    if (texture == nil || pixels == nil || commands == nil) return -1;
    if ([commands status] != 0 || [commands device] != (id)device() || [commands commandQueue] != (id)queue())
        return -2;
    id<MTLRenderCommandEncoder> render =
        [commands renderCommandEncoderWithDescriptor:clear_pass(texture, 1.0, 0.5, 0.25)];
    if (render == nil) return -3;
    [render endEncoding];
    read_back(commands, texture, 8, pixels);
    [commands addScheduledHandler:^(id<MTLCommandBuffer> buffer) {
      if (buffer == commands) g_scheduled++;
    }];
    [commands addCompletedHandler:^(id<MTLCommandBuffer> buffer) {
      g_completed_status = (int)[buffer status];
      g_completed++;
    }];
    [commands commit];
    [commands commit];
    [commands waitUntilCompleted];
    const unsigned char* bytes = [pixels contents];
    int ok = bytes[0] == 255 && bytes[1] >= 127 && bytes[1] <= 129 && bytes[2] >= 63 && bytes[2] <= 65 &&
             bytes[3] == 255 && [commands status] == 4 && [commands error] == nil && g_scheduled == 1 &&
             g_completed == 1 && g_completed_status == 4;
    [texture release];
    [pixels release];
    return ok;
}

// A pass with nothing to draw to gives no encoder.
int probe_bad_pass(void) {
    id<MTLCommandBuffer> commands = [queue() commandBuffer];
    return [commands renderCommandEncoderWithDescriptor:[MTLRenderPassDescriptor renderPassDescriptor]] == nil &&
           [commands renderCommandEncoderWithDescriptor:nil] == nil;
}

// Uploads the middle 2x2 of a cleared 4x4 from rows 12 bytes apart.
int probe_replace_region(void) {
    id<MTLTexture> texture = target(4);
    id<MTLBuffer> pixels = [device() newBufferWithLength:4 * 4 * 4 options:0];
    id<MTLCommandBuffer> clear = [queue() commandBuffer];
    [[clear renderCommandEncoderWithDescriptor:clear_pass(texture, 0.0, 0.0, 0.0)] endEncoding];
    [clear commit];
    unsigned char rows[12 + 8];
    for (int i = 0; i < 20; i++) rows[i] = (unsigned char)(10 + i);
    [texture replaceRegion:(MTLRegion) { {1, 1, 0}, {2, 2, 1} } mipmapLevel:0 withBytes:rows bytesPerRow:12];
    // Refused, and nothing else changes: the region does not fit.
    [texture replaceRegion:(MTLRegion) { {3, 3, 0}, {2, 2, 1} } mipmapLevel:0 withBytes:rows bytesPerRow:12];
    [texture replaceRegion:(MTLRegion) { {0, 0, 0}, {2, 2, 1} } mipmapLevel:0 withBytes:rows bytesPerRow:4];
    [texture replaceRegion:(MTLRegion) { {0, 0, 0}, {2, 2, 1} } mipmapLevel:0 withBytes:0 bytesPerRow:12];
    id<MTLCommandBuffer> commands = [queue() commandBuffer];
    read_back(commands, texture, 4, pixels);
    [commands commit];
    [commands waitUntilCompleted];
    const unsigned char* bytes = [pixels contents];
    int ok = bytes[(1 * 4 + 1) * 4] == 10 && bytes[(1 * 4 + 2) * 4 + 3] == 17 && bytes[(2 * 4 + 1) * 4] == 22 &&
             bytes[(2 * 4 + 2) * 4 + 3] == 29 && bytes[0] == 0 && bytes[(3 * 4 + 3) * 4] == 0;
    [texture release];
    [pixels release];
    return ok;
}

// Uploads through the blit encoder and reads the same bytes back.
int probe_blit_upload(void) {
    id<MTLTexture> texture = target(2);
    const unsigned char source[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    id<MTLBuffer> from = [device() newBufferWithBytes:source length:16 options:0];
    id<MTLBuffer> pixels = [device() newBufferWithLength:16 options:0];
    id<MTLCommandBuffer> commands = [queue() commandBuffer];
    id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
    [blit copyFromBuffer:from
               sourceOffset:0
          sourceBytesPerRow:8
        sourceBytesPerImage:16
                 sourceSize:(MTLSize){2, 2, 1}
                  toTexture:texture
           destinationSlice:0
           destinationLevel:0
          destinationOrigin:(MTLOrigin){0, 0, 0}];
    [blit copyFromBuffer:nil
               sourceOffset:0
          sourceBytesPerRow:8
        sourceBytesPerImage:16
                 sourceSize:(MTLSize){2, 2, 1}
                  toTexture:texture
           destinationSlice:0
           destinationLevel:0
          destinationOrigin:(MTLOrigin){0, 0, 0}];
    [blit endEncoding];
    read_back(commands, texture, 2, pixels);
    [commands commit];
    [commands waitUntilCompleted];
    const unsigned char* bytes = [pixels contents];
    int ok = 1;
    for (int i = 0; i < 16; i++) ok = ok && bytes[i] == source[i];
    [texture release];
    [from release];
    [pixels release];
    return ok;
}

int probe_blit_buffers(void) {
    const unsigned char source[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    id<MTLBuffer> from = [device() newBufferWithBytes:source length:8 options:0];
    id<MTLBuffer> to = [device() newBufferWithLength:8 options:0];
    id<MTLCommandBuffer> commands = [queue() commandBuffer];
    id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
    [blit copyFromBuffer:from sourceOffset:4 toBuffer:to destinationOffset:0 size:4];
    [blit copyFromBuffer:from sourceOffset:4 toBuffer:to destinationOffset:6 size:4];
    [blit copyFromBuffer:nil sourceOffset:0 toBuffer:to destinationOffset:0 size:4];
    [blit endEncoding];
    [commands commit];
    [commands waitUntilCompleted];
    const unsigned char* bytes = [to contents];
    int ok = bytes[0] == 5 && bytes[3] == 8 && bytes[6] == 0;
    [from release];
    [to release];
    return ok;
}

static NSWindow* g_window;
static CAMetalLayer* g_layer;

int probe_new_layer_is_opaque(void) { return [[CAMetalLayer layer] isOpaque]; }

// A window whose content view hosts a Metal layer, as the client makes it.
int probe_layer_setup(void) {
    g_window = [[NSWindow alloc] initWithContentRect:(NSRect) { {100, 100}, {640, 360} }
                                           styleMask:15
                                             backing:2
                                               defer:NO];
    NSView* view = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {640, 360}}];
    [g_window setContentView:view];
    [view setLayer:[CAMetalLayer layer]];
    [view setWantsLayer:YES];
    g_layer = [view layer];
    if (view == nil) return -2;
    if (g_layer == nil) return -3;
    if ([g_layer nextDrawable] != nil) return -1;
    g_layer.device = device();
    g_layer.pixelFormat = 80;
    g_layer.framebufferOnly = YES;
    g_layer.drawableSize = (NSSize){640, 360};
    [g_window makeKeyAndOrderFront:nil];
    return g_layer.drawableSize.width == 640 ? 1 : -4;
}

// Clears and presents `frames` drawables; the number that were shown.
int probe_layer_frames(int frames) {
    int shown = 0;
    for (int i = 0; i < frames; i++) {
        pump_events();
        id<CAMetalDrawable> drawable = [g_layer nextDrawable];
        if (drawable == nil) continue;
        id<MTLTexture> texture = [drawable texture];
        if ([drawable layer] != g_layer || ![texture isFramebufferOnly] || [texture width] == 0) return -1;
        id<MTLCommandBuffer> commands = [queue() commandBuffer];
        [[commands renderCommandEncoderWithDescriptor:clear_pass(texture, 0.1, 0.3, 0.7)] endEncoding];
        [commands presentDrawable:drawable];
        [commands presentDrawable:nil];
        [commands commit];
        shown++;
    }
    return shown;
}

int probe_layer_width(void) {
    pump_events();
    id<CAMetalDrawable> drawable = [g_layer nextDrawable];
    int width = (int)[[drawable texture] width];
    [drawable present];
    return width;
}

void probe_layer_resize(int width, int height) { g_layer.drawableSize = (NSSize){width, height}; }

// A private render target the size of the layer, as the client makes the 3D world's.
void* probe_window_target(void) {
    MTLTextureDescriptor* t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:80
                                                                                 width:640
                                                                                height:360
                                                                             mipmapped:NO];
    t.usage = 1 | 4;
    t.storageMode = 2;
    return [device() newTextureWithDescriptor:t];
}

static NSView* g_panel;
static CAMetalLayer* g_panel_layer;

static int present_one(CAMetalLayer* layer) {
    pump_events();
    id<CAMetalDrawable> drawable = [layer nextDrawable];
    if (drawable == nil) return 0;
    id<MTLCommandBuffer> commands = [queue() commandBuffer];
    [[commands renderCommandEncoderWithDescriptor:clear_pass([drawable texture], 0.7, 0.3, 0.1)] endEncoding];
    [commands presentDrawable:drawable];
    [commands commit];
    return 1;
}

// A second layered view over the left half of the window, as Studio's panels sit over its content view.
int probe_panel_setup(void) {
    g_panel = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {320, 360}}];
    [g_panel setLayer:[CAMetalLayer layer]];
    [g_panel setWantsLayer:YES];
    [(NSView*)[g_window contentView] addSubview:g_panel];
    g_panel_layer = [g_panel layer];
    g_panel_layer.device = device();
    g_panel_layer.pixelFormat = 80;
    g_panel_layer.drawableSize = (NSSize){320, 360};
    // The panel first, so the content view's surface is made after it and starts on top.
    return present_one(g_layer) && present_one(g_panel_layer) && present_one(g_layer);
}

void* probe_content_layer(void) { return g_layer; }
void* probe_panel_layer(void) { return g_panel_layer; }
void probe_panel_hide(int hidden) {
    [g_panel setHidden:hidden != 0];
    pump_events();
}
void probe_panel_remove(void) {
    [g_panel removeFromSuperview];
    pump_events();
}

// The view in a second window, and the window it was made in closed, as when Studio undocks a panel.
void probe_layer_change_window(void) {
    NSWindow* next = [[NSWindow alloc] initWithContentRect:(NSRect) { {200, 200}, {640, 360} }
                                                 styleMask:15
                                                   backing:2
                                                     defer:NO];
    id view = [g_window contentView];
    [g_window setContentView:nil];
    [next setContentView:view];
    [next makeKeyAndOrderFront:nil];
    [g_window close];
    g_window = next;
    pump_events();
}

// A drawable taken before its window closes can still be presented without
// harm, and the layer gives no more.
int probe_layer_close(void) {
    id<CAMetalDrawable> held = [g_layer nextDrawable];
    if (held == nil) return -1;
    [g_window close];
    id<MTLCommandBuffer> commands = [queue() commandBuffer];
    [commands presentDrawable:held];
    [commands commit];
    [commands waitUntilCompleted];
    [held present];
    return [g_layer nextDrawable] == nil;
}

void* objc_autoreleasePoolPush(void);
void objc_autoreleasePoolPop(void* pool);
double CACurrentMediaTime(void);
int usleep(unsigned int micros);

static volatile double g_presented[2];
static volatile int g_presents_seen;

// The client lets go of the drawable once it is handed to the command
// buffer, so it is already released when the present happens.
static void present_timed(int index, double at, double after) {
    void* pool = objc_autoreleasePoolPush();
    pump_events();
    id<CAMetalDrawable> drawable = [g_layer nextDrawable];
    id<MTLCommandBuffer> commands = [queue() commandBuffer];
    [[commands renderCommandEncoderWithDescriptor:clear_pass([drawable texture], 0.2, 0.2, 0.2)] endEncoding];
    [drawable addPresentedHandler:^(id shown) {
      if ([shown layer] == g_layer) g_presented[index] = [shown presentedTime];
      __sync_fetch_and_add(&g_presents_seen, 1);
    }];
    if (at > 0) {
        [commands presentDrawable:drawable atTime:at];
    } else {
        [commands presentDrawable:drawable afterMinimumDuration:after];
    }
    [commands commit];
    objc_autoreleasePoolPop(pool);
}

int probe_layer_timed(void) {
    const double asked = CACurrentMediaTime() + 0.05;
    present_timed(0, asked, 0);
    present_timed(1, 0, 0.05);
    for (int i = 0; i < 400 && g_presents_seen < 2; i++) usleep(5000);
    if (g_presents_seen != 2) return -1;
    if (g_presented[0] < asked - 0.001) return -2;
    if (g_presented[1] - g_presented[0] < 0.049) return -3;
    return 1;
}

enum { kPacedFrames = 61 };
static volatile double g_paced[kPacedFrames];
static volatile int g_paced_seen;

// Average microseconds between frames presented back to back at a 1/60 s minimum, or negative on failure. Counted from
// when the first was handed over: if it is shown late, the ones after it may make up that time.
int probe_layer_paced(void) {
    double start = 0;
    g_paced_seen = 0;
    for (int i = 0; i < kPacedFrames; i++) {
        void* pool = objc_autoreleasePoolPush();
        pump_events();
        id<CAMetalDrawable> drawable = [g_layer nextDrawable];
        id<MTLCommandBuffer> commands = [queue() commandBuffer];
        [[commands renderCommandEncoderWithDescriptor:clear_pass([drawable texture], 0.2, 0.2, 0.2)] endEncoding];
        const int index = i;
        [drawable addPresentedHandler:^(id shown) {
          g_paced[index] = [shown presentedTime];
          __sync_fetch_and_add(&g_paced_seen, 1);
        }];
        [commands presentDrawable:drawable afterMinimumDuration:1.0 / 60.0];
        [commands commit];
        if (i == 0) start = CACurrentMediaTime();
        objc_autoreleasePoolPop(pool);
    }
    for (int i = 0; i < 400 && g_paced_seen < kPacedFrames; i++) usleep(5000);
    if (g_paced_seen != kPacedFrames) return -1;
    return (int)((g_paced[kPacedFrames - 1] - start) * 1e6 / (kPacedFrames - 1));
}

static id<MTLTexture> g_override_texture;

static unsigned char override_byte(int i) { return (unsigned char)(i * 3 + 1); }

void* probe_override_upload(void) {
    MTLTextureDescriptor* t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:70
                                                                                 width:4
                                                                                height:4
                                                                             mipmapped:YES];
    id<MTLTexture> texture = [device() newTextureWithDescriptor:t];
    unsigned char mip[16];
    for (int i = 0; i < 16; i++) mip[i] = 9;
    [texture replaceRegion:(MTLRegion) { {0, 0, 0}, {2, 2, 1} } mipmapLevel:1 withBytes:mip bytesPerRow:8];
    id<MTLBuffer> from = [device() newBufferWithLength:64 options:0];
    id<MTLCommandBuffer> commands = [queue() commandBuffer];
    id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
    [blit copyFromBuffer:from
               sourceOffset:0
          sourceBytesPerRow:16
        sourceBytesPerImage:64
                 sourceSize:(MTLSize){4, 4, 1}
                  toTexture:texture
           destinationSlice:0
           destinationLevel:0
          destinationOrigin:(MTLOrigin){0, 0, 0}];
    [blit endEncoding];
    unsigned char* bytes = [from contents];
    for (int i = 0; i < 64; i++) bytes[i] = override_byte(i);
    [commands commit];
    [commands waitUntilCompleted];
    [from release];
    g_override_texture = texture;
    return texture;
}

int probe_override_readback(void) {
    id<MTLBuffer> pixels = [device() newBufferWithLength:64 options:0];
    id<MTLCommandBuffer> commands = [queue() commandBuffer];
    read_back(commands, g_override_texture, 4, pixels);
    [commands commit];
    [commands waitUntilCompleted];
    const unsigned char* bytes = [pixels contents];
    int ok = [g_override_texture width] == 4 && [g_override_texture pixelFormat] == 70;
    for (int i = 0; i < 64; i++) ok = ok && bytes[i] == override_byte(i);
    [pixels release];
    return ok;
}

void probe_override_release(void) {
    [g_override_texture release];
    g_override_texture = nil;
}

int main(void) { return 0; }

// --- Shaders, pipelines, draws and dispatches. The test passes its shaders
// in as metallibs (tests/metal/test_shaders.h).

@interface NSString (Probe)
+ (id)stringWithUTF8String:(const char*)text;
@end
extern id dispatch_data_create(const void* bytes, unsigned long size, id queue, void* destructor);

typedef struct {
    double originX, originY, width, height, znear, zfar;
} MTLViewport;
typedef struct {
    NSUInteger x, y, width, height;
} MTLScissorRect;

@interface MTLVertexAttributeDescriptor : NSObject
@property NSUInteger format, offset, bufferIndex;
@end
@interface MTLVertexBufferLayoutDescriptor : NSObject
@property NSUInteger stride, stepFunction, stepRate;
@end
@interface MTLVertexAttributeDescriptorArray : NSObject
- (MTLVertexAttributeDescriptor*)objectAtIndexedSubscript:(NSUInteger)index;
@end
@interface MTLVertexBufferLayoutDescriptorArray : NSObject
- (MTLVertexBufferLayoutDescriptor*)objectAtIndexedSubscript:(NSUInteger)index;
@end
@interface MTLVertexDescriptor : NSObject
+ (MTLVertexDescriptor*)vertexDescriptor;
- (MTLVertexAttributeDescriptorArray*)attributes;
- (MTLVertexBufferLayoutDescriptorArray*)layouts;
@end
@interface MTLRenderPipelineColorAttachmentDescriptor : NSObject
@property NSUInteger pixelFormat, writeMask, sourceRGBBlendFactor, destinationRGBBlendFactor;
@property(getter=isBlendingEnabled) BOOL blendingEnabled;
@end
@interface MTLRenderPipelineColorAttachmentDescriptorArray : NSObject
- (MTLRenderPipelineColorAttachmentDescriptor*)objectAtIndexedSubscript:(NSUInteger)index;
@end
@interface MTLRenderPipelineDescriptor : NSObject
@property(retain) id vertexFunction, fragmentFunction, vertexDescriptor;
@property NSUInteger sampleCount;
- (MTLRenderPipelineColorAttachmentDescriptorArray*)colorAttachments;
@end
@interface MTLDepthStencilDescriptor : NSObject
@property NSUInteger depthCompareFunction;
@property(getter=isDepthWriteEnabled) BOOL depthWriteEnabled;
@end
@interface MTLSamplerDescriptor : NSObject
@property NSUInteger minFilter, maxAnisotropy;
@property float lodMinClamp, lodMaxClamp;
@end
@interface MTLCaptureManager : NSObject
+ (id)sharedCaptureManager;
- (BOOL)isCapturing;
@end

@protocol ProbeDrawing
- (id)newLibraryWithData:(id)data error:(id*)error;
- (id)newLibraryWithSource:(id)source options:(id)options error:(id*)error;
- (id)newFunctionWithName:(id)name;
- (NSArray*)functionNames;
- (NSUInteger)functionType;
- (id)newRenderPipelineStateWithDescriptor:(id)descriptor error:(id*)error;
- (id)newComputePipelineStateWithFunction:(id)function error:(id*)error;
- (id)newDepthStencilStateWithDescriptor:(id)descriptor;
- (id)newSamplerStateWithDescriptor:(id)descriptor;
- (void)setRenderPipelineState:(id)state;
- (void)setDepthStencilState:(id)state;
- (void)setVertexBuffer:(id)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)index;
- (void)setFragmentBuffer:(id)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)index;
- (void)setFragmentBufferOffset:(NSUInteger)offset atIndex:(NSUInteger)index;
- (void)setFragmentTexture:(id)texture atIndex:(NSUInteger)index;
- (void)setFragmentSamplerState:(id)sampler atIndex:(NSUInteger)index;
- (void)setViewport:(MTLViewport)viewport;
- (void)setScissorRect:(MTLScissorRect)rect;
- (void)setCullMode:(NSUInteger)mode;
- (void)setFrontFacingWinding:(NSUInteger)winding;
- (void)setDepthBias:(float)bias slopeScale:(float)slope clamp:(float)clamp;
- (void)setDepthClipMode:(NSUInteger)mode;
- (void)setTriangleFillMode:(NSUInteger)mode;
- (void)setStencilReferenceValue:(unsigned)value;
- (void)pushDebugGroup:(id)name;
- (void)popDebugGroup;
- (void)drawPrimitives:(NSUInteger)primitive vertexStart:(NSUInteger)start vertexCount:(NSUInteger)count;
- (void)drawIndexedPrimitives:(NSUInteger)primitive
                   indexCount:(NSUInteger)count
                    indexType:(NSUInteger)type
                  indexBuffer:(id)buffer
            indexBufferOffset:(NSUInteger)offset;
- (id)computeCommandEncoder;
- (void)setComputePipelineState:(id)state;
- (void)setBuffer:(id)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)index;
- (void)setBufferOffset:(NSUInteger)offset atIndex:(NSUInteger)index;
- (void)dispatchThreadgroups:(MTLSize)groups threadsPerThreadgroup:(MTLSize)threads;
- (void)generateMipmapsForTexture:(id)texture;
- (void)copyFromTexture:(id)source
            sourceSlice:(NSUInteger)slice
            sourceLevel:(NSUInteger)level
           sourceOrigin:(MTLOrigin)origin
             sourceSize:(MTLSize)size
              toTexture:(id)target
       destinationSlice:(NSUInteger)targetSlice
       destinationLevel:(NSUInteger)targetLevel
      destinationOrigin:(MTLOrigin)targetOrigin;
@end

static id function_from(const void* metallib, NSUInteger size) {
    id error = nil;
    id library = [(id)device() newLibraryWithData:dispatch_data_create(metallib, size, nil, 0) error:&error];
    if (library == nil || error != nil || [[library functionNames] count] != 1) return nil;
    if ([library newFunctionWithName:[NSString stringWithUTF8String:"absent"]] != nil) return nil;
    return [library newFunctionWithName:[NSString stringWithUTF8String:"main0"]];
}

// What cannot become a library gives nil and an error.
int probe_bad_libraries(void) {
    id error = nil;
    if ([(id)device() newLibraryWithData:dispatch_data_create("no", 2, nil, 0) error:&error] != nil || error == nil)
        return -1;
    error = nil;
    id source = [NSString stringWithUTF8String:"fragment float4 f() { return float4(1); }"];
    if ([(id)device() newLibraryWithSource:source options:nil error:&error] != nil || error == nil) return -2;
    return
        [(id)device() newLibraryWithData:nil error:0] == nil && ![[MTLCaptureManager sharedCaptureManager] isCapturing];
}

// Draws the test's triangle over the left half of a target: 1 when the
// descriptors' defaults, the states and the pixels are right.
int probe_draw(const void* vertex_lib, NSUInteger vertex_size, const void* fragment_lib, NSUInteger fragment_size) {
    id vertex = function_from(vertex_lib, vertex_size);
    id fragment = function_from(fragment_lib, fragment_size);
    if (vertex == nil || fragment == nil || [vertex functionType] != 1 || [fragment functionType] != 2) return -1;

    MTLRenderPipelineDescriptor* descriptor = [[MTLRenderPipelineDescriptor alloc] init];
    MTLRenderPipelineColorAttachmentDescriptor* colour = [descriptor colorAttachments][0];
    if (colour.writeMask != 15 || colour.sourceRGBBlendFactor != 1 || colour.destinationRGBBlendFactor != 0 ||
        colour.blendingEnabled || descriptor.sampleCount != 1) {
        return -2;
    }
    id error = nil;
    if ([(id)device() newRenderPipelineStateWithDescriptor:descriptor error:&error] != nil || error == nil) return -3;
    colour.pixelFormat = 70;
    descriptor.vertexFunction = vertex;
    descriptor.fragmentFunction = fragment;
    MTLVertexDescriptor* vertices = [MTLVertexDescriptor vertexDescriptor];
    if ([vertices layouts][0].stepFunction != 1 || [vertices attributes][1].format != 0) return -4;
    [vertices attributes][0].format = 31;
    [vertices attributes][1].format = 31;
    [vertices attributes][1].offset = 16;
    [vertices layouts][0].stride = 32;
    descriptor.vertexDescriptor = vertices;
    error = nil;
    id pipeline = [(id)device() newRenderPipelineStateWithDescriptor:descriptor error:&error];
    if (pipeline == nil || error != nil) return -5;

    MTLDepthStencilDescriptor* depth = [[MTLDepthStencilDescriptor alloc] init];
    if (depth.depthCompareFunction != 7 || depth.depthWriteEnabled) return -6;
    id depth_state = [(id)device() newDepthStencilStateWithDescriptor:depth];
    MTLSamplerDescriptor* sampling = [[MTLSamplerDescriptor alloc] init];
    sampling.lodMaxClamp = 4.0f;
    sampling.minFilter = 1;
    id sampler = [(id)device() newSamplerStateWithDescriptor:sampling];
    if (depth_state == nil || sampler == nil || sampling.lodMaxClamp != 4.0f || sampling.maxAnisotropy != 1) return -7;

    const float corners[] = {-1, 1, 0, 1, 1, 1, 1, 1, 3, 1, 0, 1, 1, 1, 1, 1, -1, -3, 0, 1, 1, 1, 1, 1};
    const float still[4] = {0, 0, 0, 0};
    const float tints[] = {0, 0, 1, 1, 1, 0.5f, 0.25f, 1};
    id<MTLBuffer> mesh = [device() newBufferWithBytes:corners length:sizeof(corners) options:0];
    id<MTLBuffer> offset = [device() newBufferWithBytes:still length:sizeof(still) options:0];
    id<MTLBuffer> tint = [device() newBufferWithBytes:tints length:sizeof(tints) options:0];
    id<MTLTexture> texture = target(8);
    id<MTLBuffer> pixels = [device() newBufferWithLength:8 * 8 * 4 options:0];
    id<MTLCommandBuffer> commands = [queue() commandBuffer];
    id render = [commands renderCommandEncoderWithDescriptor:clear_pass(texture, 0.0, 0.0, 0.0)];
    if (render == nil) return -8;
    [render pushDebugGroup:[NSString stringWithUTF8String:"probe"]];
    [render setRenderPipelineState:pipeline];
    [render setDepthStencilState:depth_state];
    [render setVertexBuffer:mesh offset:0 atIndex:0];
    [render setVertexBuffer:offset offset:0 atIndex:1];
    [render setFragmentBuffer:tint offset:0 atIndex:0];
    [render setFragmentBufferOffset:16 atIndex:0];
    [render setFragmentSamplerState:sampler atIndex:0];
    [render setViewport:(MTLViewport){0, 0, 8, 8, 0, 1}];
    [render setScissorRect:(MTLScissorRect){0, 0, 4, 8}];
    [render setCullMode:2];
    [render setFrontFacingWinding:0];
    [render setDepthBias:0 slopeScale:0 clamp:0];
    [render setDepthClipMode:0];
    [render setTriangleFillMode:0];
    [render setStencilReferenceValue:0];
    [render drawPrimitives:3 vertexStart:0 vertexCount:3];
    [render popDebugGroup];
    [render endEncoding];
    read_back(commands, texture, 8, pixels);
    [commands commit];
    [commands waitUntilCompleted];
    const unsigned char* bytes = [pixels contents];
    const unsigned char* right = bytes + 7 * 4;
    int ok = [commands status] == 4 && bytes[0] == 255 && bytes[1] >= 127 && bytes[1] <= 129 && bytes[2] >= 63 &&
             bytes[2] <= 65 && right[0] == 0 && right[1] == 0 && right[2] == 0;
    [pipeline release];
    [depth_state release];
    [sampler release];
    [texture release];
    return ok;
}

int probe_override_first_draw(const void* vertex_lib, NSUInteger vertex_size, const void* fragment_lib,
                              NSUInteger fragment_size) {
    id vertex = function_from(vertex_lib, vertex_size);
    id fragment = function_from(fragment_lib, fragment_size);
    if (vertex == nil || fragment == nil) return -1;
    MTLRenderPipelineDescriptor* descriptor = [[MTLRenderPipelineDescriptor alloc] init];
    [descriptor colorAttachments][0].pixelFormat = 70;
    descriptor.vertexFunction = vertex;
    descriptor.fragmentFunction = fragment;
    MTLVertexDescriptor* vertices = [MTLVertexDescriptor vertexDescriptor];
    [vertices attributes][0].format = 31;
    [vertices attributes][1].format = 31;
    [vertices attributes][1].offset = 16;
    [vertices layouts][0].stride = 32;
    descriptor.vertexDescriptor = vertices;
    id error = nil;
    id pipeline = [(id)device() newRenderPipelineStateWithDescriptor:descriptor error:&error];
    if (pipeline == nil || error != nil) return -2;
    MTLSamplerDescriptor* sampling = [[MTLSamplerDescriptor alloc] init];
    id sampler = [(id)device() newSamplerStateWithDescriptor:sampling];
    if (sampler == nil) return -3;

    const float corners[] = {-1,   1,    0, 1, 0.5f, 0.5f, 0, 1, 3,    1,    0, 1,
                             0.5f, 0.5f, 0, 1, -1,   -3,   0, 1, 0.5f, 0.5f, 0, 1};
    const float still[4] = {0, 0, 0, 0};
    id<MTLBuffer> mesh = [device() newBufferWithBytes:corners length:sizeof(corners) options:0];
    id<MTLBuffer> offset = [device() newBufferWithBytes:still length:sizeof(still) options:0];
    MTLTextureDescriptor* t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:70
                                                                                 width:4
                                                                                height:4
                                                                             mipmapped:YES];
    id<MTLTexture> sampled = [device() newTextureWithDescriptor:t];
    unsigned char level[64];
    for (int i = 0; i < 64; i++) level[i] = override_byte(i);
    [sampled replaceRegion:(MTLRegion) { {0, 0, 0}, {4, 4, 1} } mipmapLevel:0 withBytes:level bytesPerRow:16];

    id<MTLTexture> drawn = target(8);
    id<MTLBuffer> pixels = [device() newBufferWithLength:8 * 8 * 4 options:0];
    id<MTLCommandBuffer> commands = [queue() commandBuffer];
    id render = [commands renderCommandEncoderWithDescriptor:clear_pass(drawn, 0.0, 0.0, 0.0)];
    if (render == nil) return -4;
    [render setRenderPipelineState:pipeline];
    [render setVertexBuffer:mesh offset:0 atIndex:0];
    [render setVertexBuffer:offset offset:0 atIndex:1];
    [render setFragmentTexture:sampled atIndex:0];
    [render setFragmentSamplerState:sampler atIndex:0];
    [render setViewport:(MTLViewport){0, 0, 8, 8, 0, 1}];
    [render drawPrimitives:3 vertexStart:0 vertexCount:3];
    [render endEncoding];
    read_back(commands, drawn, 8, pixels);
    [commands commit];
    [commands waitUntilCompleted];
    const unsigned char* centre = (const unsigned char*)[pixels contents] + (4 * 8 + 4) * 4;
    int result = [commands status] == 4 ? centre[0] : -5;
    if (centre[0] != centre[1] || centre[1] != centre[2]) result = -1000 - centre[0];
    [pipeline release];
    [sampler release];
    [sampled release];
    [drawn release];
    return result;
}

// The test's kernel over a grid of eight threads: 1 when each wrote its word.
int probe_compute(const void* kernel_lib, NSUInteger kernel_size) {
    id kernel = function_from(kernel_lib, kernel_size);
    if (kernel == nil || [kernel functionType] != 3) return -1;
    id error = nil;
    id state = [(id)device() newComputePipelineStateWithFunction:kernel error:&error];
    if (state == nil || error != nil) return -2;
    if ([(id)device() newComputePipelineStateWithFunction:nil error:&error] != nil || error == nil) return -3;
    const unsigned bases[2] = {7, 100};
    id<MTLBuffer> out = [device() newBufferWithLength:8 * 4 options:0];
    id<MTLBuffer> in = [device() newBufferWithBytes:bases length:sizeof(bases) options:0];
    id<MTLCommandBuffer> commands = [queue() commandBuffer];
    id compute = [(id)commands computeCommandEncoder];
    if (compute == nil) return -4;
    [compute setComputePipelineState:state];
    [compute setBuffer:out offset:0 atIndex:0];
    [compute setBuffer:in offset:0 atIndex:1];
    [compute setBufferOffset:4 atIndex:1];
    [compute dispatchThreadgroups:(MTLSize){2, 1, 1} threadsPerThreadgroup:(MTLSize){4, 1, 1}];
    [compute endEncoding];
    [commands commit];
    [commands waitUntilCompleted];
    const unsigned* words = [out contents];
    for (unsigned i = 0; i < 8; i++) {
        if (words[i] != 100 + i) return -5;
    }
    return [commands status] == 4;
}

// Copies a cleared texture into another: 1 when the copy has its colour.
int probe_blit_textures(void) {
    id<MTLTexture> source = target(4);
    id<MTLTexture> copy = target(4);
    id<MTLBuffer> pixels = [device() newBufferWithLength:4 * 4 * 4 options:0];
    id<MTLCommandBuffer> commands = [queue() commandBuffer];
    [[commands renderCommandEncoderWithDescriptor:clear_pass(source, 1.0, 0.0, 1.0)] endEncoding];
    id blit = [commands blitCommandEncoder];
    [blit copyFromTexture:source
              sourceSlice:0
              sourceLevel:0
             sourceOrigin:(MTLOrigin){0, 0, 0}
               sourceSize:(MTLSize){4, 4, 1}
                toTexture:copy
         destinationSlice:0
         destinationLevel:0
        destinationOrigin:(MTLOrigin){0, 0, 0}];
    [blit generateMipmapsForTexture:copy];
    [blit endEncoding];
    read_back(commands, copy, 4, pixels);
    [commands commit];
    [commands waitUntilCompleted];
    const unsigned char* bytes = [pixels contents];
    return [commands status] == 4 && bytes[0] == 255 && bytes[1] == 0 && bytes[2] == 255 && bytes[3] == 255;
}
