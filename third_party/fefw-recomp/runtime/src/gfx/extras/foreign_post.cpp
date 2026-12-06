// SPDX-License-Identifier: GPL-3.0-or-later
// ForeignPost implementation (foreign_post.h).
#include "extras/foreign_post.h"

#include <algorithm>
#include <cstring>

#include "nxrt/log.h"
#include "extras/hdr_math.h"

namespace nxrt::extras {
namespace {

constexpr const char* kTag = "foreign_post";

#include "extras/extras_shaders.inc"

VkShaderModule make_module(VkDevice d, const uint32_t* code, size_t bytes) {
    VkShaderModuleCreateInfo mi = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = bytes;
    mi.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    if (vkCreateShaderModule(d, &mi, nullptr, &m) != VK_SUCCESS) return VK_NULL_HANDLE;
    return m;
}

void transition_general(VkCommandBuffer cmd, VkImage img, VkAccessFlags src_access, VkAccessFlags dst_access,
                        VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage) {
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void transition_layout(VkCommandBuffer cmd, VkImage img, VkImageLayout old_layout, VkImageLayout new_layout,
                       VkAccessFlags src_access, VkAccessFlags dst_access,
                       VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage) {
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = old_layout;
    b.newLayout = new_layout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

}  // namespace

bool foreign_is_hdr10(VkFormat fmt) {
    return fmt == VK_FORMAT_A2B10G10R10_UNORM_PACK32 || fmt == VK_FORMAT_A2R10G10B10_UNORM_PACK32;
}

HdrState resolve_foreign_hdr_state(const HdrSettings& cfg, VkFormat swapchain_format, bool display_hdr,
                                   float display_peak_nits, float display_sdr_white_nits) {
    HdrState hs;
    hs.scene_hdr = false;
    hs.output = foreign_is_hdr10(swapchain_format) ? OutputKind::Hdr10 : OutputKind::Sdr8;
    hs.display_hdr = display_hdr;
    hs.display_peak_nits = display_peak_nits;
    hs.display_sdr_white_nits = display_sdr_white_nits > 0.0f ? display_sdr_white_nits : 80.0f;
    hdr_resolve_levels(cfg, hs.display_hdr, hs.display_peak_nits, hs.display_sdr_white_nits,
                       &hs.paper_white_nits, &hs.peak_nits);
    hs.peak_ratio = hs.output == OutputKind::Sdr8
                        ? 1.0f
                        : peak_ratio(hs.peak_nits, hs.paper_white_nits, static_cast<float>(cfg.highlight_boost));
    return hs;
}

ForeignEncodeConstants build_foreign_encode_push(uint32_t width, uint32_t height, bool hdr10,
                                                 float paper_white_nits, float peak_nits, float expand_ratio,
                                                 bool deband, const PictureLive& pic, const HdrPatternLive& pat) {
    ForeignEncodeConstants pc = {};
    const float fw = static_cast<float>(width);
    const float fh = static_cast<float>(height);
    pc.pic[0] = 0.0f;
    pc.pic[1] = 0.0f;
    pc.pic[2] = 1.0f;
    pc.pic[3] = 1.0f;
    pc.crop[0] = 0.0f;
    pc.crop[1] = 0.0f;
    pc.crop[2] = fw;
    pc.crop[3] = fh;
    pc.src[0] = fw;
    pc.src[1] = fh;
    pc.src[2] = 0.0f;
    pc.src[3] = std::max(1.0f, expand_ratio);
    pc.p[0] = hdr10 ? 2.0f : 0.0f;
    pc.p[1] = paper_white_nits;
    pc.p[2] = peak_nits;
    pc.p[3] = pic.active ? 1.0f : 0.0f;
    if (pic.active) {
        pc.adj[0] = pic.contrast;
        pc.adj[1] = pic.saturation;
        pc.adj[2] = pic.black;
        pc.adj[3] = pic.gamma;
    } else {
        pc.adj[0] = 1.0f;
        pc.adj[1] = 1.0f;
        pc.adj[2] = 0.0f;
        pc.adj[3] = 1.0f;
    }
    pc.scn[0] = 0.0f;
    pc.scn[1] = 0.0f;
    pc.scn[2] = 1.0f;
    pc.scn[3] = 1.0f;
    pc.ui[0] = 1.0f;
    pc.ui[1] = (hdr10 && deband) ? 1.0f : 0.0f;
    pc.ui[2] = hdr10 ? static_cast<float>(pat.kind) : 0.0f;
    pc.ui[3] = pat.peak_nits > 0.0f ? pat.peak_nits : peak_nits;
    return pc;
}

ForeignCompositeConstants build_foreign_composite_push(float paper_white_nits, float peak_nits) {
    ForeignCompositeConstants pc = {};
    pc.p[0] = 2.0f;   // HDR10 ST 2084 composite
    pc.p[1] = paper_white_nits;
    pc.p[2] = peak_nits;
    pc.p[3] = 0.0f;
    return pc;
}

bool ForeignPost::init(VkPhysicalDevice physical, VkDevice device, VkFormat dst_format) {
    if (device_ == device && dst_format_ == dst_format) return true;
    shutdown();
    if (!physical || !device || dst_format == VK_FORMAT_UNDEFINED) return false;

    physical_ = physical;
    device_ = device;
    dst_format_ = dst_format;
    hdr10_ = foreign_is_hdr10(dst_format);

    auto fail = [&](const char* what) {
        NXLOG_E(kTag, "%s failed", what);
        shutdown();
        return false;
    };

    VkSamplerCreateInfo sci = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(device_, &sci, nullptr, &nearest_) != VK_SUCCESS) return fail("nearest sampler");
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    if (vkCreateSampler(device_, &sci, nullptr, &linear_) != VK_SUCCESS) return fail("linear sampler");

    out_vs_ = make_module(device_, kOutVert, sizeof kOutVert);
    encode_fs_ = make_module(device_, kOutEncodeFrag, sizeof kOutEncodeFrag);
    if (!out_vs_ || !encode_fs_) return fail("encode shader modules");

    // Render pass matching Overlay::draw_foreign's attachment so f.framebuffer can be used directly.
    VkAttachmentDescription att = {};
    att.flags = VK_ATTACHMENT_DESCRIPTION_MAY_ALIAS_BIT;
    att.format = dst_format_;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_GENERAL;
    att.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
    const VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_GENERAL};
    VkSubpassDescription sub = {};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    VkRenderPassCreateInfo rpi = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpi.attachmentCount = 1;
    rpi.pAttachments = &att;
    rpi.subpassCount = 1;
    rpi.pSubpasses = &sub;
    if (vkCreateRenderPass(device_, &rpi, nullptr, &render_pass_) != VK_SUCCESS) return fail("render pass");

    if (!ensure_encode_resources()) return fail("encode resources");
    if (hdr10_) {
        comp_fs_ = make_module(device_, kOverlayCompositeFrag, sizeof kOverlayCompositeFrag);
        if (!comp_fs_) return fail("composite fragment shader");
        if (!ensure_composite_resources()) return fail("composite resources");
    }
    return true;
}

bool ForeignPost::ensure_encode_resources() {
    VkDescriptorSetLayoutBinding b[3] = {};
    for (uint32_t i = 0; i < 3; ++i) {
        b[i].binding = i;
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo dsli = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dsli.bindingCount = 3;
    dsli.pBindings = b;
    if (vkCreateDescriptorSetLayout(device_, &dsli, nullptr, &enc_set_layout_) != VK_SUCCESS) return false;

    const VkPushConstantRange pcr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ForeignEncodeConstants)};
    VkPipelineLayoutCreateInfo pli = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &enc_set_layout_;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pcr;
    if (vkCreatePipelineLayout(device_, &pli, nullptr, &enc_layout_) != VK_SUCCESS) return false;

    const VkDescriptorPoolSize psz = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kSetRing * 3};
    VkDescriptorPoolCreateInfo dpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = kSetRing;
    dpi.poolSizeCount = 1;
    dpi.pPoolSizes = &psz;
    if (vkCreateDescriptorPool(device_, &dpi, nullptr, &enc_pool_) != VK_SUCCESS) return false;

    VkDescriptorSetLayout layouts[kSetRing];
    for (uint32_t i = 0; i < kSetRing; ++i) layouts[i] = enc_set_layout_;
    VkDescriptorSetAllocateInfo dsai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dsai.descriptorPool = enc_pool_;
    dsai.descriptorSetCount = kSetRing;
    dsai.pSetLayouts = layouts;
    if (vkAllocateDescriptorSets(device_, &dsai, enc_sets_) != VK_SUCCESS) return false;

    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = out_vs_;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = encode_fs_;
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba = {};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dyn;

    VkGraphicsPipelineCreateInfo gpi = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gpi.stageCount = 2;
    gpi.pStages = stages;
    gpi.pVertexInputState = &vi;
    gpi.pInputAssemblyState = &ia;
    gpi.pViewportState = &vp;
    gpi.pRasterizationState = &rs;
    gpi.pMultisampleState = &ms;
    gpi.pColorBlendState = &cb;
    gpi.pDynamicState = &ds;
    gpi.layout = enc_layout_;
    gpi.renderPass = render_pass_;
    return vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &gpi, nullptr, &enc_pipe_) == VK_SUCCESS;
}

bool ForeignPost::ensure_composite_resources() {
    VkAttachmentDescription att = {};
    att.format = VK_FORMAT_R8G8B8A8_UNORM;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    const VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub = {};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    VkRenderPassCreateInfo rpi = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpi.attachmentCount = 1;
    rpi.pAttachments = &att;
    rpi.subpassCount = 1;
    rpi.pSubpasses = &sub;
    if (vkCreateRenderPass(device_, &rpi, nullptr, &ui_pass_) != VK_SUCCESS) return false;

    VkDescriptorSetLayoutBinding b = {};
    b.binding = 0;
    b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b.descriptorCount = 1;
    b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dsli = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dsli.bindingCount = 1;
    dsli.pBindings = &b;
    if (vkCreateDescriptorSetLayout(device_, &dsli, nullptr, &comp_set_layout_) != VK_SUCCESS) return false;

    const VkPushConstantRange pcr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ForeignCompositeConstants)};
    VkPipelineLayoutCreateInfo pli = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &comp_set_layout_;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pcr;
    if (vkCreatePipelineLayout(device_, &pli, nullptr, &comp_layout_) != VK_SUCCESS) return false;

    const VkDescriptorPoolSize psz = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kSetRing};
    VkDescriptorPoolCreateInfo dpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = kSetRing;
    dpi.poolSizeCount = 1;
    dpi.pPoolSizes = &psz;
    if (vkCreateDescriptorPool(device_, &dpi, nullptr, &comp_pool_) != VK_SUCCESS) return false;

    VkDescriptorSetLayout layouts[kSetRing];
    for (uint32_t i = 0; i < kSetRing; ++i) layouts[i] = comp_set_layout_;
    VkDescriptorSetAllocateInfo dsai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dsai.descriptorPool = comp_pool_;
    dsai.descriptorSetCount = kSetRing;
    dsai.pSetLayouts = layouts;
    if (vkAllocateDescriptorSets(device_, &dsai, comp_sets_) != VK_SUCCESS) return false;

    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = out_vs_;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = comp_fs_;
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba = {};
    cba.blendEnable = VK_TRUE;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.alphaBlendOp = VK_BLEND_OP_ADD;
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dyn;

    VkGraphicsPipelineCreateInfo gpi = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gpi.stageCount = 2;
    gpi.pStages = stages;
    gpi.pVertexInputState = &vi;
    gpi.pInputAssemblyState = &ia;
    gpi.pViewportState = &vp;
    gpi.pRasterizationState = &rs;
    gpi.pMultisampleState = &ms;
    gpi.pColorBlendState = &cb;
    gpi.pDynamicState = &ds;
    gpi.layout = comp_layout_;
    gpi.renderPass = render_pass_;
    return vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &gpi, nullptr, &comp_pipe_) == VK_SUCCESS;
}

uint32_t ForeignPost::find_memory_type(uint32_t type_bits, VkMemoryPropertyFlags props) const {
    VkPhysicalDeviceMemoryProperties mp = {};
    vkGetPhysicalDeviceMemoryProperties(physical_, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
        if ((type_bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props) return i;
    }
    return UINT32_MAX;
}

bool ForeignPost::create_image_2d(VkExtent2D extent, VkFormat fmt, VkImageCreateFlags flags, VkImageUsageFlags usage,
                                  VkImage& out_img, VkDeviceMemory& out_mem) const {
    VkImageCreateInfo ici = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.flags = flags;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = fmt;
    ici.extent = {extent.width, extent.height, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(device_, &ici, nullptr, &out_img) != VK_SUCCESS) return false;

    VkMemoryRequirements mr = {};
    vkGetImageMemoryRequirements(device_, out_img, &mr);
    const uint32_t mt = find_memory_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mt == UINT32_MAX) {
        vkDestroyImage(device_, out_img, nullptr);
        out_img = VK_NULL_HANDLE;
        return false;
    }
    VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = mr.size;
    mai.memoryTypeIndex = mt;
    if (vkAllocateMemory(device_, &mai, nullptr, &out_mem) != VK_SUCCESS) {
        vkDestroyImage(device_, out_img, nullptr);
        out_img = VK_NULL_HANDLE;
        return false;
    }
    if (vkBindImageMemory(device_, out_img, out_mem, 0) != VK_SUCCESS) {
        vkFreeMemory(device_, out_mem, nullptr);
        vkDestroyImage(device_, out_img, nullptr);
        out_mem = VK_NULL_HANDLE;
        out_img = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

VkImageView ForeignPost::create_view_2d(VkImage img, VkFormat fmt) const {
    VkImageViewCreateInfo vci = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.image = img;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = fmt;
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView v = VK_NULL_HANDLE;
    if (vkCreateImageView(device_, &vci, nullptr, &v) != VK_SUCCESS) return VK_NULL_HANDLE;
    return v;
}

void ForeignPost::destroy_extent_targets() {
    if (!device_) return;
    if (ui_fb_) { vkDestroyFramebuffer(device_, ui_fb_, nullptr); ui_fb_ = VK_NULL_HANDLE; }
    if (ui_view_) { vkDestroyImageView(device_, ui_view_, nullptr); ui_view_ = VK_NULL_HANDLE; }
    if (ui_img_) { vkDestroyImage(device_, ui_img_, nullptr); ui_img_ = VK_NULL_HANDLE; }
    if (ui_mem_) { vkFreeMemory(device_, ui_mem_, nullptr); ui_mem_ = VK_NULL_HANDLE; }
    if (copy_srgb_view_) { vkDestroyImageView(device_, copy_srgb_view_, nullptr); copy_srgb_view_ = VK_NULL_HANDLE; }
    if (copy_unorm_view_) { vkDestroyImageView(device_, copy_unorm_view_, nullptr); copy_unorm_view_ = VK_NULL_HANDLE; }
    if (copy_img_) { vkDestroyImage(device_, copy_img_, nullptr); copy_img_ = VK_NULL_HANDLE; }
    if (copy_mem_) { vkFreeMemory(device_, copy_mem_, nullptr); copy_mem_ = VK_NULL_HANDLE; }
    extent_ = {};
}

bool ForeignPost::ensure_extent(VkExtent2D extent, void (*lock_queue)(bool)) {
    if (!device_ || !extent.width || !extent.height) return false;
    if (copy_img_ && extent_.width == extent.width && extent_.height == extent.height) return true;

    if (copy_img_ || ui_img_) {
        if (lock_queue) lock_queue(true);
        vkDeviceWaitIdle(device_);
        if (lock_queue) lock_queue(false);
        destroy_extent_targets();
    }

    if (!create_image_2d(extent, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT,
                         VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, copy_img_, copy_mem_)) {
        destroy_extent_targets();
        return false;
    }
    copy_unorm_view_ = create_view_2d(copy_img_, VK_FORMAT_R8G8B8A8_UNORM);
    copy_srgb_view_ = create_view_2d(copy_img_, VK_FORMAT_R8G8B8A8_SRGB);
    if (!copy_unorm_view_ || !copy_srgb_view_) {
        destroy_extent_targets();
        return false;
    }

    if (hdr10_) {
        if (!create_image_2d(extent, VK_FORMAT_R8G8B8A8_UNORM, 0,
                             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, ui_img_, ui_mem_)) {
            destroy_extent_targets();
            return false;
        }
        ui_view_ = create_view_2d(ui_img_, VK_FORMAT_R8G8B8A8_UNORM);
        if (!ui_view_) {
            destroy_extent_targets();
            return false;
        }
        VkFramebufferCreateInfo fbi = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fbi.renderPass = ui_pass_;
        fbi.attachmentCount = 1;
        fbi.pAttachments = &ui_view_;
        fbi.width = extent.width;
        fbi.height = extent.height;
        fbi.layers = 1;
        if (vkCreateFramebuffer(device_, &fbi, nullptr, &ui_fb_) != VK_SUCCESS) {
            destroy_extent_targets();
            return false;
        }
    }

    extent_ = extent;
    return true;
}

void ForeignPost::apply(VkCommandBuffer cmd, VkImage dst_image, VkFramebuffer dst_fb, VkExtent2D extent,
                        void (*lock_queue)(bool)) {
    if (!device_ || !cmd || !dst_image || !dst_fb || !extent.width || !extent.height) return;

    const PictureLive pic = picture_live();
    const HdrPatternLive pat = hdr_pattern();
    if (!hdr10_ && !pic.active) return;
    if (!ensure_extent(extent, lock_queue)) return;

    const HdrState hs = hdr_state();
    const HdrSettings hdr_cfg = settings().hdr;

    // Blit dst_image (GENERAL) -> copy_img_ (TRANSFER_DST_OPTIMAL).
    // Both images use non-sRGB formats, so raw encoded RGB values transfer without gamma conversion.
    transition_general(cmd, dst_image, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                       VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    transition_layout(cmd, copy_img_, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                      VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);

    VkImageBlit blit = {};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = {static_cast<int32_t>(extent.width), static_cast<int32_t>(extent.height), 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[1] = {static_cast<int32_t>(extent.width), static_cast<int32_t>(extent.height), 1};
    vkCmdBlitImage(cmd, dst_image, VK_IMAGE_LAYOUT_GENERAL, copy_img_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                   VK_FILTER_NEAREST);

    transition_layout(cmd, copy_img_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                      VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                      VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    transition_general(cmd, dst_image, VK_ACCESS_TRANSFER_READ_BIT,
                       VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);

    const VkImageView sample_view = hdr10_ ? copy_srgb_view_ : copy_unorm_view_;
    VkDescriptorSet set = enc_sets_[next_enc_];
    next_enc_ = (next_enc_ + 1) % kSetRing;
    const VkDescriptorImageInfo dii[3] = {{nearest_, sample_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                          {nearest_, sample_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                          {nearest_, sample_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkWriteDescriptorSet w[3] = {};
    for (uint32_t i = 0; i < 3; ++i) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = set;
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[i].pImageInfo = &dii[i];
    }
    vkUpdateDescriptorSets(device_, 3, w, 0, nullptr);

    const ForeignEncodeConstants pc = build_foreign_encode_push(
        extent.width, extent.height, hdr10_, hs.paper_white_nits, hs.peak_nits, hs.peak_ratio, hdr_cfg.deband, pic, pat);

    VkRenderPassBeginInfo rb = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rb.renderPass = render_pass_;
    rb.framebuffer = dst_fb;
    rb.renderArea = {{0, 0}, extent};
    vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, enc_pipe_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, enc_layout_, 0, 1, &set, 0, nullptr);
    const VkViewport vpt = {0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
    const VkRect2D scissor = {{0, 0}, extent};
    vkCmdSetViewport(cmd, 0, 1, &vpt);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdPushConstants(cmd, enc_layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);

    transition_general(cmd, dst_image, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                       VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
}

void ForeignPost::begin_ui(VkCommandBuffer cmd) {
    if (!device_ || !hdr10_ || !cmd || !ui_img_) return;
    transition_layout(cmd, ui_img_, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0,
                      VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                      VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
}

void ForeignPost::composite_ui(VkCommandBuffer cmd, VkImage dst_image, VkFramebuffer dst_fb, VkExtent2D extent,
                               float paper_white_nits, float peak_nits) {
    if (!device_ || !hdr10_ || !cmd || !dst_image || !dst_fb || !ui_img_ || !ui_view_ || !extent.width || !extent.height)
        return;

    transition_layout(cmd, ui_img_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                      VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                      VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    transition_general(cmd, dst_image, VK_ACCESS_MEMORY_WRITE_BIT,
                       VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                       VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);

    VkDescriptorSet set = comp_sets_[next_comp_];
    next_comp_ = (next_comp_ + 1) % kSetRing;
    const VkDescriptorImageInfo dii = {linear_, ui_view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &dii;
    vkUpdateDescriptorSets(device_, 1, &w, 0, nullptr);

    const ForeignCompositeConstants pc = build_foreign_composite_push(paper_white_nits, peak_nits);

    VkRenderPassBeginInfo rb = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rb.renderPass = render_pass_;
    rb.framebuffer = dst_fb;
    rb.renderArea = {{0, 0}, extent};
    vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, comp_pipe_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, comp_layout_, 0, 1, &set, 0, nullptr);
    const VkViewport vpt = {0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
    const VkRect2D scissor = {{0, 0}, extent};
    vkCmdSetViewport(cmd, 0, 1, &vpt);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdPushConstants(cmd, comp_layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);

    transition_general(cmd, dst_image, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                       VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
}

void ForeignPost::shutdown() {
    if (!device_) return;
    destroy_extent_targets();
    if (enc_pipe_) { vkDestroyPipeline(device_, enc_pipe_, nullptr); enc_pipe_ = VK_NULL_HANDLE; }
    if (enc_pool_) { vkDestroyDescriptorPool(device_, enc_pool_, nullptr); enc_pool_ = VK_NULL_HANDLE; }
    std::memset(enc_sets_, 0, sizeof enc_sets_);
    if (enc_layout_) { vkDestroyPipelineLayout(device_, enc_layout_, nullptr); enc_layout_ = VK_NULL_HANDLE; }
    if (enc_set_layout_) { vkDestroyDescriptorSetLayout(device_, enc_set_layout_, nullptr); enc_set_layout_ = VK_NULL_HANDLE; }
    if (render_pass_) { vkDestroyRenderPass(device_, render_pass_, nullptr); render_pass_ = VK_NULL_HANDLE; }

    if (comp_pipe_) { vkDestroyPipeline(device_, comp_pipe_, nullptr); comp_pipe_ = VK_NULL_HANDLE; }
    if (comp_pool_) { vkDestroyDescriptorPool(device_, comp_pool_, nullptr); comp_pool_ = VK_NULL_HANDLE; }
    std::memset(comp_sets_, 0, sizeof comp_sets_);
    if (comp_layout_) { vkDestroyPipelineLayout(device_, comp_layout_, nullptr); comp_layout_ = VK_NULL_HANDLE; }
    if (comp_set_layout_) { vkDestroyDescriptorSetLayout(device_, comp_set_layout_, nullptr); comp_set_layout_ = VK_NULL_HANDLE; }
    if (ui_pass_) { vkDestroyRenderPass(device_, ui_pass_, nullptr); ui_pass_ = VK_NULL_HANDLE; }

    if (comp_fs_) { vkDestroyShaderModule(device_, comp_fs_, nullptr); comp_fs_ = VK_NULL_HANDLE; }
    if (encode_fs_) { vkDestroyShaderModule(device_, encode_fs_, nullptr); encode_fs_ = VK_NULL_HANDLE; }
    if (out_vs_) { vkDestroyShaderModule(device_, out_vs_, nullptr); out_vs_ = VK_NULL_HANDLE; }
    if (linear_) { vkDestroySampler(device_, linear_, nullptr); linear_ = VK_NULL_HANDLE; }
    if (nearest_) { vkDestroySampler(device_, nearest_, nullptr); nearest_ = VK_NULL_HANDLE; }

    dst_format_ = VK_FORMAT_UNDEFINED;
    hdr10_ = false;
    device_ = VK_NULL_HANDLE;
    physical_ = VK_NULL_HANDLE;
}

}  // namespace nxrt::extras
