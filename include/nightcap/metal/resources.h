// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_METAL_RESOURCES_H_
#define NIGHTCAP_METAL_RESOURCES_H_

#include <vulkan/vulkan.h>

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <utility>

#include "nightcap/base/result.h"
#include "nightcap/metal/device.h"
#include "nightcap/metal/pixel_format.h"

struct VmaAllocation_T;

namespace nightcap::metal {

// MTLStorageMode.
enum class StorageMode : std::uint64_t { kShared = 0, kManaged = 1, kPrivate = 2, kMemoryless = 3 };

// MTLTextureType.
enum class TextureType : std::uint64_t {
    k1D = 0,
    k1DArray = 1,
    k2D = 2,
    k2DArray = 3,
    k2DMultisample = 4,
    kCube = 5,
    kCubeArray = 6,
    k3D = 7,
    k2DMultisampleArray = 8,
};

inline constexpr std::uint64_t kTextureUsageShaderRead = 1;
inline constexpr std::uint64_t kTextureUsageShaderWrite = 2;
inline constexpr std::uint64_t kTextureUsageRenderTarget = 4;

std::int64_t LiveBuffers();
std::int64_t LiveTextures();

struct BufferTwin;
class TwinBook;

class Buffer final : public std::enable_shared_from_this<Buffer> {
public:
    // A private buffer has no contents(); the others stay mapped for life.
    static Result<std::shared_ptr<Buffer>> Create(std::shared_ptr<Device> device, std::uint64_t length,
                                                  StorageMode storage);
    // For Nightcap's own uploads, written whole before use: not zeroed, never host-backed.
    static Result<std::shared_ptr<Buffer>> CreateStaging(std::shared_ptr<Device> device, std::uint64_t length);
    ~Buffer();

private:
    struct Key {};

public:
    explicit Buffer(Key);

    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    // What the GPU uses: a managed buffer's twin once it has one (buffer_twin.h).
    VkBuffer handle() const {
        if (const VkBuffer twin = twin_.load(std::memory_order_acquire); twin != VK_NULL_HANDLE) return twin;
        if (wants_twin_.load(std::memory_order_acquire)) {
            if (const VkBuffer twin = Twin(); twin != VK_NULL_HANDLE) return twin;
        }
        // Twin() may have published one since the first look.
        const VkBuffer twin = twin_.load(std::memory_order_acquire);
        return twin != VK_NULL_HANDLE ? twin : host_handle();
    }
    // The pages the client writes. A host-backed buffer joins the GPU the first time this is asked.
    VkBuffer host_handle() const {
        const VkBuffer buffer = buffer_.load(std::memory_order_acquire);
        return buffer != VK_NULL_HANDLE ? buffer : JoinGpu();
    }
    bool on_gpu() const {
        return twin_.load(std::memory_order_acquire) != VK_NULL_HANDLE ||
               (wants_twin_.load(std::memory_order_acquire) && Twin() != VK_NULL_HANDLE) ||
               buffer_.load(std::memory_order_acquire) != VK_NULL_HANDLE;
    }
    // didModifyRange: the GPU sees those bytes from the next submission on.
    void Modified(std::uint64_t offset, std::uint64_t bytes) const;
    // Copying out stops paying once it has copied the buffer's length: a ring
    // reused for uploads then joins the GPU instead.
    bool CopyOut(std::uint64_t bytes) const {
        return copied_.fetch_add(bytes, std::memory_order_relaxed) + bytes <= length_;
    }
    std::uint64_t length() const { return length_; }
    void* contents() const { return contents_; }
    // Makes CPU writes to a VMA-backed range visible to the GPU. Free on
    // coherent memory; Intel GPUs without a shared LLC have none that is cached.
    void Flush(std::uint64_t offset, std::uint64_t bytes) const;
    StorageMode storage() const { return storage_; }
    bool FirstUseBy(std::uint64_t submission) const {
        if (used_by_.load(std::memory_order_relaxed) == submission) return false;
        used_by_.store(submission, std::memory_order_relaxed);
        return true;
    }
    // Where the last copies into and out of it stand in submission order (see copy_order.h).
    std::atomic<std::uint64_t>& copy_wrote() const { return copy_wrote_; }
    std::atomic<std::uint64_t>& copy_read() const { return copy_read_; }

private:
    friend class TwinBook;

    VkBuffer JoinGpu() const;
    VkBuffer Twin() const;

    mutable std::atomic<std::uint64_t> used_by_{0};
    mutable std::atomic<std::uint64_t> copied_{0};
    mutable std::atomic<std::uint64_t> copy_wrote_{0}, copy_read_{0};
    std::shared_ptr<Device> device_;
    mutable std::atomic<VkBuffer> buffer_{VK_NULL_HANDLE};
    VmaAllocation_T* allocation_ = nullptr;
    // A host-backed buffer's pages (length 0 otherwise) and, once on the GPU, their import.
    std::uint64_t host_size_ = 0;
    mutable VkDeviceMemory host_memory_ = VK_NULL_HANDLE;
    bool staging_ = false;
    std::uint64_t length_ = 0;
    std::uint64_t allocated_ = 0;
    void* contents_ = nullptr;
    StorageMode storage_ = StorageMode::kShared;
    mutable std::atomic<bool> wants_twin_{false};
    mutable std::atomic<VkBuffer> twin_{VK_NULL_HANDLE};
    mutable std::unique_ptr<BufferTwin> twin_state_;
};

struct TextureDescriptor {
    TextureType type = TextureType::k2D;
    std::uint64_t pixel_format = 0;
    std::uint32_t width = 1;
    std::uint32_t height = 1;
    std::uint32_t depth = 1;
    std::uint32_t mip_levels = 1;
    std::uint32_t sample_count = 1;
    std::uint32_t array_length = 1;
    std::uint64_t usage = kTextureUsageShaderRead;
    StorageMode storage = StorageMode::kManaged;
};

// What a drawable's texture wraps can be destroyed under it: by a resize,
// or when its window closes.
class ImageOwner {
public:
    virtual ~ImageOwner() = default;
    // Keeps the images as they are while a caller checks and uses one.
    virtual std::unique_lock<std::recursive_mutex> Hold() = 0;
    virtual bool IsLive(std::uint64_t generation) = 0;
    // A submit that waits on the image's acquire semaphore signals `value` on
    // `timeline`, which lives as long as `owner`.
    virtual void Waited(VkSemaphore /*acquired*/, VkSemaphore /*timeline*/, std::uint64_t /*value*/,
                        std::weak_ptr<const void> /*owner*/) {}
};

class Texture final : public std::enable_shared_from_this<Texture> {
public:
    // Fails for a pixel format, size or sample count the device cannot make.
    // A screen-sized render target is made at the render scale unless `as_asked`.
    static Result<std::unique_ptr<Texture>> Create(std::shared_ptr<Device> device, const TextureDescriptor& descriptor,
                                                   bool as_asked = false);
    // `owner` answers whether its `generation` of the image and view exists;
    // `acquired` is signalled once the image may be drawn to.
    static std::unique_ptr<Texture> WrapSwapchainImage(VkImage image, VkImageView view, VkSemaphore acquired,
                                                       std::uint64_t pixel_format, VkExtent2D extent,
                                                       std::shared_ptr<ImageOwner> owner, std::uint64_t generation);
    ~Texture();

    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    VkImage image() const { return image_; }
    // Every level and slice, for sampling.
    VkImageView view() const { return view_; }
    // One level of one slice, for rendering into. Null if it cannot be made.
    VkImageView AttachmentView(std::uint32_t level, std::uint32_t slice);

    // The whole image's layout once the queue has run everything submitted so
    // far. Written only under the device's queue lock.
    VkImageLayout submitted_layout() const { return submitted_layout_.load(std::memory_order_relaxed); }
    void set_submitted_layout(VkImageLayout layout) { submitted_layout_.store(layout, std::memory_order_relaxed); }
    // The layout the last encoded commands left: where a command buffer that
    // has not used the image yet expects to find it. Submits correct a wrong guess.
    VkImageLayout recorded_layout() const { return recorded_layout_.load(std::memory_order_relaxed); }
    void set_recorded_layout(VkImageLayout layout) { recorded_layout_.store(layout, std::memory_order_relaxed); }
    // The image as made, which may be smaller than asked (see SetSceneRenderScale).
    const TextureDescriptor& descriptor() const { return descriptor_; }
    // The width and height the client asked for and reads back.
    VkExtent2D asked() const { return asked_; }
    bool scaled() const { return asked_.width != descriptor_.width || asked_.height != descriptor_.height; }
    const PixelFormat& format() const { return format_; }
    // Array layers as Vulkan counts them: a cube is six.
    std::uint32_t layers() const;
    // The size of one mip level; depth is 1 unless the texture is 3D.
    VkExtent3D LevelExtent(std::uint32_t level) const;
    bool is_drawable() const { return device_ == nullptr; }
    // Bytes of device memory the texture holds; 0 for a drawable's, which the swapchain owns.
    std::uint64_t allocated() const { return allocated_; }
    // Null unless the texture is a drawable's.
    ImageOwner* owner() const { return owner_.get(); }
    // Always true for a texture that owns its image.
    bool IsLive() const { return owner_ == nullptr || owner_->IsLive(generation_); }
    // A drawable's acquire semaphore until submitted commands have waited on
    // it; null after that. Read and cleared with the owner held.
    VkSemaphore acquire_wait() const { return acquire_wait_; }
    void clear_acquire_wait() { acquire_wait_ = VK_NULL_HANDLE; }

private:
    Texture() = default;

    std::shared_ptr<Device> device_;
    VkImage image_ = VK_NULL_HANDLE;
    VkImageView view_ = VK_NULL_HANDLE;
    VmaAllocation_T* allocation_ = nullptr;
    std::uint64_t allocated_ = 0;
    TextureDescriptor descriptor_;
    VkExtent2D asked_{};
    PixelFormat format_;
    std::atomic<VkImageLayout> recorded_layout_{VK_IMAGE_LAYOUT_UNDEFINED};
    std::atomic<VkImageLayout> submitted_layout_{VK_IMAGE_LAYOUT_UNDEFINED};
    std::shared_ptr<ImageOwner> owner_;
    std::uint64_t generation_ = 0;
    VkSemaphore acquire_wait_ = VK_NULL_HANDLE;
    std::mutex views_lock_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, VkImageView> attachment_views_;
};

}

#endif
