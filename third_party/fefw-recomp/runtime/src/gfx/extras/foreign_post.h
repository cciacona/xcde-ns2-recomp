// SPDX-License-Identifier: GPL-3.0-or-later
// Post-present colour grading and HDR10 encode/composite pass for foreign renderers (n2den NVN-HLE).
// Runs directly inside the presented frame's command buffer using Vulkan 1.0 render passes and barriers
// so it does not require VK_KHR_dynamic_rendering or VK_KHR_synchronization2 on the foreign device.
#pragma once
#include <volk.h>

#include <cstdint>

#include "nxrt/extras.h"
#include "extras/hdr_pattern.h"

namespace nxrt::extras {

// True when the foreign swapchain carries a 10-bit PQ HDR10 surface (A2B10G10R10 or A2R10G10B10 UNORM).
bool foreign_is_hdr10(VkFormat fmt);

// Builds the runtime HdrState for a foreign renderer whose scene stays SDR/sRGB (`scene_hdr = false`)
// while its swapchain carries either SDR8 or HDR10.
HdrState resolve_foreign_hdr_state(const HdrSettings& cfg, VkFormat swapchain_format, bool display_hdr,
                                   float display_peak_nits, float display_sdr_white_nits);

// Exact 112-byte fragment push constant layout of kOutEncodeFrag in extras_shaders.inc.
struct ForeignEncodeConstants {
    float pic[4];
    float crop[4];
    float src[4];
    float p[4];
    float adj[4];
    float scn[4];
    float ui[4];
};
static_assert(sizeof(ForeignEncodeConstants) == 112, "kOutEncodeFrag expects 112-byte push constants");

ForeignEncodeConstants build_foreign_encode_push(uint32_t width, uint32_t height, bool hdr10,
                                                 float paper_white_nits, float peak_nits, float expand_ratio,
                                                 bool deband, const PictureLive& pic, const HdrPatternLive& pat);

// Exact 16-byte fragment push constant layout of kOverlayCompositeFrag in extras_shaders.inc.
struct ForeignCompositeConstants {
    float p[4];
};
static_assert(sizeof(ForeignCompositeConstants) == 16, "kOverlayCompositeFrag expects 16-byte push constants");

ForeignCompositeConstants build_foreign_composite_push(float paper_white_nits, float peak_nits);

class ForeignPost {
public:
    ForeignPost() = default;
    ~ForeignPost() { shutdown(); }
    ForeignPost(const ForeignPost&) = delete;
    ForeignPost& operator=(const ForeignPost&) = delete;

    bool init(VkPhysicalDevice physical, VkDevice device, VkFormat dst_format);
    void shutdown();

    bool initialised() const { return device_ != VK_NULL_HANDLE; }
    bool is_hdr10() const { return hdr10_; }
    VkRenderPass ui_pass() const { return ui_pass_; }
    VkFramebuffer ui_framebuffer() const { return ui_fb_; }

    // Ensures extent-dependent intermediate targets (and UI framebuffer in HDR10 mode) exist.
    bool ensure_extent(VkExtent2D extent, void (*lock_queue)(bool) = nullptr);

    // Copies/encodes `dst_image` (currently in GENERAL) back into `dst_fb` using live PictureLive,
    // HdrState, and HdrPatternLive settings. Zero-cost no-op in SDR when picture & pattern are inactive.
    void apply(VkCommandBuffer cmd, VkImage dst_image, VkFramebuffer dst_fb, VkExtent2D extent,
               void (*lock_queue)(bool) = nullptr);

    // Transitions the RGBA8 UI target to COLOR_ATTACHMENT_OPTIMAL before rendering ui_pass().
    void begin_ui(VkCommandBuffer cmd);

    // Transitions the RGBA8 UI target from COLOR_ATTACHMENT_OPTIMAL to SHADER_READ_ONLY_OPTIMAL,
    // blends it over `dst_fb` encoded at paper_white_nits/peak_nits, and leaves `dst_image` in GENERAL.
    void composite_ui(VkCommandBuffer cmd, VkImage dst_image, VkFramebuffer dst_fb, VkExtent2D extent,
                      float paper_white_nits, float peak_nits);

    static constexpr uint32_t kSetRing = 16;

private:
    bool ensure_encode_resources();
    bool ensure_composite_resources();
    uint32_t find_memory_type(uint32_t type_bits, VkMemoryPropertyFlags props) const;
    bool create_image_2d(VkExtent2D extent, VkFormat fmt, VkImageCreateFlags flags, VkImageUsageFlags usage,
                         VkImage& out_img, VkDeviceMemory& out_mem) const;
    VkImageView create_view_2d(VkImage img, VkFormat fmt) const;
    void destroy_extent_targets();

    VkPhysicalDevice physical_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkFormat dst_format_ = VK_FORMAT_UNDEFINED;
    bool hdr10_ = false;

    VkSampler linear_ = VK_NULL_HANDLE;
    VkSampler nearest_ = VK_NULL_HANDLE;
    VkShaderModule out_vs_ = VK_NULL_HANDLE;
    VkShaderModule encode_fs_ = VK_NULL_HANDLE;
    VkShaderModule comp_fs_ = VK_NULL_HANDLE;

    VkRenderPass render_pass_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout enc_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout enc_layout_ = VK_NULL_HANDLE;
    VkPipeline enc_pipe_ = VK_NULL_HANDLE;
    VkDescriptorPool enc_pool_ = VK_NULL_HANDLE;
    VkDescriptorSet enc_sets_[kSetRing] = {};
    uint32_t next_enc_ = 0;

    VkRenderPass ui_pass_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout comp_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout comp_layout_ = VK_NULL_HANDLE;
    VkPipeline comp_pipe_ = VK_NULL_HANDLE;
    VkDescriptorPool comp_pool_ = VK_NULL_HANDLE;
    VkDescriptorSet comp_sets_[kSetRing] = {};
    uint32_t next_comp_ = 0;

    VkExtent2D extent_ = {};
    VkImage copy_img_ = VK_NULL_HANDLE;
    VkDeviceMemory copy_mem_ = VK_NULL_HANDLE;
    VkImageView copy_unorm_view_ = VK_NULL_HANDLE;
    VkImageView copy_srgb_view_ = VK_NULL_HANDLE;

    VkImage ui_img_ = VK_NULL_HANDLE;
    VkDeviceMemory ui_mem_ = VK_NULL_HANDLE;
    VkImageView ui_view_ = VK_NULL_HANDLE;
    VkFramebuffer ui_fb_ = VK_NULL_HANDLE;
};

}  // namespace nxrt::extras
