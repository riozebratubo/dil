// DIL - the Vulkan backend. See dil_gpu.h.
//
// dil_gl.cpp's renderer, drawn the Vulkan way: the same draw list, the same layers with their per-size pool and their
// frame-to-frame cache, the same effects (blur on a halved copy -- or smaller, the graphics work -- shadow, the variants) and
// ShaderEffects -- only the shaders are SPIR-V that dilc made when DIL was built (dilc --spirv-builtins for the
// built-ins, --spirv-embed for a screen's own), because there is no GLSL compiler here.
//
// libvulkan.so.1 is opened with dlopen (dil_dl_vulkan.h): a machine with no Vulkan driver simply has no Vulkan, and
// the host stays on GL. One frame is in flight at a time: render() records into one command buffer, frame_end()
// submits and presents, and the next frame starts by waiting for its fence. That costs some overlap and buys a
// design with no hazards between a layer's texture and the pass that reuses it.
//
// Texture pixels travel the same way Metal's do: upload() queues a staging buffer, and the queue is recorded at the
// head of the next frame's command buffer (record_pending_uploads), so a burst of new glyphs stalls nothing. Only an
// upload asked for while the frame is already recording runs synchronously (flush_uploads_now).
//
// Coordinates: every pass is drawn with the item's top in row 0 of its target, which in Vulkan (clip y down, image
// row 0 on top) is the projection GL uses for a layer, `ortho(..., flip_y = true)`.
//
// Two ways to a frame. Windowed: frame_begin() acquires a swapchain image and clears it, render() draws into it,
// frame_end() presents. Headless: render_to_rgba() draws into an image of its own and reads it back, which is what the
// tests compare with GL.

#include "dil/render/dil_gpu.h"

#ifdef DIL_HAVE_VULKAN

#include "dil/runtime/dil_log.h"
#include "dil/support/linux/dil_dl_vulkan.h"

#include "dil_spirv_builtins.h"

#include <dlfcn.h>
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace dil {
namespace gpu {
namespace vulkan {

using namespace ::dil::vk;

namespace {

namespace sp = ::dil::gpu::spirv;

constexpr uint32_t kUboAlign   = 256;      // dynamic offsets are multiples of this (>= the device's limit)
constexpr uint32_t kUboBlocks  = 4096;     // per frame
constexpr uint32_t kFxQuads    = 1024;     // effect passes' quads per frame
constexpr uint32_t kFrames     = 2;        // in flight at once (P9)
constexpr int      kMaxTarget  = 4096;

void complain(const char* what, const char* detail) { ::dil::log_error("dil", "vulkan: %s: %s", what, detail); }

//-----------------------------------------------------------------------------
// State
//-----------------------------------------------------------------------------

struct Buf
{
    VkBuffer       b   = VK_NULL_HANDLE;
    VkDeviceMemory m   = VK_NULL_HANDLE;
    void*          map = nullptr;
    VkDeviceSize   size = 0;
};

// An image DIL samples: a picture, the font atlas, or a layer's pixels.
struct Tex
{
    VkImage         img  = VK_NULL_HANDLE;
    VkDeviceMemory  mem  = VK_NULL_HANDLE;
    VkImageView     view = VK_NULL_HANDLE;
    VkDescriptorSet set  = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;   // the pool `set` came from
    // The same image with the Nearest and the Mipmap samplers,
    // made the first time a command asks.
    VkDescriptorSet  set_s[2]  = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkDescriptorPool pool_s[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    uint32_t        levels = 1;   // mip levels
    int             w = 0, h = 0;
    bool            used = false;
};

struct Target
{
    Tex         t;
    VkFramebuffer fb = VK_NULL_HANDLE;   // none for a mip target, which is only copied and blitted into
    // A stencil, and the framebuffer that draws with it through rp_stencil:
    // made the first time a pass drawn into it asks (DrawPass::stencil,
    // stencil-then-cover fills), and kept with it.
    Tex           stencil;
    VkFramebuffer fb_stencil = VK_NULL_HANDLE;
    bool        mips = false;            // layer.mipmap's copy, with a mip chain
    bool        busy = false;
    bool        held = false;
    int         idle = 0;
};

// What is kept of a layer between frames, matched by what drew it
// (dil_draw.h's match_layers(), P11).
using CachedLayer = CachedLayerSlot;

struct Pipe
{
    VkShaderModule frag     = VK_NULL_HANDLE;
    VkPipeline     blend_on = VK_NULL_HANDLE;
    VkPipeline     blend_off = VK_NULL_HANDLE;
    VkPipeline     modes[(int)BlendMode::Count] = {};   // fixed-function blend modes, when first asked
    bool           tried   = false;
    bool           custom_ifc = false;   // a ShaderEffect's uniform block, not the built-ins'
};

struct CustomShader
{
    std::string           glsl;
    std::vector<uint32_t> words;
    Pipe                  pipe;
};

struct Screen   // what the pass at depth 0 draws into
{
    VkFramebuffer fb = VK_NULL_HANDLE;
    VkRenderPass  rp = VK_NULL_HANDLE;
    // For a blend mode that reads the backdrop: the image, the
    // layout `rp` leaves it in, and the twin of `rp` that loads rather than clears.
    VkImage       img     = VK_NULL_HANDLE;
    VkImageLayout final   = VK_IMAGE_LAYOUT_UNDEFINED;
    VkRenderPass  rp_load = VK_NULL_HANDLE;
    int           w = 0, h = 0;
    float         clear[4] = { 0, 0, 0, 0 };
    // P14: the target kept last frame's pixels; only `damage` is cleared and drawn.
    bool          partial = false;
    VkRect2D      damage{};
};

struct Ctx
{
    void*     lib = nullptr;
    Table     t;
    VkInstance       inst = VK_NULL_HANDLE;
    VkPhysicalDevice pd   = VK_NULL_HANDLE;
    VkDevice         dev  = VK_NULL_HANDLE;
    VkQueue          q    = VK_NULL_HANDLE;
    uint32_t         qfam = 0;
    VkPhysicalDeviceMemoryProperties mem{};
    VkPhysicalDeviceProperties       props{};
    bool             have_surface_ext = false;
    bool             lavapipe = false;

    // Where it presents, if anywhere.
    NativeWindow   win;
    VkSurfaceKHR   surface = VK_NULL_HANDLE;
    VkSwapchainKHR swap = VK_NULL_HANDLE;
    VkExtent2D     swap_extent{};
    std::vector<VkImage>       swap_imgs;
    std::vector<VkImageView>   swap_views;
    std::vector<VkFramebuffer> swap_fbs;
    std::vector<VkSemaphore>   swap_done;
    bool           swap_dirty = false;     // suboptimal / out of date: remake before the next acquire
    bool           swap_can_dst = false;   // the swapchain's images take a copy (TRANSFER_DST)

    // P14: a swapchain image keeps nothing we may rely on, so partial redraw draws into
    // this target, which does, and copies it whole to the image presented.
    bool           retain_on    = false;
    bool           retain_valid = false;   // holds the frame drawn last
    Tex            retain;
    VkFramebuffer  retain_fb    = VK_NULL_HANDLE;
    bool           incremental  = false;   // VK_KHR_incremental_present
    bool           present_partial = false;
    VkRectLayerKHR present_rect{};
    uint32_t       swap_index = 0;
    VkFormat       color = VK_FORMAT_R8G8B8A8_UNORM;
    VkPresentModeKHR present_mode = VK_PRESENT_MODE_FIFO_KHR;   // always there

    VkRenderPass rp_layer = VK_NULL_HANDLE, rp_present = VK_NULL_HANDLE, rp_xfer = VK_NULL_HANDLE;
    // The same three, loading what is there (re-opened after a backdrop copy).
    VkRenderPass rp_layer_load = VK_NULL_HANDLE, rp_present_load = VK_NULL_HANDLE, rp_xfer_load = VK_NULL_HANDLE;
    // A layer with a stencil (stencil-then-cover fills), its format, and the
    // main program's pipelines for it by StencilMode: made when first asked.
    VkRenderPass rp_stencil   = VK_NULL_HANDLE;
    VkFormat     stencil_fmt  = VK_FORMAT_UNDEFINED;
    bool         stencil_tried = false;
    VkPipeline   stencil_pipes[6] = {};
    Tex           backdrop;                                   // the copy a blend mode reads, grown
    VkImageLayout backdrop_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    std::vector<std::pair<VkDescriptorSet, VkDescriptorPool>> frame_sets;   // this frame's, let go after its fence
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    VkPipelineLayout      pl  = VK_NULL_HANDLE;
    VkSampler             sampler = VK_NULL_HANDLE;
    VkSampler             sampler_s[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };   // Nearest, Mipmap
    VkShaderModule        vert = VK_NULL_HANDLE;
    std::vector<VkDescriptorPool> pools;
    uint32_t                      pool_used = 0;
    // Sets of destroyed textures, rewritten for new ones: allocation only ever
    // looks at pools.back(), so without this a churn of textures grows pools
    // for capacity that sits freed in the older ones.
    std::vector<std::pair<VkDescriptorSet, VkDescriptorPool>> free_sets;

    VkCommandPool   cpool = VK_NULL_HANDLE;
    VkCommandBuffer cmd   = VK_NULL_HANDLE;
    VkFence         fence = VK_NULL_HANDLE;
    VkSemaphore     acquire = VK_NULL_HANDLE;
    bool            fence_pending = false;    // submitted and not yet waited for
    bool            frame_open = false;       // cmd is recording a windowed frame
    bool            submitted = false;        // frame_read_rgb() already submitted it: frame_end() only presents
    float           clear[4] = { 0, 0, 0, 0 };

    Buf vbuf, ibuf, fxbuf, ubo;
    uint32_t ubo_cursor = 0, fx_cursor = 0;
    // This frame's half of `ubo` and of `fxbuf`: [start, end) in blocks / quads.
    uint32_t ubo_end = kUboBlocks, fx_end = kFxQuads;

    // The other frame in flight (P9): what it records into and lets go of,
    // swapped with the fields above at the top of every recording, so a frame
    // waits for the one before last rather than the last.
    struct Spare
    {
        VkCommandBuffer cmd     = VK_NULL_HANDLE;
        VkFence         fence   = VK_NULL_HANDLE;
        VkSemaphore     acquire = VK_NULL_HANDLE;
        bool            fence_pending = false;
        Buf             vbuf, ibuf;
        std::vector<std::pair<VkDescriptorSet, VkDescriptorPool>> frame_sets;
        std::vector<Buf>                                         upload_bufs;
        std::vector<std::pair<Tex, VkFramebuffer>>               dead;
    };
    Spare    spare;
    uint32_t slot = 0;   // which half of ubo / fxbuf this frame writes

    std::vector<Tex>    texs;               // id - 1
    std::vector<uint32_t> free_ids;
    std::vector<std::pair<Tex, VkFramebuffer>> dead;   // let go once the frame in flight is done

    // Pixels on their way to textures: queued by upload(), recorded at the
    // head of the next frame's command buffer (record_pending_uploads), so a
    // burst of glyphs costs the frame nothing extra -- the old
    // submit-and-wait-twice path remains only for an upload asked for while
    // the frame is already recording. The stages a frame carried are freed
    // once its fence has signalled, like `dead`.
    struct PendingUpload
    {
        Buf               stage;
        VkImage           img = VK_NULL_HANDLE;
        VkBufferImageCopy region{};
        bool              fresh = false;
    };
    std::vector<PendingUpload> uploads;
    std::vector<Buf>           upload_bufs;

    Tex                 white;

    Pipe                pipes[7];           // by EffectKind (1..6) and the main program at 0
    Pipe                variants[(int)Variant::Count];   // the shader variants, made when first asked
    // ShaderEffects with a vertex stage: the stage's module and the pipeline it makes with the fragment's.
    struct VsPipe
    {
        std::string    key;
        VkShaderModule vs   = VK_NULL_HANDLE;
        VkPipeline     pipe = VK_NULL_HANDLE;
    };
    std::vector<VsPipe> vs_pipes;
    Pipe                passthrough;
    std::vector<CustomShader> customs;

    std::vector<Target>      targets;
    std::vector<CachedLayer> cache;

    int  gen = 1;
    bool ready = false;
    bool loss_requested = false;
    void (*before_present)() = nullptr;
};

Ctx& V()
{
    static Ctx c;
    return c;
}

FrameStats g_stats;

#define VKT(fn) (V().t.fn)

bool ok(VkResult r, const char* what)
{
    if (r == VK_SUCCESS)
        return true;
    char buf[64];
    snprintf(buf, sizeof buf, "VkResult %d", (int)r);
    complain(what, buf);
    return false;
}

//-----------------------------------------------------------------------------
// Memory, buffers, images
//-----------------------------------------------------------------------------

uint32_t find_memory(uint32_t type_bits, VkMemoryPropertyFlags want)
{
    const Ctx& c = V();
    for (uint32_t i = 0; i < c.mem.memoryTypeCount; ++i)
        if ((type_bits & (1u << i)) && (c.mem.memoryTypes[i].propertyFlags & want) == want)
            return i;
    return UINT32_MAX;
}

bool make_buffer(Buf& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host)
{
    Ctx& c = V();
    VkBufferCreateInfo bi{};
    bi.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size        = size;
    bi.usage       = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (!ok(VKT(vkCreateBuffer)(c.dev, &bi, nullptr, &b.b), "vkCreateBuffer"))
        return false;
    VkMemoryRequirements mr;
    VKT(vkGetBufferMemoryRequirements)(c.dev, b.b, &mr);
    VkMemoryAllocateInfo ai{};
    ai.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize  = mr.size;
    ai.memoryTypeIndex = find_memory(mr.memoryTypeBits, host ? (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)
                                                           : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX || !ok(VKT(vkAllocateMemory)(c.dev, &ai, nullptr, &b.m), "vkAllocateMemory"))
        return false;
    VKT(vkBindBufferMemory)(c.dev, b.b, b.m, 0);
    if (host && !ok(VKT(vkMapMemory)(c.dev, b.m, 0, VK_WHOLE_SIZE, 0, &b.map), "vkMapMemory"))
        return false;
    b.size = size;
    return true;
}

void free_buffer(Buf& b)
{
    Ctx& c = V();
    if (b.map)
        VKT(vkUnmapMemory)(c.dev, b.m);
    if (b.b) VKT(vkDestroyBuffer)(c.dev, b.b, nullptr);
    if (b.m) VKT(vkFreeMemory)(c.dev, b.m, nullptr);
    b = Buf{};
}

// How many levels a full mip chain of w x h has.
uint32_t mip_levels(int w, int h)
{
    uint32_t n = 1;
    int      m = w > h ? w : h;
    while (m > 1)
    {
        m >>= 1;
        ++n;
    }
    return n;
}

bool make_image(Tex& t, int w, int h, VkFormat fmt, VkImageUsageFlags usage, bool r8_swizzle,
                uint32_t levels = 1, VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT)
{
    Ctx& c = V();
    VkImageCreateInfo ii{};
    ii.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType     = VK_IMAGE_TYPE_2D;
    ii.format        = fmt;
    ii.extent        = { (uint32_t)w, (uint32_t)h, 1 };
    ii.mipLevels     = levels;
    ii.arrayLayers   = 1;
    ii.samples       = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling        = VK_IMAGE_TILING_OPTIMAL;
    ii.usage         = usage;
    ii.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!ok(VKT(vkCreateImage)(c.dev, &ii, nullptr, &t.img), "vkCreateImage"))
        return false;
    VkMemoryRequirements mr;
    VKT(vkGetImageMemoryRequirements)(c.dev, t.img, &mr);
    VkMemoryAllocateInfo ai{};
    ai.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize  = mr.size;
    ai.memoryTypeIndex = find_memory(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX)
        ai.memoryTypeIndex = find_memory(mr.memoryTypeBits, 0);
    if (!ok(VKT(vkAllocateMemory)(c.dev, &ai, nullptr, &t.mem), "vkAllocateMemory"))
        return false;
    VKT(vkBindImageMemory)(c.dev, t.img, t.mem, 0);
    VkImageViewCreateInfo vi{};
    vi.sType            = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image            = t.img;
    vi.viewType         = VK_IMAGE_VIEW_TYPE_2D;
    vi.format           = fmt;
    vi.subresourceRange = { aspect, 0, levels, 0, 1 };
    t.levels            = levels;
    if (r8_swizzle)
    {
        // One channel, read as white with that channel as the alpha -- premultiplied, (r, r, r, r) -- so a glyph and a
        // filled rectangle share a draw call (the GL backend's texture swizzle).
        vi.components = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R };
    }
    if (!ok(VKT(vkCreateImageView)(c.dev, &vi, nullptr, &t.view), "vkCreateImageView"))
        return false;
    t.w = w;
    t.h = h;
    return true;
}

//-----------------------------------------------------------------------------
// Commands
//-----------------------------------------------------------------------------

void barrier(VkCommandBuffer cmd, VkImage img, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags src,
             VkPipelineStageFlags dst, VkAccessFlags sa, VkAccessFlags da)
{
    VkImageMemoryBarrier b{};
    b.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask       = sa;
    b.dstAccessMask       = da;
    b.oldLayout           = from;
    b.newLayout           = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image               = img;
    b.subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VKT(vkCmdPipelineBarrier)(cmd, src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
}

// The same, over `count` levels from `base` (mip chains).
void barrier_levels(VkCommandBuffer cmd, VkImage img, uint32_t base, uint32_t count, VkImageLayout from,
                    VkImageLayout to, VkPipelineStageFlags src, VkPipelineStageFlags dst, VkAccessFlags sa,
                    VkAccessFlags da)
{
    VkImageMemoryBarrier b{};
    b.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask       = sa;
    b.dstAccessMask       = da;
    b.oldLayout           = from;
    b.newLayout           = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image               = img;
    b.subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, base, count, 0, 1 };
    VKT(vkCmdPipelineBarrier)(cmd, src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
}

// Copies level 0 of `from` (in shader-read, w x h) into level 0 of `to` -- a
// fresh image of `levels` levels -- and makes the rest by halving, each level
// blitted from the one before; `from` ends as it began and `to` all in
// shader-read.
void record_mip_copy(VkCommandBuffer cmd, VkImage from, VkImage to, int w, int h, uint32_t levels)
{
    const VkPipelineStageFlags xfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
    const VkPipelineStageFlags frag = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    barrier_levels(cmd, from, 0, 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   frag | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, xfer,
                   VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    barrier_levels(cmd, to, 0, levels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, xfer, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkImageCopy cp{};
    cp.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    cp.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    cp.extent         = { (uint32_t)w, (uint32_t)h, 1 };
    VKT(vkCmdCopyImage)(cmd, from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
    barrier_levels(cmd, from, 0, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   xfer, frag, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT);

    int mw = w, mh = h;
    for (uint32_t i = 1; i < levels; ++i)
    {
        barrier_levels(cmd, to, i - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       xfer, xfer, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        const int nw = mw > 1 ? mw / 2 : 1, nh = mh > 1 ? mh / 2 : 1;
        VkImageBlit bl{};
        bl.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, i - 1, 0, 1 };
        bl.srcOffsets[1]  = { mw, mh, 1 };
        bl.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1 };
        bl.dstOffsets[1]  = { nw, nh, 1 };
        VKT(vkCmdBlitImage)(cmd, to, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                            &bl, VK_FILTER_LINEAR);
        barrier_levels(cmd, to, i - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       xfer, frag, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT);
        mw = nw;
        mh = nh;
    }
    barrier_levels(cmd, to, levels - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   xfer, frag, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
}

// A command buffer of its own for uploads, run to completion at once.
struct OneShot
{
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    bool            ok_ = false;
};

OneShot one_shot_begin()
{
    Ctx& c = V();
    OneShot o;
    // The frame's own work may still be running on the queue: this one starts after it.
    VKT(vkQueueWaitIdle)(c.q);
    VkCommandBufferAllocateInfo ai{};
    ai.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool        = c.cpool;
    ai.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    if (!ok(VKT(vkAllocateCommandBuffers)(c.dev, &ai, &o.cmd), "vkAllocateCommandBuffers"))
        return o;
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    o.ok_    = ok(VKT(vkBeginCommandBuffer)(o.cmd, &bi), "vkBeginCommandBuffer");
    return o;
}

bool one_shot_end(OneShot& o)
{
    Ctx& c = V();
    if (!o.cmd)
        return false;
    bool good = o.ok_ && ok(VKT(vkEndCommandBuffer)(o.cmd), "vkEndCommandBuffer");
    if (good)
    {
        VkSubmitInfo si{};
        si.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers    = &o.cmd;
        good = ok(VKT(vkQueueSubmit)(c.q, 1, &si, VK_NULL_HANDLE), "vkQueueSubmit") &&
               ok(VKT(vkQueueWaitIdle)(c.q), "vkQueueWaitIdle");
    }
    VKT(vkFreeCommandBuffers)(c.dev, c.cpool, 1, &o.cmd);
    o.cmd = VK_NULL_HANDLE;
    return good;
}

//-----------------------------------------------------------------------------
// Descriptors
//-----------------------------------------------------------------------------

bool alloc_set(VkDescriptorSet& set, VkDescriptorPool& from)
{
    Ctx& c = V();
    if (!c.free_sets.empty())
    {
        // A destroyed texture's set, safe to rewrite: its texture went through
        // `dead`, which is cleared only after the frame that could still have
        // been sampling it has signalled its fence.
        set  = c.free_sets.back().first;
        from = c.free_sets.back().second;
        c.free_sets.pop_back();
        return true;
    }
    for (int pass = 0; pass < 2; ++pass)
    {
        if (c.pools.empty() || c.pool_used >= 1024 || pass == 1)
        {
            VkDescriptorPoolSize sizes[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4096 },
                                              { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 2048 } };
            VkDescriptorPoolCreateInfo pi{};
            pi.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
            pi.flags         = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
            pi.maxSets       = 1024;
            pi.poolSizeCount = 2;
            pi.pPoolSizes    = sizes;
            VkDescriptorPool p;
            if (!ok(VKT(vkCreateDescriptorPool)(c.dev, &pi, nullptr, &p), "vkCreateDescriptorPool"))
                return false;
            c.pools.push_back(p);
            c.pool_used = 0;
        }
        VkDescriptorSetAllocateInfo ai{};
        ai.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        ai.descriptorPool     = c.pools.back();
        ai.descriptorSetCount = 1;
        ai.pSetLayouts        = &c.dsl;
        if (VKT(vkAllocateDescriptorSets)(c.dev, &ai, &set) == VK_SUCCESS)
        {
            ++c.pool_used;
            from = c.pools.back();
            return true;
        }
        c.pool_used = 1024;   // full: the next pass makes another pool
    }
    return false;
}

// Writes a set: the image `view` with `smp`, and the frame's uniform buffer, whose offsets are dynamic.
void fill_set(VkDescriptorSet set, VkImageView view, VkSampler smp);

// The set for a texture: its image and the frame's uniform buffer, whose offsets are dynamic.
bool write_set(Tex& t)
{
    Ctx& c = V();
    if (!alloc_set(t.set, t.pool))
        return false;
    fill_set(t.set, t.view, c.sampler);
    return true;
}

void fill_set(VkDescriptorSet set, VkImageView view, VkSampler smp)
{
    Ctx& c = V();
    Tex t;
    t.set  = set;
    t.view = view;
    VkDescriptorImageInfo ii{ smp, t.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorBufferInfo frag{ c.ubo.b, 0, kUboAlign };
    // The vertex block: uProj, or a ShaderEffect vertex stage's 144 bytes.
    VkDescriptorBufferInfo vert{ c.ubo.b, 0, kUboAlign };
    VkWriteDescriptorSet w[3]{};
    w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstSet = t.set; w[0].dstBinding = 0; w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo = &ii;
    w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[1].dstSet = t.set; w[1].dstBinding = 1; w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC; w[1].pBufferInfo = &frag;
    w[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[2].dstSet = t.set; w[2].dstBinding = 2; w[2].descriptorCount = 1;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC; w[2].pBufferInfo = &vert;
    VKT(vkUpdateDescriptorSets)(c.dev, 3, w, 0, nullptr);
}

// The sampler for Sampler::Nearest (0) or Sampler::Mipmap (1), made the first time one is asked for.
VkSampler sampler_of(int which)
{
    Ctx& c = V();
    if (!c.sampler_s[which])
    {
        VkSamplerCreateInfo si{};
        si.sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        si.magFilter    = which == 0 ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        si.minFilter    = which == 0 ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        si.mipmapMode   = which == 0 ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.maxLod       = which == 0 ? 0.25f : 1000.0f;
        if (!ok(VKT(vkCreateSampler)(c.dev, &si, nullptr, &c.sampler_s[which]), "vkCreateSampler"))
            return c.sampler;
    }
    return c.sampler_s[which];
}

// The set a command binds for `t` with `s`: its own, or one for the other sampler, made when first asked.
VkDescriptorSet set_for(Tex& t, Sampler s)
{
    if (s == Sampler::Linear)
        return t.set;
    const int k = s == Sampler::Nearest ? 0 : 1;
    if (!t.set_s[k])
    {
        if (!alloc_set(t.set_s[k], t.pool_s[k]))
            return t.set;
        fill_set(t.set_s[k], t.view, sampler_of(k));
    }
    return t.set_s[k];
}

//-----------------------------------------------------------------------------
// Pipelines
//-----------------------------------------------------------------------------

VkShaderModule make_module(const uint32_t* words, size_t bytes)
{
    Ctx& c = V();
    VkShaderModuleCreateInfo si{};
    si.sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    si.codeSize = bytes;
    si.pCode    = words;
    VkShaderModule m = VK_NULL_HANDLE;
    if (!ok(VKT(vkCreateShaderModule)(c.dev, &si, nullptr, &m), "vkCreateShaderModule"))
        return VK_NULL_HANDLE;
    return m;
}

VkPipeline make_pipeline(VkShaderModule frag, bool blend, BlendMode mode = BlendMode::Normal,
                         VkShaderModule vert = VK_NULL_HANDLE, int stencil = -1)
{
    Ctx& c = V();
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = vert ? vert : c.vert;
    st[0].pName = "main";
    st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = frag;
    st[1].pName = "main";

    VkVertexInputBindingDescription bind{ 0, (uint32_t)sizeof(DrawVert), VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription attr[3] = {
        { 0, 0, VK_FORMAT_R32G32_SFLOAT, (uint32_t)offsetof(DrawVert, pos) },
        { 1, 0, VK_FORMAT_R32G32_SFLOAT, (uint32_t)offsetof(DrawVert, uv) },
        { 2, 0, VK_FORMAT_R8G8B8A8_UNORM, (uint32_t)offsetof(DrawVert, col) },
    };
    VkPipelineVertexInputStateCreateInfo vin{};
    vin.sType                           = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vin.vertexBindingDescriptionCount   = 1;
    vin.pVertexBindingDescriptions      = &bind;
    vin.vertexAttributeDescriptionCount = 3;
    vin.pVertexAttributeDescriptions    = attr;
    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType    = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{};
    vp.sType         = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount  = 1;
    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType       = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode    = VK_CULL_MODE_NONE;
    rs.frontFace   = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth   = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType                = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    // Premultiplied: ONE, ONE_MINUS_SRC_ALPHA (see the fragment shader's note in dil_gl.cpp).
    VkPipelineColorBlendAttachmentState ba{};
    ba.blendEnable         = blend ? VK_TRUE : VK_FALSE;
    ba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    ba.colorBlendOp        = VK_BLEND_OP_ADD;
    ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    ba.alphaBlendOp        = VK_BLEND_OP_ADD;
    ba.colorWriteMask      = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    // layer.blendMode's fixed-function modes, as dil_gl.cpp's set_blend().
    switch (mode)
    {
    case BlendMode::Add:
        ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        break;
    case BlendMode::Multiply:
        ba.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
        break;
    case BlendMode::Screen:
        ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        break;
    case BlendMode::Lighten:
        ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        ba.colorBlendOp        = VK_BLEND_OP_MAX;
        break;
    default:
    {
        // The Porter-Duff modes: the same factors for alpha.
        BlendFactor s, d;
        if (porter_duff(mode, s, d))
        {
            auto f = [](BlendFactor k) {
                switch (k)
                {
                case BlendFactor::Zero:             return VK_BLEND_FACTOR_ZERO;
                case BlendFactor::One:              return VK_BLEND_FACTOR_ONE;
                case BlendFactor::SrcAlpha:         return VK_BLEND_FACTOR_SRC_ALPHA;
                case BlendFactor::OneMinusSrcAlpha: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                case BlendFactor::DstAlpha:         return VK_BLEND_FACTOR_DST_ALPHA;
                default:                            return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
                }
            };
            ba.srcColorBlendFactor = ba.srcAlphaBlendFactor = f(s);
            ba.dstColorBlendFactor = ba.dstAlphaBlendFactor = f(d);
        }
        break;
    }
    }
    // A layer with a stencil (stencil-then-cover fills): rp_stencil, and what
    // StencilMode `stencil` does with it -- see dil_gl.cpp's set_stencil().
    // The counting writes no colour.
    VkPipelineDepthStencilStateCreateInfo dss{};
    dss.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    if (stencil >= 0)
    {
        const StencilMode m = (StencilMode)stencil;
        VkStencilOpState  s{ VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS,
                             0xFF, 0xFF, 0 };
        dss.stencilTestEnable = m != StencilMode::None ? VK_TRUE : VK_FALSE;
        dss.front = dss.back = s;
        switch (m)
        {
        case StencilMode::FillNonZero:
            // A layer's rows run the other way, which turns every triangle
            // over and leaves the count's being 0 or not as it was.
            dss.front.passOp = VK_STENCIL_OP_INCREMENT_AND_WRAP;
            dss.back.passOp  = VK_STENCIL_OP_DECREMENT_AND_WRAP;
            ba.colorWriteMask = 0;
            break;
        case StencilMode::FillEvenOdd:
            dss.front.passOp = dss.back.passOp = VK_STENCIL_OP_INVERT;
            dss.front.writeMask = dss.back.writeMask = 0x01;
            ba.colorWriteMask = 0;
            break;
        case StencilMode::Fringe:
            dss.front.compareOp = dss.back.compareOp = VK_COMPARE_OP_EQUAL;
            dss.front.writeMask = dss.back.writeMask = 0x00;
            break;
        case StencilMode::CoverNonZero:
        case StencilMode::CoverEvenOdd:
            dss.front.compareOp = dss.back.compareOp = VK_COMPARE_OP_NOT_EQUAL;
            dss.front.compareMask = dss.back.compareMask = m == StencilMode::CoverNonZero ? 0xFF : 0x01;
            dss.front.passOp = dss.back.passOp = VK_STENCIL_OP_ZERO;
            dss.front.failOp = dss.back.failOp = VK_STENCIL_OP_ZERO;
            break;
        default:
            break;
        }
    }
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType           = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments    = &ba;
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo ds{};
    ds.sType             = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    ds.dynamicStateCount = 2;
    ds.pDynamicStates    = dyn;
    VkGraphicsPipelineCreateInfo pi{};
    pi.sType               = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pi.stageCount          = 2;
    pi.pStages             = st;
    pi.pVertexInputState   = &vin;
    pi.pInputAssemblyState = &ia;
    pi.pViewportState      = &vp;
    pi.pRasterizationState = &rs;
    pi.pMultisampleState   = &ms;
    pi.pColorBlendState    = &cb;
    pi.pDynamicState       = &ds;
    pi.layout              = c.pl;
    pi.renderPass          = c.rp_layer;   // compatible with the other two: same format, same sample count
    if (stencil >= 0)
    {
        pi.pDepthStencilState = &dss;
        pi.renderPass         = c.rp_stencil;
    }
    pi.subpass             = 0;
    VkPipeline p = VK_NULL_HANDLE;
    if (!ok(VKT(vkCreateGraphicsPipelines)(c.dev, VK_NULL_HANDLE, 1, &pi, nullptr, &p), "vkCreateGraphicsPipelines"))
        return VK_NULL_HANDLE;
    return p;
}

bool build_pipe(Pipe& p, const uint32_t* words, size_t bytes, bool blend_too)
{
    p.tried = true;
    p.frag  = make_module(words, bytes);
    if (!p.frag)
        return false;
    p.blend_off = make_pipeline(p.frag, false);
    if (blend_too)
        p.blend_on = make_pipeline(p.frag, true);
    return p.blend_off && (!blend_too || p.blend_on);
}

void free_pipe(Pipe& p)
{
    Ctx& c = V();
    for (VkPipeline& m : p.modes)
        if (m) VKT(vkDestroyPipeline)(c.dev, m, nullptr);
    if (p.blend_on)  VKT(vkDestroyPipeline)(c.dev, p.blend_on, nullptr);
    if (p.blend_off) VKT(vkDestroyPipeline)(c.dev, p.blend_off, nullptr);
    if (p.frag)      VKT(vkDestroyShaderModule)(c.dev, p.frag, nullptr);
    p = Pipe{};
}

// The blending pipeline of `p` for a fixed-function blend mode; its own blend_on for Normal.
VkPipeline pipe_for(Pipe& p, BlendMode m)
{
    if (m == BlendMode::Normal || blend_needs_shader(m) || !p.frag)
        return p.blend_on;
    if (!p.modes[(int)m])
        p.modes[(int)m] = make_pipeline(p.frag, true, m);
    return p.modes[(int)m] ? p.modes[(int)m] : p.blend_on;
}

// The program for an effect kind, made the first time it is asked for (a screen with no effect pays for none).
// Index 0 is the main program.
Pipe* effect_pipe(EffectKind k)
{
    Ctx& c = V();
    const int i = (int)k;
    if (i < 0 || i >= 7)
        return nullptr;
    Pipe& p = c.pipes[i];
    if (p.tried)
        return p.blend_off ? &p : nullptr;
    switch (k)
    {
    case EffectKind::None:       build_pipe(p, sp::kMainFrag, sizeof sp::kMainFrag, true); break;
    case EffectKind::Blur:       build_pipe(p, sp::kBlurFrag, sizeof sp::kBlurFrag, false); break;
    case EffectKind::Shadow:     build_pipe(p, sp::kShadowFrag, sizeof sp::kShadowFrag, false); break;
    default: return nullptr;
    }
    return p.blend_off ? &p : nullptr;
}

// A shader variant's pipeline, from the SPIR-V its feature registered; null when nothing did (the command
// is drawn with the main shader) or it would not build.
Pipe* variant_pipe(Variant v)
{
    Ctx& c = V();
    const int i = (int)v;
    if (i <= 0 || i >= (int)Variant::Count)
        return nullptr;
    Pipe& p = c.variants[i];
    if (p.tried)
        return p.blend_on ? &p : nullptr;
    const VariantShader* s = variant_shader(v);
    if (!s || !s->spirv)
        return nullptr;
    build_pipe(p, s->spirv, s->spirv_size, true);
    return p.blend_on ? &p : nullptr;
}

// A ShaderEffect's pipeline: its own SPIR-V when dilc embedded it, else the passthrough (the layer drawn as it is).
Pipe* custom_pipe(const char* glsl)
{
    Ctx& c = V();
    const std::string key = glsl ? glsl : "";
    for (CustomShader& s : c.customs)
        if (s.glsl == key)
        {
            if (!s.pipe.tried)
            {
                build_pipe(s.pipe, s.words.data(), s.words.size() * 4, false);
                s.pipe.custom_ifc = true;
            }
            return s.pipe.blend_off ? &s.pipe : nullptr;
        }
    Pipe& p = c.passthrough;
    if (!p.tried)
    {
        build_pipe(p, sp::kEffectPassthroughFrag, sizeof sp::kEffectPassthroughFrag, false);
        p.custom_ifc = true;
        complain("ShaderEffect", "no SPIR-V for this shader (build the app with dilc --spirv-embed): drawing the layer unchanged");
    }
    return p.blend_off ? &p : nullptr;
}

//-----------------------------------------------------------------------------
// Textures
//-----------------------------------------------------------------------------

Tex* tex_of(TextureId id)
{
    Ctx& c = V();
    if (id == 0 || id > c.texs.size() || !c.texs[id - 1].used)
        return nullptr;
    return &c.texs[id - 1];
}

void destroy_tex(Tex& t, VkFramebuffer fb)
{
    Ctx& c = V();
    if (fb)       VKT(vkDestroyFramebuffer)(c.dev, fb, nullptr);
    if (t.set)    c.free_sets.push_back({ t.set, t.pool });   // rewritten for the next texture
    for (int k = 0; k < 2; ++k)
        if (t.set_s[k]) c.free_sets.push_back({ t.set_s[k], t.pool_s[k] });
    if (t.view)   VKT(vkDestroyImageView)(c.dev, t.view, nullptr);
    if (t.img)    VKT(vkDestroyImage)(c.dev, t.img, nullptr);
    if (t.mem)    VKT(vkFreeMemory)(c.dev, t.mem, nullptr);
    t = Tex{};
}

// One queued upload into `cmd`: the layout goes undefined (or shader-read) ->
// transfer-dst -> shader-read. Previous reads are ordered before by the
// fragment-shader source stage; on the one queue that is enough.
void record_upload(VkCommandBuffer cmd, const Ctx::PendingUpload& u)
{
    barrier(cmd, u.img, u.fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
    VKT(vkCmdCopyBufferToImage)(cmd, u.stage.b, u.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &u.region);
    barrier(cmd, u.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT);
}

// Every queued upload, run to completion now: for pixels asked for while the
// frame's command buffer is taken (rare), and for a texture that must exist
// before the next frame does.
bool flush_uploads_now()
{
    Ctx& c = V();
    if (c.uploads.empty())
        return true;
    OneShot o    = one_shot_begin();
    bool     good = o.ok_;
    if (good)
    {
        for (const Ctx::PendingUpload& u : c.uploads)
            record_upload(o.cmd, u);
        good = one_shot_end(o);
    }
    for (Ctx::PendingUpload& u : c.uploads)
        free_buffer(u.stage);
    c.uploads.clear();
    return good;
}

// Staged pixels into an image, queued: they reach the GPU at the head of the
// next frame (or render_to_rgba), in order, with no wait on this side. Only an
// upload made while a frame is already recording runs the old synchronous way.
bool upload(Tex& t, int x, int y, int w, int h, VkFormat fmt_bytes_per_px_hint, const void* pixels, bool fresh)
{
    Ctx& c = V();
    const size_t bpp   = fmt_bytes_per_px_hint == VK_FORMAT_R8_UNORM ? 1 : 4;
    const size_t bytes = (size_t)w * (size_t)h * bpp;
    Ctx::PendingUpload u;
    if (!make_buffer(u.stage, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true))
    {
        free_buffer(u.stage);
        return false;
    }
    if (pixels)
        memcpy(u.stage.map, pixels, bytes);
    else
        memset(u.stage.map, 0, bytes);
    u.img                     = t.img;
    u.fresh                   = fresh;
    u.region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    u.region.imageOffset      = { x, y, 0 };
    u.region.imageExtent      = { (uint32_t)w, (uint32_t)h, 1 };
    c.uploads.push_back(std::move(u));
    if (c.frame_open)
        return flush_uploads_now();
    return true;
}

// Into the frame's command buffer, before anything draws -- called once the
// buffer is final (the acquire retry in frame_begin() resets it, and commands
// recorded before that would be lost).
void record_pending_uploads()
{
    Ctx& c = V();
    for (Ctx::PendingUpload& u : c.uploads)
    {
        record_upload(c.cmd, u);
        c.upload_bufs.push_back(u.stage);
        u.stage = Buf{};   // the frame owns it now; freed after its fence
    }
    c.uploads.clear();
}

//-----------------------------------------------------------------------------
// Targets (the layers' textures)
//-----------------------------------------------------------------------------

int take_target(int w, int h, bool mips = false)
{
    Ctx& c = V();
    if (w <= 0 || h <= 0)
        return -1;
    if (w > kMaxTarget) w = kMaxTarget;
    if (h > kMaxTarget) h = kMaxTarget;
    for (size_t i = 0; i < c.targets.size(); ++i)
        if (!c.targets[i].busy && !c.targets[i].held && c.targets[i].t.w == w && c.targets[i].t.h == h &&
            c.targets[i].mips == mips)
        {
            c.targets[i].busy = true;
            c.targets[i].idle = 0;
            return (int)i;
        }
    Target t;
    if (mips)
    {
        // layer.mipmap's copy: only copied and blitted into, never drawn into.
        t.mips = true;
        if (!make_image(t.t, w, h, c.color, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                                VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                        false, mip_levels(w, h)) ||
            !write_set(t.t))
        {
            destroy_tex(t.t, VK_NULL_HANDLE);
            return -1;
        }
        t.t.used = true;
        t.busy   = true;
        c.targets.push_back(t);
        return (int)c.targets.size() - 1;
    }
    if (!make_image(t.t, w, h, c.color,
                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                    false) ||
        !write_set(t.t))
    {
        destroy_tex(t.t, VK_NULL_HANDLE);
        return -1;
    }
    VkFramebufferCreateInfo fi{};
    fi.sType           = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fi.renderPass      = c.rp_layer;
    fi.attachmentCount = 1;
    fi.pAttachments    = &t.t.view;
    fi.width           = (uint32_t)w;
    fi.height          = (uint32_t)h;
    fi.layers          = 1;
    if (!ok(VKT(vkCreateFramebuffer)(c.dev, &fi, nullptr, &t.fb), "vkCreateFramebuffer"))
    {
        destroy_tex(t.t, VK_NULL_HANDLE);
        return -1;
    }
    t.t.used = true;
    t.busy   = true;
    c.targets.push_back(t);
    return (int)c.targets.size() - 1;
}

void free_targets()
{
    for (Target& t : V().targets)
        t.busy = false;
}

// rp_stencil: a layer's colour, as rp_layer has it, and a stencil cleared to
// 0 and not kept. Made, with its format, the first time a pass needs one;
// false where the device has no stencil format to draw with.
bool stencil_pass()
{
    Ctx& c = V();
    if (c.rp_stencil)
        return true;
    if (c.stencil_tried)
        return false;
    c.stencil_tried = true;
    for (VkFormat f : { VK_FORMAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT })
    {
        VkFormatProperties fp{};
        c.t.vkGetPhysicalDeviceFormatProperties(c.pd, f, &fp);
        if (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
        {
            c.stencil_fmt = f;
            break;
        }
    }
    if (c.stencil_fmt == VK_FORMAT_UNDEFINED)
    {
        complain("layer stencil", "no stencil format");
        return false;
    }
    VkAttachmentDescription a[2]{};
    a[0].format         = c.color;
    a[0].samples        = VK_SAMPLE_COUNT_1_BIT;
    a[0].loadOp         = VK_ATTACHMENT_LOAD_OP_CLEAR;
    a[0].storeOp        = VK_ATTACHMENT_STORE_OP_STORE;
    a[0].stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a[0].initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED;
    a[0].finalLayout    = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    a[1].format         = c.stencil_fmt;
    a[1].samples        = VK_SAMPLE_COUNT_1_BIT;
    a[1].loadOp         = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a[1].storeOp        = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a[1].stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_CLEAR;
    a[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a[1].initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED;
    a[1].finalLayout    = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    VkAttachmentReference colour{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference stencil{ 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sub{};
    sub.pipelineBindPoint       = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount    = 1;
    sub.pColorAttachments       = &colour;
    sub.pDepthStencilAttachment = &stencil;
    // rp_layer's, and the stencil's tests and writes ordered after whatever
    // used the image before.
    const VkPipelineStageFlags tests =
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    VkSubpassDependency dep[2]{};
    dep[0].srcSubpass    = VK_SUBPASS_EXTERNAL;
    dep[0].dstSubpass    = 0;
    dep[0].srcStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                           VK_PIPELINE_STAGE_TRANSFER_BIT | tests;
    dep[0].dstStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | tests;
    dep[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep[1].srcSubpass    = 0;
    dep[1].dstSubpass    = VK_SUBPASS_EXTERNAL;
    dep[1].srcStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep[1].dstStageMask  = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    dep[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
    VkRenderPassCreateInfo ri{};
    ri.sType           = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    ri.attachmentCount = 2;
    ri.pAttachments    = a;
    ri.subpassCount    = 1;
    ri.pSubpasses      = &sub;
    ri.dependencyCount = 2;
    ri.pDependencies   = dep;
    return ok(VKT(vkCreateRenderPass)(c.dev, &ri, nullptr, &c.rp_stencil), "stencil render pass");
}

// Target `t`'s stencil and the framebuffer that draws into both. False when
// they cannot be had; the pass's stencil commands are then not drawn.
bool attach_stencil(Target& t)
{
    Ctx& c = V();
    if (t.fb_stencil)
        return true;
    if (!stencil_pass())
        return false;
    const VkImageAspectFlags aspect = c.stencil_fmt == VK_FORMAT_S8_UINT
                                          ? (VkImageAspectFlags)VK_IMAGE_ASPECT_STENCIL_BIT
                                          : (VkImageAspectFlags)(VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT);
    if (!make_image(t.stencil, t.t.w, t.t.h, c.stencil_fmt, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, false, 1,
                    aspect))
    {
        destroy_tex(t.stencil, VK_NULL_HANDLE);
        return false;
    }
    t.stencil.used = true;
    const VkImageView views[2] = { t.t.view, t.stencil.view };
    VkFramebufferCreateInfo fi{};
    fi.sType           = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fi.renderPass      = c.rp_stencil;
    fi.attachmentCount = 2;
    fi.pAttachments    = views;
    fi.width           = (uint32_t)t.t.w;
    fi.height          = (uint32_t)t.t.h;
    fi.layers          = 1;
    if (!ok(VKT(vkCreateFramebuffer)(c.dev, &fi, nullptr, &t.fb_stencil), "stencil framebuffer"))
    {
        destroy_tex(t.stencil, VK_NULL_HANDLE);
        t.fb_stencil = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

// The main program's pipeline for StencilMode `m` in rp_stencil.
VkPipeline stencil_pipe(StencilMode m, VkShaderModule frag)
{
    Ctx& c = V();
    const int i = (int)m;
    if (i < 0 || i >= 6 || !c.rp_stencil || !frag)
        return VK_NULL_HANDLE;
    if (!c.stencil_pipes[i])
        c.stencil_pipes[i] = make_pipeline(frag, true, BlendMode::Normal, VK_NULL_HANDLE, i);
    return c.stencil_pipes[i];
}

void trim_targets()
{
    Ctx& c = V();
    std::vector<int> remap(c.targets.size(), -1);
    std::vector<Target> kept;
    kept.reserve(c.targets.size());
    for (size_t i = 0; i < c.targets.size(); ++i)
    {
        Target& t = c.targets[i];
        if (t.held || t.busy)
            t.idle = 0;
        else
            ++t.idle;
        if (t.idle <= 60)
        {
            remap[i] = (int)kept.size();
            kept.push_back(t);
            continue;
        }
        // Still maybe in the frame in flight: let go once it is done.
        c.dead.push_back({ t.t, t.fb });
        if (t.stencil.img || t.fb_stencil)
            c.dead.push_back({ t.stencil, t.fb_stencil });
    }
    c.targets.swap(kept);
    for (CachedLayer& cl : c.cache)
        cl.target = cl.target >= 0 ? remap[(size_t)cl.target] : -1;
}

//-----------------------------------------------------------------------------
// Setup and teardown
//-----------------------------------------------------------------------------

void free_retained()
{
    Ctx& c = V();
    if (c.retain_fb)
        VKT(vkDestroyFramebuffer)(c.dev, c.retain_fb, nullptr);
    c.retain_fb = VK_NULL_HANDLE;
    if (c.retain.img)
        destroy_tex(c.retain, VK_NULL_HANDLE);
    c.retain       = Tex{};
    c.retain_valid = false;
}

bool ensure_retained(int w, int h)
{
    Ctx& c = V();
    if (c.retain.img && c.retain.w == w && c.retain.h == h && c.retain_fb)
        return true;
    free_retained();
    if (!make_image(c.retain, w, h, c.color, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                    false))
    {
        free_retained();
        return false;
    }
    VkFramebufferCreateInfo fi{};
    fi.sType           = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fi.renderPass      = c.rp_xfer;
    fi.attachmentCount = 1;
    fi.pAttachments    = &c.retain.view;
    fi.width           = (uint32_t)w;
    fi.height          = (uint32_t)h;
    fi.layers          = 1;
    if (!ok(VKT(vkCreateFramebuffer)(c.dev, &fi, nullptr, &c.retain_fb), "retained framebuffer"))
    {
        c.retain_fb = VK_NULL_HANDLE;
        free_retained();
        return false;
    }
    return true;
}

void destroy_swapchain()
{
    Ctx& c = V();
    free_retained();
    for (VkFramebuffer f : c.swap_fbs) VKT(vkDestroyFramebuffer)(c.dev, f, nullptr);
    for (VkImageView v : c.swap_views) VKT(vkDestroyImageView)(c.dev, v, nullptr);
    for (VkSemaphore s : c.swap_done)  VKT(vkDestroySemaphore)(c.dev, s, nullptr);
    c.swap_fbs.clear();
    c.swap_views.clear();
    c.swap_done.clear();
    c.swap_imgs.clear();
    if (c.swap)
        VKT(vkDestroySwapchainKHR)(c.dev, c.swap, nullptr);
    c.swap = VK_NULL_HANDLE;
}

void teardown(bool device_ok)
{
    Ctx& c = V();
    if (c.dev && device_ok && c.t.vkDeviceWaitIdle)
        VKT(vkDeviceWaitIdle)(c.dev);
    if (c.dev)
    {
        for (auto& d : c.dead) destroy_tex(d.first, d.second);
        c.dead.clear();
        for (auto& d : c.spare.dead) destroy_tex(d.first, d.second);
        c.spare.dead.clear();
        for (Target& t : c.targets)
        {
            destroy_tex(t.t, t.fb);
            destroy_tex(t.stencil, t.fb_stencil);
        }
        for (VkPipeline& p : c.stencil_pipes)
            if (p) VKT(vkDestroyPipeline)(c.dev, p, nullptr);
        for (Tex& t : c.texs) if (t.used) destroy_tex(t, VK_NULL_HANDLE);
        destroy_tex(c.white, VK_NULL_HANDLE);
        for (Pipe& p : c.pipes) free_pipe(p);
        for (Pipe& p : c.variants) free_pipe(p);
        for (Ctx::VsPipe& p : c.vs_pipes)
        {
            if (p.pipe) VKT(vkDestroyPipeline)(c.dev, p.pipe, nullptr);
            if (p.vs)   VKT(vkDestroyShaderModule)(c.dev, p.vs, nullptr);
        }
        c.vs_pipes.clear();
        free_pipe(c.passthrough);
        for (CustomShader& s : c.customs) free_pipe(s.pipe);
        destroy_swapchain();
        free_buffer(c.vbuf); free_buffer(c.ibuf); free_buffer(c.fxbuf); free_buffer(c.ubo);
        for (Ctx::PendingUpload& u : c.uploads)
            free_buffer(u.stage);
        c.uploads.clear();
        for (Buf& b : c.upload_bufs)
            free_buffer(b);
        c.upload_bufs.clear();
        if (c.fence)   VKT(vkDestroyFence)(c.dev, c.fence, nullptr);
        if (c.acquire) VKT(vkDestroySemaphore)(c.dev, c.acquire, nullptr);
        free_buffer(c.spare.vbuf); free_buffer(c.spare.ibuf);
        for (Buf& b : c.spare.upload_bufs)
            free_buffer(b);
        c.spare.upload_bufs.clear();
        if (c.spare.fence)   VKT(vkDestroyFence)(c.dev, c.spare.fence, nullptr);
        if (c.spare.acquire) VKT(vkDestroySemaphore)(c.dev, c.spare.acquire, nullptr);
        if (c.cpool)   VKT(vkDestroyCommandPool)(c.dev, c.cpool, nullptr);
        for (VkDescriptorPool p : c.pools) VKT(vkDestroyDescriptorPool)(c.dev, p, nullptr);
        if (c.vert)    VKT(vkDestroyShaderModule)(c.dev, c.vert, nullptr);
        if (c.pl)      VKT(vkDestroyPipelineLayout)(c.dev, c.pl, nullptr);
        if (c.dsl)     VKT(vkDestroyDescriptorSetLayout)(c.dev, c.dsl, nullptr);
        if (c.sampler) VKT(vkDestroySampler)(c.dev, c.sampler, nullptr);
        for (VkSampler& s : c.sampler_s)
            if (s) VKT(vkDestroySampler)(c.dev, s, nullptr);
        if (c.rp_layer)   VKT(vkDestroyRenderPass)(c.dev, c.rp_layer, nullptr);
        if (c.rp_stencil) VKT(vkDestroyRenderPass)(c.dev, c.rp_stencil, nullptr);
        if (c.rp_present) VKT(vkDestroyRenderPass)(c.dev, c.rp_present, nullptr);
        if (c.rp_xfer)    VKT(vkDestroyRenderPass)(c.dev, c.rp_xfer, nullptr);
        if (c.rp_layer_load)   VKT(vkDestroyRenderPass)(c.dev, c.rp_layer_load, nullptr);
        if (c.rp_present_load) VKT(vkDestroyRenderPass)(c.dev, c.rp_present_load, nullptr);
        if (c.rp_xfer_load)    VKT(vkDestroyRenderPass)(c.dev, c.rp_xfer_load, nullptr);
        destroy_tex(c.backdrop, VK_NULL_HANDLE);
        VKT(vkDestroyDevice)(c.dev, nullptr);
    }
    if (c.inst)
    {
        if (c.surface && c.t.vkDestroySurfaceKHR)
            VKT(vkDestroySurfaceKHR)(c.inst, c.surface, nullptr);
        if (c.t.vkDestroyInstance)
            VKT(vkDestroyInstance)(c.inst, nullptr);
    }
    if (c.lib)
        dlclose(c.lib);
    const int          gen = c.gen;
    const NativeWindow win = c.win;
    void (*hook)()         = c.before_present;
    // The shaders registered by generated code survive a rebuild: they are registered once.
    std::vector<CustomShader> keep;
    for (CustomShader& s : c.customs)
    {
        CustomShader k;
        k.glsl  = s.glsl;
        k.words = s.words;
        keep.push_back(std::move(k));
    }
    c = Ctx{};
    c.gen            = gen;
    c.win            = win;
    c.before_present = hook;
    c.customs        = std::move(keep);
}

VkRenderPass make_rp(VkImageLayout final_layout, bool load = false)
{
    Ctx& c = V();
    VkAttachmentDescription a{};
    a.format         = c.color;
    a.samples        = VK_SAMPLE_COUNT_1_BIT;
    a.loadOp         = load ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
    a.storeOp        = VK_ATTACHMENT_STORE_OP_STORE;
    a.stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a.initialLayout  = load ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    a.finalLayout    = final_layout;
    VkAttachmentReference ref{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sub{};
    sub.pipelineBindPoint    = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments    = &ref;
    VkSubpassDependency dep[2]{};
    dep[0].srcSubpass    = VK_SUBPASS_EXTERNAL;
    dep[0].dstSubpass    = 0;
    dep[0].srcStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                           VK_PIPELINE_STAGE_TRANSFER_BIT;
    dep[0].dstStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep[1].srcSubpass    = 0;
    dep[1].dstSubpass    = VK_SUBPASS_EXTERNAL;
    dep[1].srcStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep[1].dstStageMask  = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    dep[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
    VkRenderPassCreateInfo ri{};
    ri.sType           = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    ri.attachmentCount = 1;
    ri.pAttachments    = &a;
    ri.subpassCount    = 1;
    ri.pSubpasses      = &sub;
    ri.dependencyCount = 2;
    ri.pDependencies   = dep;
    VkRenderPass rp = VK_NULL_HANDLE;
    ok(VKT(vkCreateRenderPass)(c.dev, &ri, nullptr, &rp), "vkCreateRenderPass");
    return rp;
}

template <class F> bool load(F& slot, PFN_vkVoidFunction (*get)(const char*), const char* name)
{
    slot = reinterpret_cast<F>(get(name));
    return slot != nullptr;
}

bool is_cpu(const VkPhysicalDeviceProperties& p)
{
    return p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
}

// DIL_VULKAN_DEVICE: a substring of the device's name, or "cpu" / "llvmpipe" / "lavapipe" for the software one.
bool wanted(const VkPhysicalDeviceProperties& p, const char* env)
{
    if (!env || !*env)
        return !is_cpu(p);   // lavapipe only when asked
    const std::string want = env;
    if (want == "cpu" || want == "lavapipe" || want == "llvmpipe")
        return is_cpu(p);
    return std::string(p.deviceName).find(want) != std::string::npos;
}

int rank(const VkPhysicalDeviceProperties& p)
{
    switch (p.deviceType)
    {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   return 4;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 3;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    return 2;
    default:                                     return 1;
    }
}

bool make_swapchain(int w, int h);

} // namespace

//-----------------------------------------------------------------------------
// The public surface of the backend
//-----------------------------------------------------------------------------

int  generation() { return V().gen; }
bool ready() { return V().ready; }
const FrameStats& last_stats() { return g_stats; }
void set_native_window(const NativeWindow& w) { V().win = w; }
void set_before_present_hook(void (*hook)()) { V().before_present = hook; }
void simulate_loss() { V().loss_requested = true; }

void register_shader(const char* glsl, const unsigned* words, unsigned bytes)
{
    Ctx& c = V();
    const std::string key = glsl ? glsl : "";
    for (const CustomShader& s : c.customs)
        if (s.glsl == key)
            return;
    CustomShader s;
    s.glsl = key;
    s.words.assign(words, words + bytes / 4);
    c.customs.push_back(std::move(s));
}

bool init()
{
    Ctx& c = V();
    if (c.ready)
        return true;

    c.lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!c.lib)
        return false;
    c.t.vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(c.lib, "vkGetInstanceProcAddr"));
    if (!c.t.vkGetInstanceProcAddr)
    {
        teardown(false);
        return false;
    }
    auto gi = [](const char* n) { return V().t.vkGetInstanceProcAddr(VK_NULL_HANDLE, n); };
    if (!load(c.t.vkCreateInstance, gi, "vkCreateInstance") ||
        !load(c.t.vkEnumerateInstanceExtensionProperties, gi, "vkEnumerateInstanceExtensionProperties"))
    {
        teardown(false);
        return false;
    }

    // The instance: the surface extensions for the window, when there is one and the loader has them.
    std::vector<const char*> exts;
    const bool windowed = c.win.kind != NativeWindow::Kind::None;
    if (windowed)
    {
        uint32_t n = 0;
        c.t.vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
        std::vector<VkExtensionProperties> have(n);
        c.t.vkEnumerateInstanceExtensionProperties(nullptr, &n, have.data());
        auto has = [&](const char* e) {
            for (const VkExtensionProperties& p : have)
                if (!strcmp(p.extensionName, e))
                    return true;
            return false;
        };
        const char* plat = c.win.kind == NativeWindow::Kind::Wayland ? "VK_KHR_wayland_surface" : "VK_KHR_xlib_surface";
        if (has("VK_KHR_surface") && has(plat))
        {
            exts.push_back("VK_KHR_surface");
            exts.push_back(plat);
            c.have_surface_ext = true;
        }
        else
            complain("instance", "no VK_KHR_surface + platform surface extension: headless only");
    }
    VkApplicationInfo app{};
    app.sType      = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "DIL";
    app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo ii{};
    ii.sType                   = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ii.pApplicationInfo        = &app;
    ii.enabledExtensionCount   = (uint32_t)exts.size();
    ii.ppEnabledExtensionNames = exts.data();
    if (c.t.vkCreateInstance(&ii, nullptr, &c.inst) != VK_SUCCESS)
    {
        c.inst = VK_NULL_HANDLE;
        teardown(false);
        return false;
    }
    auto gii = [](const char* n) { return V().t.vkGetInstanceProcAddr(V().inst, n); };
    bool good = true;
#define X(n) good = load(c.t.n, gii, #n) && good;
    DIL_VK_INSTANCE_FNS(X)
#undef X
    if (c.have_surface_ext)
    {
#define X(n) good = load(c.t.n, gii, #n) && good;
        DIL_VK_SURFACE_FNS(X)
#undef X
        c.t.createWaylandSurface = reinterpret_cast<PFN_createWaylandSurface>(gii("vkCreateWaylandSurfaceKHR"));
        c.t.createXlibSurface    = reinterpret_cast<PFN_createXlibSurface>(gii("vkCreateXlibSurfaceKHR"));
    }
    if (!good)
    {
        teardown(false);
        return false;
    }

    // The window's surface, so the device can be chosen for it.
    if (c.have_surface_ext)
    {
        VkResult r = VK_ERROR_INITIALIZATION_FAILED;
        if (c.win.kind == NativeWindow::Kind::Wayland && c.t.createWaylandSurface)
        {
            WaylandSurfaceCreateInfo si;
            si.display = c.win.display;
            si.surface = c.win.surface;
            r = c.t.createWaylandSurface(c.inst, &si, nullptr, &c.surface);
        }
        else if (c.win.kind == NativeWindow::Kind::Xlib && c.t.createXlibSurface)
        {
            XlibSurfaceCreateInfo si;
            si.dpy    = c.win.display;
            si.window = c.win.window;
            r = c.t.createXlibSurface(c.inst, &si, nullptr, &c.surface);
        }
        if (r != VK_SUCCESS)
        {
            complain("surface", "could not make a surface for the window");
            c.surface = VK_NULL_HANDLE;
            c.have_surface_ext = false;
        }
    }

    // The physical device: a discrete GPU, then an integrated one; the software one only when asked.
    uint32_t nd = 0;
    c.t.vkEnumeratePhysicalDevices(c.inst, &nd, nullptr);
    std::vector<VkPhysicalDevice> devs(nd);
    c.t.vkEnumeratePhysicalDevices(c.inst, &nd, devs.data());
    const char* want = getenv("DIL_VULKAN_DEVICE");
    int best = -1;
    int best_rank = 0;
    uint32_t best_family = 0;
    for (uint32_t i = 0; i < nd; ++i)
    {
        VkPhysicalDeviceProperties p;
        c.t.vkGetPhysicalDeviceProperties(devs[i], &p);
        if (!wanted(p, want))
            continue;
        uint32_t nq = 0;
        c.t.vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &nq, nullptr);
        std::vector<VkQueueFamilyProperties> qs(nq);
        c.t.vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &nq, qs.data());
        int fam = -1;
        for (uint32_t q = 0; q < nq; ++q)
        {
            if (!(qs[q].queueFlags & VK_QUEUE_GRAPHICS_BIT))
                continue;
            if (c.surface)
            {
                VkBool32 sup = VK_FALSE;
                c.t.vkGetPhysicalDeviceSurfaceSupportKHR(devs[i], q, c.surface, &sup);
                if (!sup)
                    continue;
            }
            fam = (int)q;
            break;
        }
        if (fam < 0)
            continue;
        if (best < 0 || rank(p) > best_rank)
        {
            best        = (int)i;
            best_rank   = rank(p);
            best_family = (uint32_t)fam;
        }
    }
    if (best < 0)
    {
        ::dil::log_info("dil", "vulkan: no usable device%s", want && *want ? " (DIL_VULKAN_DEVICE)" : "");
        teardown(false);
        return false;
    }
    c.pd   = devs[(size_t)best];
    c.qfam = best_family;
    c.t.vkGetPhysicalDeviceProperties(c.pd, &c.props);
    c.t.vkGetPhysicalDeviceMemoryProperties(c.pd, &c.mem);
    c.lavapipe = is_cpu(c.props);

    // The device, with the swapchain extension when it presents.
    const bool present = c.surface != VK_NULL_HANDLE;
    std::vector<const char*> dexts;
    if (present)
        dexts.push_back("VK_KHR_swapchain");
    c.incremental = false;
    if (present)
    {
        uint32_t ne = 0;
        c.t.vkEnumerateDeviceExtensionProperties(c.pd, nullptr, &ne, nullptr);
        std::vector<VkExtensionProperties> have(ne);
        if (ne)
            c.t.vkEnumerateDeviceExtensionProperties(c.pd, nullptr, &ne, have.data());
        for (const VkExtensionProperties& e : have)
            if (strcmp(e.extensionName, "VK_KHR_incremental_present") == 0)
                c.incremental = true;
        if (c.incremental)
            dexts.push_back("VK_KHR_incremental_present");
    }
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qi{};
    qi.sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qi.queueFamilyIndex = c.qfam;
    qi.queueCount       = 1;
    qi.pQueuePriorities = &prio;
    VkDeviceCreateInfo di{};
    di.sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    di.queueCreateInfoCount    = 1;
    di.pQueueCreateInfos       = &qi;
    di.enabledExtensionCount   = (uint32_t)dexts.size();
    di.ppEnabledExtensionNames = dexts.data();
    if (!ok(c.t.vkCreateDevice(c.pd, &di, nullptr, &c.dev), "vkCreateDevice"))
    {
        c.dev = VK_NULL_HANDLE;
        teardown(false);
        return false;
    }
    auto gdp = [](const char* n) { return V().t.vkGetDeviceProcAddr(V().dev, n); };
#define X(n) good = load(c.t.n, gdp, #n) && good;
    DIL_VK_DEVICE_FNS(X)
#undef X
    if (present)
    {
#define X(n) good = load(c.t.n, gdp, #n) && good;
        DIL_VK_SWAPCHAIN_FNS(X)
#undef X
    }
    if (!good)
    {
        complain("device", "a core entry point is missing");
        teardown(true);
        return false;
    }
    c.t.vkGetDeviceQueue(c.dev, c.qfam, 0, &c.q);

    // The colour format: the swapchain's when there is one, so every target and pipeline agrees with it.
    c.color = VK_FORMAT_R8G8B8A8_UNORM;
    c.present_mode = VK_PRESENT_MODE_FIFO_KHR;
    if (present)
    {
        // On Wayland, MAILBOX when the surface has it: the host already paces each frame by
        // wl_surface.frame, and FIFO's present waits on wp_fifo_v1 barriers that a compositor with
        // nothing else to repaint (GNOME 50's mutter, headless) does not clear for up to a minute.
        // X11 keeps FIFO: it is that window's only pacing.
        if (c.win.kind == NativeWindow::Kind::Wayland)
        {
            uint32_t nm = 0;
            c.t.vkGetPhysicalDeviceSurfacePresentModesKHR(c.pd, c.surface, &nm, nullptr);
            std::vector<VkPresentModeKHR> ms(nm);
            c.t.vkGetPhysicalDeviceSurfacePresentModesKHR(c.pd, c.surface, &nm, ms.data());
            for (uint32_t i = 0; i < nm && i < ms.size(); ++i)
                if (ms[i] == VK_PRESENT_MODE_MAILBOX_KHR)
                    c.present_mode = VK_PRESENT_MODE_MAILBOX_KHR;
        }
        uint32_t nf = 0;
        c.t.vkGetPhysicalDeviceSurfaceFormatsKHR(c.pd, c.surface, &nf, nullptr);
        std::vector<VkSurfaceFormatKHR> fs(nf);
        c.t.vkGetPhysicalDeviceSurfaceFormatsKHR(c.pd, c.surface, &nf, fs.data());
        bool found = false;
        for (VkFormat want_f : { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM })
        {
            for (const VkSurfaceFormatKHR& f : fs)
                if (f.format == want_f && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                {
                    c.color = want_f;
                    found   = true;
                    break;
                }
            if (found)
                break;
        }
        if (!found && nf == 1 && fs[0].format == VK_FORMAT_UNDEFINED)
            found = true;   // anything goes
        if (!found)
        {
            complain("surface", "no UNORM 8-bit colour format: presenting is off (headless only)");
            c.t.vkDestroySurfaceKHR(c.inst, c.surface, nullptr);
            c.surface = VK_NULL_HANDLE;
        }
    }

    // Render passes, the layout of resources, and the shared shader.
    c.rp_layer   = make_rp(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    c.rp_present = make_rp(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    c.rp_xfer    = make_rp(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    c.rp_layer_load   = make_rp(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true);
    c.rp_present_load = make_rp(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, true);
    c.rp_xfer_load    = make_rp(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, true);
    VkDescriptorSetLayoutBinding b[6]{};
    b[0] = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    b[1] = { 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    b[2] = { 2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr };
    // More textures, written only into the sets of the draws that read them -- a blend mode's
    // backdrop, a ShaderEffect's own samplers (C5) -- and statically used by no
    // other pipeline, so the rest leave them unwritten.
    b[3] = { 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    b[4] = { 4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    b[5] = { 5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    VkDescriptorSetLayoutCreateInfo li{};
    li.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 6;
    li.pBindings    = b;
    VkPipelineLayoutCreateInfo pli{};
    pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    VkSamplerCreateInfo si{};
    si.sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si.magFilter    = VK_FILTER_LINEAR;
    si.minFilter    = VK_FILTER_LINEAR;
    si.mipmapMode   = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod       = 0.25f;
    good = c.rp_layer && c.rp_present && c.rp_xfer &&
           ok(c.t.vkCreateDescriptorSetLayout(c.dev, &li, nullptr, &c.dsl), "vkCreateDescriptorSetLayout");
    if (good)
    {
        pli.setLayoutCount = 1;
        pli.pSetLayouts    = &c.dsl;
        good = ok(c.t.vkCreatePipelineLayout(c.dev, &pli, nullptr, &c.pl), "vkCreatePipelineLayout") &&
               ok(c.t.vkCreateSampler(c.dev, &si, nullptr, &c.sampler), "vkCreateSampler");
    }
    if (good)
        c.vert = make_module(sp::kMainVert, sizeof sp::kMainVert);
    VkCommandPoolCreateInfo cpi{};
    cpi.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpi.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpi.queueFamilyIndex = c.qfam;
    good = good && c.vert && ok(c.t.vkCreateCommandPool(c.dev, &cpi, nullptr, &c.cpool), "vkCreateCommandPool");
    if (good)
    {
        VkCommandBufferAllocateInfo ai{};
        ai.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool        = c.cpool;
        ai.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        VkFenceCreateInfo fi{};
        fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        VkSemaphoreCreateInfo smi{};
        smi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        good = ok(c.t.vkAllocateCommandBuffers(c.dev, &ai, &c.cmd), "vkAllocateCommandBuffers") &&
               ok(c.t.vkCreateFence(c.dev, &fi, nullptr, &c.fence), "vkCreateFence") &&
               ok(c.t.vkCreateSemaphore(c.dev, &smi, nullptr, &c.acquire), "vkCreateSemaphore") &&
               // The second frame in flight's (P9).
               ok(c.t.vkAllocateCommandBuffers(c.dev, &ai, &c.spare.cmd), "vkAllocateCommandBuffers") &&
               ok(c.t.vkCreateFence(c.dev, &fi, nullptr, &c.spare.fence), "vkCreateFence") &&
               ok(c.t.vkCreateSemaphore(c.dev, &smi, nullptr, &c.spare.acquire), "vkCreateSemaphore");
    }
    // The buffers a frame is built in (host-visible, no staging): a pair of
    // vertex and index buffers per frame in flight, and a half per frame of
    // the uniform and effect-quad buffers.
    good = good && make_buffer(c.vbuf, 1 << 20, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true) &&
           make_buffer(c.ibuf, 1 << 20, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true) &&
           make_buffer(c.spare.vbuf, 1 << 20, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true) &&
           make_buffer(c.spare.ibuf, 1 << 20, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true) &&
           make_buffer(c.fxbuf, (VkDeviceSize)kFrames * kFxQuads * 6 * sizeof(DrawVert),
                       VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true) &&
           make_buffer(c.ubo, (VkDeviceSize)kFrames * kUboBlocks * kUboAlign, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                       true);
    if (!good)
    {
        teardown(true);
        return false;
    }

    // Something to sample when a command has no texture.
    const uint32_t one = 0xFFFFFFFFu;
    if (!make_image(c.white, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, false) ||
        !write_set(c.white) || !upload(c.white, 0, 0, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, &one, true))
    {
        teardown(true);
        return false;
    }
    c.white.used = true;

    ::dil::log_info("dil", "Vulkan: %s (%s)", c.props.deviceName,
                    c.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? "discrete"
                    : c.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? "integrated"
                    : c.lavapipe                                                    ? "software"
                                                                                    : "other");
    c.ready = true;
    return true;
}

void shutdown()
{
    if (V().ready || V().inst)
        teardown(true);
}

void lost()
{
    // The device is gone: best-effort teardown (the calls may fail, which is fine), a new generation so whoever
    // kept pixels uploads them again, and not ready: the host's next frame_begin() builds it all again.
    Ctx& c = V();
    const int gen = c.gen + 1;
    teardown(false);
    V().gen = gen;
}

//-----------------------------------------------------------------------------
// Textures, public
//-----------------------------------------------------------------------------

TextureId create_texture(int w, int h, Format fmt, const void* pixels)
{
    Ctx& c = V();
    if (!c.ready || w <= 0 || h <= 0)
        return 0;
    Tex t;
    const VkFormat vf = fmt == Format::R8 ? VK_FORMAT_R8_UNORM : VK_FORMAT_R8G8B8A8_UNORM;
    if (!make_image(t, w, h, vf, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, fmt == Format::R8) ||
        !write_set(t) || !upload(t, 0, 0, w, h, vf, pixels, true))
    {
        destroy_tex(t, VK_NULL_HANDLE);
        return 0;
    }
    t.used = true;
    uint32_t id;
    if (!c.free_ids.empty())
    {
        id = c.free_ids.back();
        c.free_ids.pop_back();
        c.texs[id - 1] = t;
    }
    else
    {
        c.texs.push_back(t);
        id = (uint32_t)c.texs.size();
    }
    return (TextureId)id;
}

void update_texture(TextureId tex, int x, int y, int w, int h, Format fmt, const void* pixels)
{
    note_texture(tex);   // a layer that drew it is stale (B2)
    Tex* t = tex_of(tex);
    if (!V().ready || !t || w <= 0 || h <= 0)
        return;
    upload(*t, x, y, w, h, fmt == Format::R8 ? VK_FORMAT_R8_UNORM : VK_FORMAT_R8G8B8A8_UNORM, pixels, false);
}

bool make_mipmapped(TextureId tex)
{
    Ctx& c = V();
    Tex* t = tex_of(tex);
    if (!c.ready || !t || t->levels > 1)
        return t && t->levels > 1;
    // Its pixels have to be there first.
    if (!flush_uploads_now())
        return false;
    Tex n;
    const uint32_t levels = mip_levels(t->w, t->h);
    if (!make_image(n, t->w, t->h, VK_FORMAT_R8G8B8A8_UNORM,
                    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                    false, levels))
    {
        destroy_tex(n, VK_NULL_HANDLE);
        return false;
    }
    OneShot o = one_shot_begin();
    bool    good = o.ok_;
    if (good)
    {
        record_mip_copy(o.cmd, t->img, n.img, t->w, t->h, levels);
        good = one_shot_end(o);
    }
    // Sets of its own for the new view. The old ones are not rewritten: the
    // frame still in flight may have bound them, and a set in use by a pending
    // command buffer must not be updated. They go with the old image, through
    // `dead`, back to free_sets once that frame's fence has signalled.
    if (!good || !write_set(n))
    {
        destroy_tex(n, VK_NULL_HANDLE);
        return false;
    }
    c.dead.push_back({ *t, VK_NULL_HANDLE });
    n.used = true;
    *t     = n;
    return true;
}

void destroy_texture(TextureId tex)
{
    note_texture(tex);   // a layer that drew it is stale (B2)
    Ctx& c = V();
    Tex* t = tex_of(tex);
    if (!c.ready || !t)
        return;
    // Pixels still queued for it would be recorded against a destroyed image:
    // nothing submitted references their stages yet, so they just go.
    for (size_t k = c.uploads.size(); k-- > 0;)
        if (c.uploads[k].img == t->img)
        {
            free_buffer(c.uploads[k].stage);
            c.uploads.erase(c.uploads.begin() + (ptrdiff_t)k);
        }
    c.dead.push_back({ *t, VK_NULL_HANDLE });
    *t = Tex{};
    c.free_ids.push_back((uint32_t)tex);
}

//-----------------------------------------------------------------------------
// Drawing
//-----------------------------------------------------------------------------

namespace {

void ortho(float x0, float y0, float x1, float y1, float out[16])
{
    // y0 -> -1 (row 0, the top), y1 -> +1: GL's flipped projection, which is Vulkan's natural one.
    const float L = x0, R = x1, T = y1, B = y0;
    const float m[16] = {
        2.0f / (R - L), 0.0f,           0.0f, 0.0f,
        0.0f,           2.0f / (T - B), 0.0f, 0.0f,
        0.0f,           0.0f,           1.0f, 0.0f,
        (R + L) / (L - R), (T + B) / (B - T), 0.0f, 1.0f,
    };
    memcpy(out, m, sizeof m);
}

// Writes a block into the frame's uniform buffer and returns its dynamic offset.
uint32_t ubo_block(const void* data, size_t bytes)
{
    Ctx& c = V();
    if (c.ubo_cursor >= c.ubo_end)
        return c.slot * kUboBlocks * kUboAlign;   // a frame this complex is not drawn right; its first block is as good as any
    const uint32_t off = c.ubo_cursor * kUboAlign;
    ++c.ubo_cursor;
    memcpy((char*)c.ubo.map + off, data, bytes < kUboAlign ? bytes : kUboAlign);
    return off;
}

struct FragBlock
{
    uint8_t d[kUboAlign];
};

// The built-in fragment block (std140; the offsets come from the header dilc wrote).
FragBlock frag_block(const EffectParams* fx, int w, int h, float step_x, float step_y, bool premul,
                     const VariantParams* vp = nullptr)
{
    FragBlock b;
    memset(b.d, 0, sizeof b.d);
    // A variant's 64 bytes: uP0..uP3 sit one after another in the block.
    if (vp)
        memcpy(b.d + sp::kFragUniform_uP0, vp->p, sizeof vp->p);
    auto f1 = [&](uint32_t off, float v) { memcpy(b.d + off, &v, 4); };
    f1(sp::kFragUniform_uStep, step_x);
    f1(sp::kFragUniform_uStep + 4, step_y);
    f1(sp::kFragUniform_uPremulSrc, premul ? 1.0f : 0.0f);
    if (fx)
    {
        f1(sp::kFragUniform_uRadius, fx->radius);
        f1(sp::kFragUniform_uAmount, fx->amount);
        f1(sp::kFragUniform_uColor,      (float)(fx->color         & 0xFFu) / 255.0f);
        f1(sp::kFragUniform_uColor + 4,  (float)((fx->color >> 8)  & 0xFFu) / 255.0f);
        f1(sp::kFragUniform_uColor + 8,  (float)((fx->color >> 16) & 0xFFu) / 255.0f);
        f1(sp::kFragUniform_uColor + 12, (float)((fx->color >> 24) & 0xFFu) / 255.0f);
        f1(sp::kFragUniform_uOffset,     w > 0 ? fx->offset_x / (float)w : 0.0f);
        f1(sp::kFragUniform_uOffset + 4, h > 0 ? fx->offset_y / (float)h : 0.0f);
    }
    return b;
}

// A ShaderEffect's block: { vec4 u[4]; float dil_Opacity; } (sixteen floats).
FragBlock custom_block(const CustomEffect* ce)
{
    FragBlock b;
    memset(b.d, 0, sizeof b.d);
    if (ce)
        memcpy(b.d, ce->u, sizeof ce->u);
    const float opacity = 1.0f;
    memcpy(b.d + 64, &opacity, 4);
    return b;
}

struct Recorder
{
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkPipeline      cur_pipe = VK_NULL_HANDLE;
    bool            in_pass = false;
};

void begin_pass(Recorder& r, VkFramebuffer fb, VkRenderPass rp, int w, int h, const float clear[4],
                bool stencil = false)
{
    // The colour, and -- rp_stencil's -- the stencil, to 0.
    VkClearValue cv[2];
    memcpy(cv[0].color.float32, clear, sizeof cv[0].color.float32);
    cv[1].depthStencil = { 1.0f, 0 };
    VkRenderPassBeginInfo bi{};
    bi.sType             = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    bi.renderPass        = rp;
    bi.framebuffer       = fb;
    bi.renderArea        = { { 0, 0 }, { (uint32_t)w, (uint32_t)h } };
    bi.clearValueCount   = stencil ? 2 : 1;
    bi.pClearValues      = cv;
    VKT(vkCmdBeginRenderPass)(r.cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp{ 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f };
    VKT(vkCmdSetViewport)(r.cmd, 0, 1, &vp);
    VkRect2D sc{ { 0, 0 }, { (uint32_t)w, (uint32_t)h } };
    VKT(vkCmdSetScissor)(r.cmd, 0, 1, &sc);
    r.in_pass  = true;
    r.cur_pipe = VK_NULL_HANDLE;
}

void end_pass(Recorder& r)
{
    VKT(vkCmdEndRenderPass)(r.cmd);
    r.in_pass = false;
}

void use_pipe(Recorder& r, VkPipeline p)
{
    if (p != r.cur_pipe)
    {
        VKT(vkCmdBindPipeline)(r.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
        r.cur_pipe = p;
    }
}

void bind_tex(Recorder& r, const Tex& t, uint32_t frag_off, uint32_t vert_off, Sampler s = Sampler::Linear)
{
    const uint32_t  offs[2] = { frag_off, vert_off };
    VkDescriptorSet set     = set_for(const_cast<Tex&>(t), s);
    VKT(vkCmdBindDescriptorSets)(r.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, V().pl, 0, 1, &set, 2, offs);
}

// An effect pass's quad: the whole of a target, in its own coordinates, sampling the whole of another.
void draw_fx_quad(Recorder& r, int w, int h)
{
    Ctx& c = V();
    if (c.fx_cursor >= c.fx_end)
        return;
    DrawVert q[6];
    const float W = (float)w, H = (float)h;
    const Vec2 p[6] = { { 0, 0 }, { W, 0 }, { W, H }, { W, H }, { 0, H }, { 0, 0 } };
    const Vec2 uv[6] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 1, 1 }, { 0, 1 }, { 0, 0 } };
    for (int i = 0; i < 6; ++i)
    {
        q[i].pos = p[i];
        q[i].uv  = uv[i];
        q[i].col = 0xFFFFFFFFu;   // not tinted
    }
    const VkDeviceSize off = (VkDeviceSize)c.fx_cursor * sizeof q;
    memcpy((char*)c.fxbuf.map + off, q, sizeof q);
    ++c.fx_cursor;
    VKT(vkCmdBindVertexBuffers)(r.cmd, 0, 1, &c.fxbuf.b, &off);
    VKT(vkCmdDraw)(r.cmd, 6, 1, 0, 0);
}

// P14: the rest of the target holds last frame; the damage is cleared, to be
// drawn again. Inside a pass on `screen`.
void clear_damage(const Recorder& rec, const Screen& screen)
{
    if (!screen.partial || screen.damage.extent.width == 0 || screen.damage.extent.height == 0)
        return;
    VkClearAttachment ca{};
    ca.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    ca.colorAttachment = 0;
    memcpy(ca.clearValue.color.float32, screen.clear, sizeof ca.clearValue.color.float32);
    VkClearRect cr{};
    cr.rect           = screen.damage;
    cr.baseArrayLayer = 0;
    cr.layerCount     = 1;
    VKT(vkCmdClearAttachments)(rec.cmd, 1, &ca, 1, &cr);
}

// Everything render() and render_to_rgba() share: records the draw list into the current command buffer, the
// depth-0 pass going into `screen`.
void draw_list(const DrawList& dl, const Screen& screen)
{
    Ctx& c = V();
    Recorder rec;
    rec.cmd = c.cmd;
    const int fb_w = screen.w, fb_h = screen.h;
    g_stats = FrameStats{};

    // The frame's vertices and indices, once.
    const size_t vb = dl.vertices().size() * sizeof(DrawVert), ib = dl.indices().size() * sizeof(DrawIdx);
    if (vb > c.vbuf.size || ib > c.ibuf.size)
    {
        // A larger frame than the buffers hold (nothing of this frame is in flight: it waited for its fence).
        VKT(vkDeviceWaitIdle)(c.dev);
        if (vb > c.vbuf.size)
        {
            free_buffer(c.vbuf);
            make_buffer(c.vbuf, (VkDeviceSize)std::max<size_t>(vb * 2, 1 << 20), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true);
        }
        if (ib > c.ibuf.size)
        {
            free_buffer(c.ibuf);
            make_buffer(c.ibuf, (VkDeviceSize)std::max<size_t>(ib * 2, 1 << 20), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true);
        }
        if (!c.vbuf.b || !c.ibuf.b)
            return;
    }
    memcpy(c.vbuf.map, dl.vertices().data(), vb);
    memcpy(c.ibuf.map, dl.indices().data(), ib);

    const std::vector<DrawPass>& passes = dl.passes();
    free_targets();
    std::vector<int> made(passes.size(), -1);
    // The depths there are, deepest first (pass_levels()): not every number
    // down from the deepest, which is past 1000 with a detached layer.
    std::vector<int> levels;
    pass_levels(passes, levels);

    //-- which layers are the same as last frame (see dil_gl.cpp) -----------
    const std::vector<DrawCmd>&  cmds = dl.commands();
    const std::vector<DrawVert>& vtx  = dl.vertices();
    const std::vector<DrawIdx>&  idx  = dl.indices();
    std::vector<std::vector<int>> of_pass(passes.size());
    std::vector<int>              back_by(passes.size(), -1);
    for (size_t ci = 0; ci < cmds.size(); ++ci)
    {
        const DrawCmd& cm = cmds[ci];
        if (cm.pass >= 0 && (size_t)cm.pass < passes.size())
            of_pass[(size_t)cm.pass].push_back((int)ci);
        if (cm.tex_pass > 0 && (size_t)cm.tex_pass < passes.size())
            back_by[(size_t)cm.tex_pass] = (int)ci;
    }
    std::vector<uint64_t> key(passes.size(), 0);
    std::vector<char>     hit(passes.size(), 0);
    layer_keys(dl, of_pass, back_by, key);
    // Last frame's texture for every layer whose key holds, found by
    // what drew it rather than by its number this frame.
    match_layers(dl, key, c.cache, c.targets, hit, made);

    const float transparent[4] = { 0, 0, 0, 0 };

    for (const int level : levels)
    {
        for (size_t pi = 0; pi < passes.size(); ++pi)
        {
            const DrawPass& p = passes[pi];
            if (p.depth != level)
                continue;
            if (hit[pi])
            {
                ++g_stats.layers_cached;
                continue;
            }
            if (pi > 0)
                ++g_stats.layers_drawn;

            int   vw = fb_w, vh = fb_h;
            float proj[16];
            bool  stencil_ok = false;   // this pass's target has a stencil, and draws through rp_stencil
            if (pi == 0)
            {
                begin_pass(rec, screen.fb, screen.rp, fb_w, fb_h, screen.clear);
                ortho(0.0f, 0.0f, (float)fb_w, (float)fb_h, proj);
                clear_damage(rec, screen);
            }
            else
            {
                // layer.textureSize: a texture of its own size, the box drawn scaled to fill it.
                vw = p.tex_w > 0 ? p.tex_w : (int)(p.box.x1 - p.box.x0 + 0.5f);
                vh = p.tex_h > 0 ? p.tex_h : (int)(p.box.y1 - p.box.y0 + 0.5f);
                const int ti = take_target(vw, vh);
                made[pi] = ti;
                if (ti < 0)
                    continue;
                // Stencil-then-cover fills count in a stencil of the layer's
                // own, from 0, through rp_stencil and its pipelines.
                Target& t  = c.targets[(size_t)ti];
                stencil_ok = p.stencil && effect_pipe(EffectKind::None) && attach_stencil(t);
                if (stencil_ok)
                    begin_pass(rec, t.fb_stencil, c.rp_stencil, t.t.w, t.t.h, transparent, true);
                else
                    begin_pass(rec, t.fb, c.rp_layer, t.t.w, t.t.h, transparent);
                ortho(p.box.x0, p.box.y0, p.box.x1, p.box.y1, proj);
            }

            Pipe* main = effect_pipe(EffectKind::None);
            if (!main)
            {
                end_pass(rec);
                continue;
            }
            use_pipe(rec, stencil_ok ? stencil_pipe(StencilMode::None, main->frag) : main->blend_on);
            const VkDeviceSize zero = 0;
            VKT(vkCmdBindVertexBuffers)(rec.cmd, 0, 1, &c.vbuf.b, &zero);
            VKT(vkCmdBindIndexBuffer)(rec.cmd, c.ibuf.b, 0, VK_INDEX_TYPE_UINT32);
            const FragBlock f0 = frag_block(nullptr, 0, 0, 0, 0, false), f1 = frag_block(nullptr, 0, 0, 0, 0, true);
            const uint32_t  off_f0 = ubo_block(f0.d, sizeof f0.d), off_f1 = ubo_block(f1.d, sizeof f1.d);
            const uint32_t  off_v  = ubo_block(proj, sizeof proj);
            bool premul = false;

            // This pass's commands only (of_pass, as dil_gl.cpp walks them):
            // every command for every pass was passes x commands a frame.
            for (int ci : of_pass[pi])
            {
                const DrawCmd& cmd = dl.commands()[(size_t)ci];
                if (cmd.elem_count == 0 || cmd.clip.empty())
                    continue;
                // A fill by stencil and cover where there is no stencil would
                // cover its whole box: not drawn at all instead.
                if (cmd.stencil != StencilMode::None && !stencil_ok)
                    continue;
                const float ox = (pi == 0) ? 0.0f : p.box.x0;
                const float oy = (pi == 0) ? 0.0f : p.box.y0;
                // Whole pixels, rounded outward (see dil_gl.cpp). Vulkan's rows count from the top for both.
                // Box pixels to target pixels: 1 unless the layer has a texture size of its own.
                const float kx = pi == 0 ? 1.0f : (float)vw / (p.box.x1 - p.box.x0);
                const float ky = pi == 0 ? 1.0f : (float)vh / (p.box.y1 - p.box.y0);
                const float fx0 = floorf((cmd.clip.x0 - ox) * kx), fx1 = ceilf((cmd.clip.x1 - ox) * kx);
                const float fy0 = floorf((cmd.clip.y0 - oy) * ky), fy1 = ceilf((cmd.clip.y1 - oy) * ky);
                int x = (int)fx0, y = (int)fy0, w = (int)(fx1 - fx0), h = (int)(fy1 - fy0);
                if (w <= 0 || h <= 0)
                    continue;
                // The scissor may not leave the target.
                const int tw = pi == 0 ? fb_w : c.targets[(size_t)made[pi]].t.w;
                const int th = pi == 0 ? fb_h : c.targets[(size_t)made[pi]].t.h;
                if (x < 0) { w += x; x = 0; }
                if (y < 0) { h += y; y = 0; }
                if (x + w > tw) w = tw - x;
                if (y + h > th) h = th - y;
                // P14: the screen's commands only inside the damage.
                if (pi == 0 && screen.partial)
                {
                    const int dx0 = screen.damage.offset.x, dy0 = screen.damage.offset.y;
                    const int dx1 = dx0 + (int)screen.damage.extent.width;
                    const int dy1 = dy0 + (int)screen.damage.extent.height;
                    const int nx0 = std::max(x, dx0), ny0 = std::max(y, dy0);
                    const int nx1 = std::min(x + w, dx1), ny1 = std::min(y + h, dy1);
                    x = nx0;
                    y = ny0;
                    w = nx1 - nx0;
                    h = ny1 - ny0;
                }
                if (w <= 0 || h <= 0)
                    continue;
                VkRect2D sc{ { x, y }, { (uint32_t)w, (uint32_t)h } };
                VKT(vkCmdSetScissor)(rec.cmd, 0, 1, &sc);

                const Tex* tx = nullptr;
                if (cmd.tex_pass >= 0)
                {
                    const int ti = (size_t)cmd.tex_pass < made.size() ? made[(size_t)cmd.tex_pass] : -1;
                    if (ti < 0)
                        continue;
                    tx     = &c.targets[(size_t)ti].t;
                    premul = true;
                }
                else
                {
                    tx     = cmd.tex ? tex_of(cmd.tex) : nullptr;
                    if (!tx)
                        tx = &c.white;
                    premul = false;
                }
                // A layer drawn back with a blend mode that reads the backdrop: the pass is
                // ended, the target under the quad copied, the pass re-opened loading what is there, and
                // the BlendShader writes the finished pixels, blending off.
                Pipe* bpipe = cmd.tex_pass >= 0 && blend_needs_shader(cmd.blend) ? variant_pipe(Variant::BlendShader) : nullptr;
                if (bpipe && bpipe->blend_off)
                {
                    const DrawIdx q = idx[cmd.idx_offset];
                    auto corner = [&](DrawIdx i) {
                        const Vec2 v = vtx[i].pos;
                        return Vec2((v.x - ox) * kx, (v.y - oy) * ky);
                    };
                    BackdropRegion br;
                    if (backdrop_region(corner(q), corner(q + 1), corner(q + 3), x, y, x + w, y + h, tw, th, br))
                    {
                        VkImage       src     = pi == 0 ? screen.img : c.targets[(size_t)made[pi]].t.img;
                        VkImageLayout src_fin = pi == 0 ? screen.final : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                        VkRenderPass  rp_load = pi == 0 ? screen.rp_load : c.rp_layer_load;
                        VkFramebuffer fb      = pi == 0 ? screen.fb : c.targets[(size_t)made[pi]].fb;
                        // The copy, grown to hold the region.
                        if (!c.backdrop.img || c.backdrop.w < br.w || c.backdrop.h < br.h)
                        {
                            if (c.backdrop.img)
                                c.dead.push_back({ c.backdrop, VK_NULL_HANDLE });
                            c.backdrop = Tex{};
                            const int bw = ((std::max(br.w, 1) + 63) & ~63), bh = ((std::max(br.h, 1) + 63) & ~63);
                            if (!make_image(c.backdrop, bw, bh, c.color, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, false))
                                c.backdrop = Tex{};
                            c.backdrop_layout = VK_IMAGE_LAYOUT_UNDEFINED;
                        }
                        VkDescriptorSet set = VK_NULL_HANDLE;
                        VkDescriptorPool pool = VK_NULL_HANDLE;
                        if (c.backdrop.img && rp_load && alloc_set(set, pool))
                        {
                            c.frame_sets.push_back({ set, pool });
                            end_pass(rec);
                            const VkPipelineStageFlags xfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
                            barrier_levels(rec.cmd, src, 0, 1, src_fin, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, xfer,
                                           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                            barrier_levels(rec.cmd, c.backdrop.img, 0, 1, c.backdrop_layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                           VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, xfer, VK_ACCESS_SHADER_READ_BIT,
                                           VK_ACCESS_TRANSFER_WRITE_BIT);
                            VkImageCopy cp{};
                            cp.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                            cp.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                            cp.srcOffset      = { br.x, br.y, 0 };
                            cp.extent         = { (uint32_t)br.w, (uint32_t)br.h, 1 };
                            VKT(vkCmdCopyImage)(rec.cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, c.backdrop.img,
                                                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
                            barrier_levels(rec.cmd, c.backdrop.img, 0, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, xfer, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                           VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
                            c.backdrop_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                            barrier_levels(rec.cmd, src, 0, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, xfer,
                                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                                           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT);
                            begin_pass(rec, fb, rp_load, tw, th, transparent);
                            VKT(vkCmdSetScissor)(rec.cmd, 0, 1, &sc);

                            fill_set(set, tx->view, c.sampler);
                            VkDescriptorImageInfo bi{ c.sampler, c.backdrop.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
                            VkWriteDescriptorSet wb{};
                            wb.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                            wb.dstSet          = set;
                            wb.dstBinding      = 3;
                            wb.descriptorCount = 1;
                            wb.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                            wb.pImageInfo      = &bi;
                            VKT(vkUpdateDescriptorSets)(c.dev, 1, &wb, 0, nullptr);

                            VariantParams bvp;
                            backdrop_params(cmd.blend, corner(q), corner(q + 1), corner(q + 3), br, c.backdrop.w,
                                            c.backdrop.h, false, bvp);
                            const FragBlock fb_ = frag_block(nullptr, 0, 0, 0, 0, true, &bvp);
                            const uint32_t  offs[2] = { ubo_block(fb_.d, sizeof fb_.d), off_v };
                            use_pipe(rec, bpipe->blend_off);
                            VKT(vkCmdBindDescriptorSets)(rec.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c.pl, 0, 1, &set, 2, offs);
                            VKT(vkCmdDrawIndexed)(rec.cmd, cmd.elem_count, 1, cmd.idx_offset, 0, 0);
                            use_pipe(rec, main->blend_on);
                            continue;
                        }
                    }
                }

                // A shader variant: its own pipeline and block for this one command.
                Pipe* vpipe = cmd.variant != Variant::None ? variant_pipe(cmd.variant) : nullptr;
                if (vpipe)
                {
                    const VariantParams* vparams =
                        cmd.vparams >= 0 && (size_t)cmd.vparams < dl.variant_params().size()
                            ? &dl.variant_params()[(size_t)cmd.vparams] : nullptr;
                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);
                    use_pipe(rec, pipe_for(*vpipe, cmd.blend));
                    // Its second texture: the layer tagged tex1 at binding 3 of a set of this
                    // frame's; white where there is none.
                    VkDescriptorSet  set1  = VK_NULL_HANDLE;
                    VkDescriptorPool pool1 = VK_NULL_HANDLE;
                    if (cmd.tex1 && alloc_set(set1, pool1))
                    {
                        c.frame_sets.push_back({ set1, pool1 });
                        fill_set(set1, tx->view, cmd.sampler == Sampler::Linear ? c.sampler
                                                 : sampler_of(cmd.sampler == Sampler::Nearest ? 0 : 1));
                        VkImageView v1 = c.white.view;
                        const int   sp = dl.pass_of(cmd.tex1);
                        if (sp > 0 && (size_t)sp < made.size() && made[(size_t)sp] >= 0)
                            v1 = c.targets[(size_t)made[(size_t)sp]].t.view;
                        VkDescriptorImageInfo bi{ c.sampler, v1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
                        VkWriteDescriptorSet  wb{};
                        wb.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                        wb.dstSet          = set1;
                        wb.dstBinding      = 3;
                        wb.descriptorCount = 1;
                        wb.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                        wb.pImageInfo      = &bi;
                        VKT(vkUpdateDescriptorSets)(c.dev, 1, &wb, 0, nullptr);
                        const uint32_t offs[2] = { ubo_block(fv.d, sizeof fv.d), off_v };
                        VKT(vkCmdBindDescriptorSets)(rec.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c.pl, 0, 1, &set1, 2, offs);
                    }
                    else
                        bind_tex(rec, *tx, ubo_block(fv.d, sizeof fv.d), off_v, cmd.sampler);
                    VKT(vkCmdDrawIndexed)(rec.cmd, cmd.elem_count, 1, cmd.idx_offset, 0, 0);
                    use_pipe(rec, main->blend_on);
                    continue;
                }
                bind_tex(rec, *tx, premul ? off_f1 : off_f0, off_v, cmd.sampler);
                // In a layer with a stencil, everything is the main program
                // through rp_stencil's pipelines: what the fill's three
                // steps (dil_path_stencil.cpp) are drawn with.
                if (stencil_ok)
                {
                    const VkPipeline sp = stencil_pipe(cmd.stencil, main->frag);
                    if (!sp)
                        continue;
                    use_pipe(rec, sp);
                    VKT(vkCmdDrawIndexed)(rec.cmd, cmd.elem_count, 1, cmd.idx_offset, 0, 0);
                    continue;
                }
                // layer.blendMode: a pipeline with that blend state for this one command.
                const bool blended = cmd.blend != BlendMode::Normal && !blend_needs_shader(cmd.blend);
                if (blended)
                    use_pipe(rec, pipe_for(*main, cmd.blend));
                VKT(vkCmdDrawIndexed)(rec.cmd, cmd.elem_count, 1, cmd.idx_offset, 0, 0);
                if (blended)
                    use_pipe(rec, main->blend_on);
            }
            end_pass(rec);
        }

        // The effects on the layers just finished, before the level above draws them back.
        if (level == 0)
            continue;
        // Each layer's own command drawing it back (back_by), not every
        // command at every level: a ShaderEffectSource's layer is 1000 levels
        // deep (begin_layer), and each of those levels walked the whole list.
        for (size_t lp = 1; lp < passes.size(); ++lp)
        {
            if (passes[lp].depth != level || back_by[lp] < 0)
                continue;
            const DrawCmd& cmd = dl.commands()[(size_t)back_by[lp]];
            if (cmd.tex_pass < 0 || !cmd.effect.any())
                continue;
            if ((size_t)cmd.tex_pass >= passes.size() || passes[(size_t)cmd.tex_pass].depth != level)
                continue;
            if (hit[(size_t)cmd.tex_pass])
                continue;
            const int si = made[(size_t)cmd.tex_pass];
            if (si < 0)
                continue;

            const EffectParams& fx = cmd.effect;
            Pipe* pr = fx.kind == EffectKind::Custom ? custom_pipe(dl.shader(fx.program)) : effect_pipe(fx.kind);
            if (!pr)
                continue;
            const int tw = c.targets[(size_t)si].t.w, th = c.targets[(size_t)si].t.h;

            // One pass of an effect into `ti`: clear, then draw the quad with `pipe` reading `src`.
            auto into = [&](int ti, VkPipeline pipe, const Tex& src, const FragBlock& fb) {
                const int w = c.targets[(size_t)ti].t.w, h = c.targets[(size_t)ti].t.h;
                float m[16];
                ortho(0.0f, 0.0f, (float)w, (float)h, m);
                begin_pass(rec, c.targets[(size_t)ti].fb, c.rp_layer, w, h, transparent);
                use_pipe(rec, pipe);
                bind_tex(rec, src, ubo_block(fb.d, sizeof fb.d), ubo_block(m, sizeof m));
                draw_fx_quad(rec, w, h);
            };

            int result = -1;
            if (fx.kind == EffectKind::Blur || fx.kind == EffectKind::Shadow)
            {
                Pipe* blur = effect_pipe(EffectKind::Blur);
                if (!blur)
                    continue;
                // Wider still: on a copy halved and halved
                // again until the blur fits its taps; see dil_gl.cpp.
                int want = fx.radius >= 8.0f ? 2 : 1;   // under it, a half-size copy is levels off
                while (want < 16 && fx.radius * kBlurReach / (float)want > 24.0f)
                    want *= 2;
                int src = si, sw = tw, sh = th, got = 1;
                while (got * 2 < want)
                {
                    const int dw = (sw + 1) / 2, dh = (sh + 1) / 2;
                    const int d  = take_target(dw, dh);
                    if (d < 0)
                        break;
                    EffectParams copy;
                    copy.kind = EffectKind::Blur;
                    into(d, blur->blend_off, c.targets[(size_t)src].t, frag_block(&copy, dw, dh, 0.0f, 0.0f, false));
                    end_pass(rec);
                    src = d;
                    sw  = dw;
                    sh  = dh;
                    got *= 2;
                }
                const bool  half = want > 1;
                const int   bw   = half ? (sw + 1) / 2 : sw;
                const int   bh   = half ? (sh + 1) / 2 : sh;
                const float k    = (float)(half ? got * 2 : 1);
                const int across = take_target(bw, bh);
                const int down   = across >= 0 ? take_target(bw, bh) : -1;
                if (down < 0)
                    continue;
                EffectParams b1 = fx;
                b1.kind   = EffectKind::Blur;
                b1.radius = fx.radius / k;

                into(across, blur->blend_off, c.targets[(size_t)src].t,
                     frag_block(&b1, bw, bh, (half ? 2.0f : 1.0f) / (float)sw, 0.0f, false));
                end_pass(rec);
                into(down, blur->blend_off, c.targets[(size_t)across].t, frag_block(&b1, bw, bh, 0.0f, 1.0f / (float)bh, false));
                end_pass(rec);

                if (fx.kind == EffectKind::Blur)
                    result = down;
                else
                {
                    const int out = take_target(tw, th);
                    if (out < 0)
                        continue;
                    // The shadow from the blurred alpha, then the layer itself over it (premultiplied onto premultiplied).
                    into(out, pr->blend_off, c.targets[(size_t)down].t, frag_block(&fx, tw, th, 0.0f, 0.0f, false));
                    Pipe* main = effect_pipe(EffectKind::None);
                    if (main)
                    {
                        float m[16];
                        ortho(0.0f, 0.0f, (float)tw, (float)th, m);
                        use_pipe(rec, main->blend_on);
                        const FragBlock over = frag_block(nullptr, 0, 0, 0, 0, true);
                        bind_tex(rec, c.targets[(size_t)si].t, ubo_block(over.d, sizeof over.d), ubo_block(m, sizeof m));
                        draw_fx_quad(rec, tw, th);
                    }
                    end_pass(rec);
                    result = out;
                }
            }
            else
            {
                const int out = take_target(tw, th);
                if (out < 0)
                    continue;
                const CustomEffect* ce = fx.kind == EffectKind::Custom && fx.custom >= 0 &&
                                                 (size_t)fx.custom < dl.customs().size()
                                             ? &dl.customs()[(size_t)fx.custom] : nullptr;
                const FragBlock fb = fx.kind == EffectKind::Custom ? custom_block(ce) : frag_block(&fx, tw, th, 0.0f, 0.0f, false);
                // A vertex stage over a mesh: its pipeline, made from its SPIR-V with the fragment's.
                VkPipeline vs_pipe = VK_NULL_HANDLE;
                // Both texts make the key: a ShaderEffect with a vertex stage and no fragment
                // text (the passthrough's `pr`) has no pipeline of its own -- and its null text
                // added to a std::string crashed here.
                if (ce && ce->vertex >= 0 && dl.shader(ce->vertex) && dl.shader(fx.program) && pr->frag)
                {
                    const std::string vkey = std::string(dl.shader(ce->vertex)) + '\x01' + dl.shader(fx.program);
                    for (const Ctx::VsPipe& p : c.vs_pipes)
                        if (p.key == vkey)
                            vs_pipe = p.pipe;
                    if (!vs_pipe)
                    {
                        Ctx::VsPipe np;
                        np.key = vkey;
                        for (CustomShader& s : c.customs)
                            if (s.glsl == dl.shader(ce->vertex) && !s.words.empty())
                                np.vs = make_module(s.words.data(), s.words.size() * 4);
                        if (np.vs)
                            np.pipe = make_pipeline(pr->frag, false, BlendMode::Normal, np.vs);
                        vs_pipe = np.pipe;
                        c.vs_pipes.push_back(np);
                    }
                }
                const bool extras = vs_pipe || (ce && (ce->tex[0] || ce->tex[1] || ce->tex[2] || ce->key[0] || ce->key[1] || ce->key[2]));
                VkDescriptorSet set = VK_NULL_HANDLE;
                VkDescriptorPool pool = VK_NULL_HANDLE;
                if (extras && alloc_set(set, pool))
                {
                    // A ShaderEffect's own textures at bindings 3..5 of a set of this
                    // frame's: an Image's picture, or the layer its item was drawn into; white where none.
                    c.frame_sets.push_back({ set, pool });
                    fill_set(set, c.targets[(size_t)si].t.view, c.sampler);
                    VkDescriptorImageInfo ii[3];
                    VkWriteDescriptorSet  wr[3]{};
                    for (int k = 0; k < 3; ++k)
                    {
                        VkImageView view = c.white.view;
                        if (const Tex* t = ce->tex[k] ? tex_of(ce->tex[k]) : nullptr)
                            view = t->view;
                        else if (ce->key[k])
                        {
                            const int sp = dl.pass_of(ce->key[k]);
                            if (sp > 0 && (size_t)sp < made.size() && made[(size_t)sp] >= 0)
                                view = c.targets[(size_t)made[(size_t)sp]].t.view;
                        }
                        ii[k] = { c.sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
                        wr[k].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                        wr[k].dstSet          = set;
                        wr[k].dstBinding      = (uint32_t)(3 + k);
                        wr[k].descriptorCount = 1;
                        wr[k].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                        wr[k].pImageInfo      = &ii[k];
                    }
                    VKT(vkUpdateDescriptorSets)(c.dev, 3, wr, 0, nullptr);
                    const int w = c.targets[(size_t)out].t.w, h = c.targets[(size_t)out].t.h;
                    float m[16];
                    ortho(0.0f, 0.0f, (float)w, (float)h, m);
                    begin_pass(rec, c.targets[(size_t)out].fb, c.rp_layer, w, h, transparent);
                    use_pipe(rec, vs_pipe ? vs_pipe : pr->blend_off);
                    if (vs_pipe)
                    {
                        // The vertex block: { mat4 dil_Matrix; vec4 dil_u0..3; float dil_Opacity; } (144 bytes),
                        // and the mesh, in a buffer let go after the frame's fence.
                        uint8_t vb[144] = {};
                        scale_columns_dp(m, ce->dp);
                        memcpy(vb, m, 64);
                        memcpy(vb + 64, ce->u, 64);
                        const float one = 1.0f;
                        memcpy(vb + 128, &one, 4);
                        const uint32_t offs[2] = { ubo_block(fb.d, sizeof fb.d), ubo_block(vb, sizeof vb) };
                        VKT(vkCmdBindDescriptorSets)(rec.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c.pl, 0, 1, &set, 2, offs);
                        std::vector<float> mesh;
                        effect_mesh(*ce, w, h, mesh);
                        std::vector<DrawVert> dv(mesh.size() / 4);
                        for (size_t q = 0; q < dv.size(); ++q)
                        {
                            dv[q].pos = Vec2(mesh[q * 4], mesh[q * 4 + 1]);
                            dv[q].uv  = Vec2(mesh[q * 4 + 2], mesh[q * 4 + 3]);
                            dv[q].col = 0xFFFFFFFFu;
                        }
                        Buf mb;
                        if (make_buffer(mb, (VkDeviceSize)(dv.size() * sizeof(DrawVert)), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true))
                        {
                            memcpy(mb.map, dv.data(), dv.size() * sizeof(DrawVert));
                            const VkDeviceSize zero_off = 0;
                            VKT(vkCmdBindVertexBuffers)(rec.cmd, 0, 1, &mb.b, &zero_off);
                            VKT(vkCmdDraw)(rec.cmd, (uint32_t)dv.size(), 1, 0, 0);
                            c.upload_bufs.push_back(mb);
                        }
                    }
                    else
                    {
                        const uint32_t offs[2] = { ubo_block(fb.d, sizeof fb.d), ubo_block(m, sizeof m) };
                        VKT(vkCmdBindDescriptorSets)(rec.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c.pl, 0, 1, &set, 2, offs);
                        draw_fx_quad(rec, w, h);
                    }
                }
                else
                    into(out, pr->blend_off, c.targets[(size_t)si].t, fb);
                end_pass(rec);
                result = out;
            }
            made[(size_t)cmd.tex_pass] = result;
            ++g_stats.effect_passes;
        }

        // layer.mipmap: the finished texture copied into one
        // with a mip chain, made by blits, before the level above draws it
        // back. Outside any render pass, between them.
        for (size_t pi = 1; pi < passes.size(); ++pi)
        {
            if (passes[pi].depth != level || !passes[pi].mipmap || hit[pi] || made[pi] < 0)
                continue;
            if (rec.in_pass)
                end_pass(rec);
            const int src = made[pi];
            const int w   = c.targets[(size_t)src].t.w, h = c.targets[(size_t)src].t.h;
            const int dst = take_target(w, h, true);
            if (dst < 0)
                continue;
            record_mip_copy(rec.cmd, c.targets[(size_t)src].t.img, c.targets[(size_t)dst].t.img, w, h,
                            c.targets[(size_t)dst].t.levels);
            made[pi] = dst;
        }
    }

    for (size_t pi = 1; pi < passes.size(); ++pi)
    {
        if (hit[pi] || made[pi] < 0)
            continue;
        c.cache[pi].key    = key[pi];
        c.cache[pi].target = made[pi];
        c.targets[(size_t)made[pi]].held = true;
    }
    trim_targets();
}

// Starts a recording: waits for the frame before it, lets go of what it kept alive, and opens the command buffer.
bool begin_recording()
{
    Ctx& c = V();
    // The other frame's things in, this one's out to wait their turn (P9).
    if (c.spare.cmd)
    {
        std::swap(c.cmd, c.spare.cmd);
        std::swap(c.fence, c.spare.fence);
        std::swap(c.acquire, c.spare.acquire);
        std::swap(c.fence_pending, c.spare.fence_pending);
        std::swap(c.vbuf, c.spare.vbuf);
        std::swap(c.ibuf, c.spare.ibuf);
        c.frame_sets.swap(c.spare.frame_sets);
        c.upload_bufs.swap(c.spare.upload_bufs);
        c.dead.swap(c.spare.dead);
        c.slot = (c.slot + 1) % kFrames;
    }
    if (c.fence_pending)
    {
        const VkResult r = VKT(vkWaitForFences)(c.dev, 1, &c.fence, VK_TRUE, UINT64_MAX);
        c.fence_pending = false;
        if (r == VK_ERROR_DEVICE_LOST)
            return false;
    }
    for (auto& d : c.dead)
        destroy_tex(d.first, d.second);
    c.dead.clear();
    for (auto& s : c.frame_sets)
        c.free_sets.push_back(s);
    c.frame_sets.clear();
    for (Buf& b : c.upload_bufs)
        free_buffer(b);
    c.upload_bufs.clear();
    VKT(vkResetFences)(c.dev, 1, &c.fence);
    VKT(vkResetCommandBuffer)(c.cmd, 0);
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    c.ubo_cursor = c.slot * kUboBlocks;
    c.ubo_end    = c.ubo_cursor + kUboBlocks;
    c.fx_cursor  = c.slot * kFxQuads;
    c.fx_end     = c.fx_cursor + kFxQuads;
    return ok(VKT(vkBeginCommandBuffer)(c.cmd, &bi), "vkBeginCommandBuffer");
}

bool make_swapchain(int w, int h)
{
    Ctx& c = V();
    VKT(vkDeviceWaitIdle)(c.dev);
    VkSurfaceCapabilitiesKHR caps;
    if (!ok(VKT(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)(c.pd, c.surface, &caps), "surface capabilities"))
        return false;
    VkExtent2D ext = caps.currentExtent;
    if (ext.width == 0xFFFFFFFFu)
    {
        ext.width  = (uint32_t)std::max<int>((int)caps.minImageExtent.width, std::min<int>(w, (int)caps.maxImageExtent.width));
        ext.height = (uint32_t)std::max<int>((int)caps.minImageExtent.height, std::min<int>(h, (int)caps.maxImageExtent.height));
    }
    if (ext.width == 0 || ext.height == 0)
        return false;
    uint32_t count = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && count > caps.maxImageCount)
        count = caps.maxImageCount;
    VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    c.swap_can_dst = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0;
    if (c.swap_can_dst)
        usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & alpha))
        alpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;

    VkSwapchainCreateInfoKHR si{};
    si.sType            = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    si.surface          = c.surface;
    si.minImageCount    = count;
    si.imageFormat      = c.color;
    si.imageColorSpace  = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    si.imageExtent      = ext;
    si.imageArrayLayers = 1;
    si.imageUsage       = usage;
    si.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    si.preTransform     = caps.currentTransform;
    si.compositeAlpha   = alpha;
    si.presentMode      = c.present_mode;
    si.clipped          = VK_TRUE;
    si.oldSwapchain     = c.swap;
    VkSwapchainKHR fresh = VK_NULL_HANDLE;
    if (!ok(VKT(vkCreateSwapchainKHR)(c.dev, &si, nullptr, &fresh), "vkCreateSwapchainKHR"))
        return false;
    // The old one and what hung off it, now that the new one exists.
    for (VkFramebuffer f : c.swap_fbs) VKT(vkDestroyFramebuffer)(c.dev, f, nullptr);
    for (VkImageView v : c.swap_views) VKT(vkDestroyImageView)(c.dev, v, nullptr);
    for (VkSemaphore s : c.swap_done)  VKT(vkDestroySemaphore)(c.dev, s, nullptr);
    c.swap_fbs.clear();
    c.swap_views.clear();
    c.swap_done.clear();
    if (c.swap)
        VKT(vkDestroySwapchainKHR)(c.dev, c.swap, nullptr);
    c.swap        = fresh;
    c.swap_extent = ext;
    // Dirty until every view, framebuffer and semaphore exists: a failure below
    // (out of memory) must make the next frame_begin() start over rather than
    // draw with a swapchain whose lists are short.
    c.swap_dirty  = true;
    uint32_t n = 0;
    VKT(vkGetSwapchainImagesKHR)(c.dev, c.swap, &n, nullptr);
    c.swap_imgs.resize(n);
    VKT(vkGetSwapchainImagesKHR)(c.dev, c.swap, &n, c.swap_imgs.data());
    for (uint32_t i = 0; i < n; ++i)
    {
        VkImageViewCreateInfo vi{};
        vi.sType            = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image            = c.swap_imgs[i];
        vi.viewType         = VK_IMAGE_VIEW_TYPE_2D;
        vi.format           = c.color;
        vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        VkImageView v;
        if (!ok(VKT(vkCreateImageView)(c.dev, &vi, nullptr, &v), "swapchain view"))
            return false;
        c.swap_views.push_back(v);
        VkFramebufferCreateInfo fi{};
        fi.sType           = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fi.renderPass      = c.rp_present;
        fi.attachmentCount = 1;
        fi.pAttachments    = &c.swap_views.back();
        fi.width           = ext.width;
        fi.height          = ext.height;
        fi.layers          = 1;
        VkFramebuffer fb;
        if (!ok(VKT(vkCreateFramebuffer)(c.dev, &fi, nullptr, &fb), "swapchain framebuffer"))
            return false;
        c.swap_fbs.push_back(fb);
        VkSemaphoreCreateInfo smi{};
        smi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        VkSemaphore s;
        if (!ok(VKT(vkCreateSemaphore)(c.dev, &smi, nullptr, &s), "swapchain semaphore"))
            return false;
        c.swap_done.push_back(s);
    }
    c.swap_dirty = false;
    return true;
}

} // namespace

bool frame_begin(int w, int h, float r, float g, float b, float a)
{
    Ctx& c = V();
    if (!c.ready && !init())
        return false;
    if (!c.surface)
        return false;   // not a windowed Vulkan: the host should not have asked
    if (c.loss_requested)
    {
        c.loss_requested = false;
        ::dil::log_info("dil", "vulkan: simulating a lost device");
        VKT(vkDeviceWaitIdle)(c.dev);   // the device is in fact fine: let what it runs finish first
        lost();
        return false;   // the next call builds it all again
    }
    if (c.swap == VK_NULL_HANDLE || c.swap_dirty || (int)c.swap_extent.width != w || (int)c.swap_extent.height != h)
        if (!make_swapchain(w, h))
            return false;
    if (!begin_recording())
    {
        lost();
        return false;
    }
    // The previous submit has finished: its acquire semaphore is free to be waited on again.
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        const VkResult res = VKT(vkAcquireNextImageKHR)(c.dev, c.swap, 1000000000ull, c.acquire, VK_NULL_HANDLE, &c.swap_index);
        if (res == VK_SUCCESS || res == VK_SUBOPTIMAL_KHR)
        {
            if (res == VK_SUBOPTIMAL_KHR)
                c.swap_dirty = true;
            break;
        }
        if (res == VK_ERROR_OUT_OF_DATE_KHR && attempt == 0)
        {
            VKT(vkEndCommandBuffer)(c.cmd);
            if (!make_swapchain(w, h) || !begin_recording())
                return false;
            continue;
        }
        if (res == VK_ERROR_DEVICE_LOST)
        {
            lost();
            return false;
        }
        VKT(vkEndCommandBuffer)(c.cmd);
        c.fence_pending = false;
        return false;   // a timeout or a window that is going: skip this frame
    }
    // The frame's command buffer is final (the acquire retry above resets it):
    // the queued texture uploads go in first, so everything it draws sees them.
    record_pending_uploads();
    c.clear[0] = r; c.clear[1] = g; c.clear[2] = b; c.clear[3] = a;
    c.frame_open = true;
    c.submitted  = false;
    return true;
}

namespace {

// P14: the frame into the retained target -- only the damage when
// draw_shared().partial says and the target holds last frame -- then copied whole to the
// swapchain image, which is left as presenting wants it.
bool render_retained(const DrawList& dl)
{
    Ctx&      c = V();
    const int w = (int)c.swap_extent.width, h = (int)c.swap_extent.height;
    if (!c.retain_on || !c.swap_can_dst || !ensure_retained(w, h))
        return false;
    const DrawShared& sh      = draw_shared();
    const bool        partial = sh.partial && c.retain_valid;

    Screen s;
    s.fb      = c.retain_fb;
    s.img     = c.retain.img;
    s.final   = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    s.rp_load = c.rp_xfer_load;
    s.w       = w;
    s.h       = h;
    memcpy(s.clear, c.clear, sizeof s.clear);
    if (partial)
    {
        // Loaded, not cleared: what rp_xfer left it as, back to an attachment.
        barrier(c.cmd, c.retain.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        s.rp      = c.rp_xfer_load;
        s.partial = true;
        const int x0 = std::max(0, (int)floorf(sh.damage.x0)), y0 = std::max(0, (int)floorf(sh.damage.y0));
        const int x1 = std::min(w, (int)ceilf(sh.damage.x1)), y1 = std::min(h, (int)ceilf(sh.damage.y1));
        s.damage = { { x0, y0 }, { (uint32_t)std::max(0, x1 - x0), (uint32_t)std::max(0, y1 - y0) } };
    }
    else
        s.rp = c.rp_xfer;

    if (dl.indices().empty())
    {
        Recorder rec;
        rec.cmd = c.cmd;
        begin_pass(rec, s.fb, s.rp, w, h, s.clear);
        clear_damage(rec, s);   // nothing drawn is still a frame: the damage has gone
        end_pass(rec);
    }
    else
        draw_list(dl, s);

    // The whole of it to the image presented.
    VkImage dst = c.swap_imgs[c.swap_index];
    barrier(c.cmd, dst, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkImageCopy cp{};
    cp.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    cp.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    cp.extent         = { (uint32_t)w, (uint32_t)h, 1 };
    VKT(vkCmdCopyImage)(c.cmd, c.retain.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
    barrier(c.cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, 0);
    c.retain_valid    = true;
    c.present_partial = partial && s.damage.extent.width > 0 && s.damage.extent.height > 0;
    if (c.present_partial)
        c.present_rect = { s.damage.offset, s.damage.extent, 0 };
    return true;
}

} // namespace

void set_retained(bool on)
{
    Ctx& c = V();
    c.retain_on = on;
    if (!on && c.ready)
    {
        VKT(vkDeviceWaitIdle)(c.dev);
        free_retained();
    }
}

int retained_age()
{
    const Ctx& c = V();
    return c.retain_on && c.retain_valid && c.swap_can_dst ? 1 : 0;
}

void render(const DrawList& dl, int fb_w, int fb_h)
{
    run_before_render();   // the atlas's pending rows (font::flush_uploads)
    Ctx& c = V();
    if (!c.ready || fb_w <= 0 || fb_h <= 0 || !c.frame_open)
        return;
    c.present_partial = false;
    if (render_retained(dl))
        return;
    if (dl.indices().empty())
    {
        // Nothing to draw: still clear the image, which is what the frame is.
        Recorder rec;
        rec.cmd = c.cmd;
        begin_pass(rec, c.swap_fbs[c.swap_index], c.rp_present, (int)c.swap_extent.width, (int)c.swap_extent.height, c.clear);
        end_pass(rec);
        return;
    }
    Screen s;
    s.fb = c.swap_fbs[c.swap_index];
    s.rp = c.rp_present;
    s.img     = c.swap_imgs[c.swap_index];
    s.final   = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    s.rp_load = c.rp_present_load;
    s.w  = (int)c.swap_extent.width;
    s.h  = (int)c.swap_extent.height;
    memcpy(s.clear, c.clear, sizeof s.clear);
    draw_list(dl, s);
}

namespace {

bool submit_frame(bool present)
{
    Ctx& c = V();
    if (!ok(VKT(vkEndCommandBuffer)(c.cmd), "vkEndCommandBuffer"))
        return false;
    const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si{};
    si.sType                = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount   = present ? 1 : 0;
    si.pWaitSemaphores      = &c.acquire;
    si.pWaitDstStageMask    = &wait_stage;
    si.commandBufferCount   = 1;
    si.pCommandBuffers      = &c.cmd;
    si.signalSemaphoreCount = present ? 1 : 0;
    si.pSignalSemaphores    = present ? &c.swap_done[c.swap_index] : nullptr;
    const VkResult r = VKT(vkQueueSubmit)(c.q, 1, &si, c.fence);
    c.fence_pending = r == VK_SUCCESS;
    if (r == VK_ERROR_DEVICE_LOST)
        return false;
    return ok(r, "vkQueueSubmit");
}

} // namespace

bool frame_end()
{
    Ctx& c = V();
    if (!c.ready || !c.frame_open)
        return false;
    c.frame_open = false;
    if (c.loss_requested)
    {
        // Tests: what a driver reset does to the app -- the submit reports the device gone.
        c.loss_requested = false;
        VKT(vkEndCommandBuffer)(c.cmd);
        c.fence_pending = false;
        ::dil::log_info("dil", "vulkan: simulating a lost device");
        VKT(vkDeviceWaitIdle)(c.dev);   // the device is in fact fine: let what it runs finish first
        lost();
        return false;
    }
    if (!c.submitted && !submit_frame(true))
    {
        lost();
        return false;
    }
    if (c.before_present)
        c.before_present();
    VkPresentInfoKHR pi{};
    pi.sType              = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores    = &c.swap_done[c.swap_index];
    pi.swapchainCount     = 1;
    pi.pSwapchains        = &c.swap;
    pi.pImageIndices      = &c.swap_index;
    // P14: what changed, for a compositor that redraws only that (VK_KHR_incremental_present).
    VkPresentRegionKHR  region{};
    VkPresentRegionsKHR regions{};
    if (c.incremental && c.present_partial)
    {
        region.rectangleCount = 1;
        region.pRectangles    = &c.present_rect;
        regions.sType          = VK_STRUCTURE_TYPE_PRESENT_REGIONS_KHR;
        regions.swapchainCount = 1;
        regions.pRegions       = &region;
        pi.pNext               = &regions;
    }
    const VkResult r = VKT(vkQueuePresentKHR)(c.q, &pi);
    if (r == VK_ERROR_DEVICE_LOST)
    {
        lost();
        return false;
    }
    if (r == VK_SUBOPTIMAL_KHR || r == VK_ERROR_OUT_OF_DATE_KHR)
        c.swap_dirty = true;
    return r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR || r == VK_ERROR_OUT_OF_DATE_KHR;
}

namespace {

// The converted pixels of a read-back: BGRA or RGBA bytes of `fmt` into RGB rows (top first) or straight RGBA.
void unpack_px(const uint8_t* src, bool bgra, int n, uint8_t* out, bool rgb, bool unpremultiply)
{
    for (int i = 0; i < n; ++i)
    {
        uint8_t r = src[i * 4 + (bgra ? 2 : 0)], g = src[i * 4 + 1], b = src[i * 4 + (bgra ? 0 : 2)], a = src[i * 4 + 3];
        if (unpremultiply)
        {
            if (a == 0)
                r = g = b = 0;
            else
            {
                const int rr = (r * 255 + a / 2) / a, gg = (g * 255 + a / 2) / a, bb = (b * 255 + a / 2) / a;
                r = (uint8_t)(rr > 255 ? 255 : rr);
                g = (uint8_t)(gg > 255 ? 255 : gg);
                b = (uint8_t)(bb > 255 ? 255 : bb);
            }
        }
        if (rgb)
        {
            out[i * 3] = r; out[i * 3 + 1] = g; out[i * 3 + 2] = b;
        }
        else
        {
            out[i * 4] = r; out[i * 4 + 1] = g; out[i * 4 + 2] = b; out[i * 4 + 3] = a;
        }
    }
}

} // namespace

// The finished frame, read back before it is presented: the copy is recorded after the draw, the frame is submitted
// and waited for, and frame_end() then only presents.
bool frame_read_rgb(int fb_h, int x, int y, int w, int h, std::vector<uint8_t>& rgb)
{
    Ctx& c = V();
    (void)fb_h;
    if (!c.ready || !c.frame_open || w <= 0 || h <= 0)
        return false;
    const int sw = (int)c.swap_extent.width, sh = (int)c.swap_extent.height;
    if (x < 0 || y < 0 || x + w > sw || y + h > sh)
        return false;
    Buf stage;
    if (!make_buffer(stage, (VkDeviceSize)w * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true))
    {
        free_buffer(stage);
        return false;
    }
    VkImage img = c.swap_imgs[c.swap_index];
    barrier(c.cmd, img, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy r{};
    r.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    r.imageOffset      = { x, y, 0 };
    r.imageExtent      = { (uint32_t)w, (uint32_t)h, 1 };
    VKT(vkCmdCopyImageToBuffer)(c.cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stage.b, 1, &r);
    barrier(c.cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, VK_ACCESS_TRANSFER_READ_BIT, 0);
    if (!submit_frame(true))
    {
        free_buffer(stage);
        return false;
    }
    c.submitted = true;
    VKT(vkWaitForFences)(c.dev, 1, &c.fence, VK_TRUE, UINT64_MAX);
    c.fence_pending = false;
    rgb.resize((size_t)w * h * 3);
    unpack_px((const uint8_t*)stage.map, c.color == VK_FORMAT_B8G8R8A8_UNORM, w * h, rgb.data(), true, false);
    free_buffer(stage);
    return true;
}

bool render_to_rgba(const DrawList& dl, int w, int h, std::vector<uint8_t>& rgba)
{
    run_before_render();   // the atlas's pending rows (font::flush_uploads)
    Ctx& c = V();
    rgba.clear();
    if (!c.ready || w <= 0 || h <= 0)
        return false;
    if ((uint32_t)w > c.props.limits.maxImageDimension2D || (uint32_t)h > c.props.limits.maxImageDimension2D)
        return false;
    if (c.frame_open)
        return false;   // a windowed frame is being recorded: not now

    // An image of its own, drawn as the "screen" and copied to a buffer.
    Tex t;
    VkFramebuffer fb = VK_NULL_HANDLE;
    Buf out;
    bool good = make_image(t, w, h, c.color, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, false);
    if (good)
    {
        VkFramebufferCreateInfo fi{};
        fi.sType           = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fi.renderPass      = c.rp_xfer;
        fi.attachmentCount = 1;
        fi.pAttachments    = &t.view;
        fi.width           = (uint32_t)w;
        fi.height          = (uint32_t)h;
        fi.layers          = 1;
        good = ok(VKT(vkCreateFramebuffer)(c.dev, &fi, nullptr, &fb), "vkCreateFramebuffer") &&
               make_buffer(out, (VkDeviceSize)w * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true) && begin_recording();
    }
    if (good)
    {
        record_pending_uploads();
        Screen s;
        s.fb = fb;
        s.rp = c.rp_xfer;
        s.img     = t.img;
        s.final   = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        s.rp_load = c.rp_xfer_load;
        s.w  = w;
        s.h  = h;
        if (dl.indices().empty())
        {
            Recorder rec;
            rec.cmd = c.cmd;
            begin_pass(rec, fb, c.rp_xfer, w, h, s.clear);
            end_pass(rec);
        }
        else
            draw_list(dl, s);
        VkBufferImageCopy r{};
        r.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        r.imageExtent      = { (uint32_t)w, (uint32_t)h, 1 };
        VKT(vkCmdCopyImageToBuffer)(c.cmd, t.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, out.b, 1, &r);
        good = submit_frame(false);
        if (good)
        {
            VKT(vkWaitForFences)(c.dev, 1, &c.fence, VK_TRUE, UINT64_MAX);
            c.fence_pending = false;
        }
        else if (c.t.vkQueueWaitIdle)
            VKT(vkQueueWaitIdle)(c.q);
    }
    if (good)
    {
        rgba.resize((size_t)w * h * 4);
        unpack_px((const uint8_t*)out.map, c.color == VK_FORMAT_B8G8R8A8_UNORM, w * h, rgba.data(), false, true);
    }
    free_buffer(out);
    if (fb) VKT(vkDestroyFramebuffer)(c.dev, fb, nullptr);
    destroy_tex(t, VK_NULL_HANDLE);
    return good;
}

} // namespace vulkan
} // namespace gpu
} // namespace dil

#endif // DIL_HAVE_VULKAN
