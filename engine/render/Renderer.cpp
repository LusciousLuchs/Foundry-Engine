#include "render/Renderer.hpp"
#include "rhi/vulkan/shaders/lit.vert.spv.h"
#include "rhi/vulkan/shaders/lit.frag.spv.h"
#include "rhi/vulkan/shaders/ui.vert.spv.h"
#include "rhi/vulkan/shaders/ui.frag.spv.h"
#include "rhi/vulkan/shaders/shadow.vert.spv.h"
#include "rhi/vulkan/shaders/sprite.vert.spv.h"
#include "rhi/vulkan/shaders/sprite.frag.spv.h"
#include "rhi/vulkan/shaders/lit_inst.vert.spv.h"
#include "rhi/vulkan/shaders/shadow_inst.vert.spv.h"
#include "rhi/vulkan/shaders/sky.vert.spv.h"
#include "rhi/vulkan/shaders/sky.frag.spv.h"
#include "compat/raymath.hpp"
#include "core/Profile.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace foundry::render {
using namespace rhi::vk;

#include "render/PortedShaders.inc"

static constexpr uint32_t kShadowRes = 2048;          // one shadow tile (fixed sphere, or each cascade)
static constexpr VkDeviceSize kVertBytes = 40u << 20, kUboBytes = 8u << 20, kInstBytes = 16u << 20;
static constexpr uint32_t kInstStride = 72;   // mat4 + RGBA8 colour + RGBA8 material
static constexpr int kClX = 16, kClY = 9, kClZ = 24, kClusters = kClX * kClY * kClZ;
static constexpr uint32_t kClusterIndices = 1u << 18;   // light references across all clusters
static constexpr VkDeviceSize kClusterBytes = VkDeviceSize(kClusters * 2 + kClusterIndices) * 4;
static constexpr int kClusterMinLights = 17;            // fewer lights: every pixel loops over all of them

static double nowSeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// 4x4 inverse (works for either storage order).
static bool invert4(const float m[16], float o[16]) {
    float inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (std::fabs(det) < 1e-30f) return false;
    det = 1.0f / det;
    for (int i = 0; i < 16; ++i) o[i] = inv[i] * det;
    return true;
}

// Column-major matrix times (x, y, z, 1).
static void xform4(const float m[16], float x, float y, float z, float o[4]) {
    for (int i = 0; i < 4; ++i) o[i] = m[i] * x + m[4 + i] * y + m[8 + i] * z + m[12 + i];
}
static constexpr uint32_t kDynRange = 4096;        // largest uniform block a custom shader may use
static constexpr uint32_t kMaxTextures = 2048;

static uint64_t fnv1a(const char* s) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (; s && *s; ++s) { h ^= uint8_t(*s); h *= 0x100000001b3ull; }
    return h;
}

const PortedShader* findPortedShader(const char* vs, const char* fs) {
    uint64_t hv = fnv1a(vs), hf = fnv1a(fs);
    for (const PortedShader& p : kPortedShaders)
        if (p.vsHash == hv && p.fsHash == hf) return &p;
    return nullptr;
}

const PortedShader* findPortedShaderByName(const char* name) {
    for (const PortedShader& p : kPortedShaders) if (!std::strcmp(p.name, name)) return &p;
    return nullptr;
}

// GL clip space -> Vulkan: y flipped, z from [-w,w] to [0,w]. (out = Conv * in, GLSL column-major.)
static void clipFix(const float a[16], float o[16]) {
    for (int c = 0; c < 4; ++c) {
        float x = a[4 * c], y = a[4 * c + 1], z = a[4 * c + 2], w = a[4 * c + 3];
        o[4 * c] = x; o[4 * c + 1] = -y; o[4 * c + 2] = 0.5f * z + 0.5f * w; o[4 * c + 3] = w;
    }
}

// Render-target passes keep GL orientation (row 0 = bottom): only the depth range changes.
static void clipFixRT(const float a[16], float o[16]) {
    for (int c = 0; c < 4; ++c) {
        float x = a[4 * c], y = a[4 * c + 1], z = a[4 * c + 2], w = a[4 * c + 3];
        o[4 * c] = x; o[4 * c + 1] = y; o[4 * c + 2] = 0.5f * z + 0.5f * w; o[4 * c + 3] = w;
    }
}

static VkShaderModule makeModule(const Context& c, const uint32_t* code, size_t bytes) {
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = bytes; ci.pCode = code;
    VkShaderModule m = nullptr;
    c.fn().vkCreateShaderModule(c.device(), &ci, nullptr, &m);
    return m;
}

// ------------------------------------------------------------------------------------- init
bool Renderer::init(platform::Window& win) {
    win_ = &win;
    if (!ctx_.init(win.nativeHandle(), win.nativeInstance(), uint32_t(win.width()), uint32_t(win.height()))) return false;
    const Fns& f = ctx_.fn();
    VkDevice dev = ctx_.device();
    maxVerts_ = uint32_t(kVertBytes / sizeof(Vertex));
    maxInst_ = uint32_t(kInstBytes / kInstStride);
    uboSize_ = uint32_t(kUboBytes);

    // descriptor layouts / pools
    VkDescriptorSetLayoutBinding lb[4] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = 4; dl.pBindings = lb;
    if (f.vkCreateDescriptorSetLayout(dev, &dl, nullptr, &lightLayout_) != VK_SUCCESS) return false;
    VkDescriptorSetLayoutBinding db{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1,
                                    VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    dl.bindingCount = 1; dl.pBindings = &db;
    if (f.vkCreateDescriptorSetLayout(dev, &dl, nullptr, &dynLayout_) != VK_SUCCESS) return false;
    VkDescriptorSetLayoutBinding tb{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    dl.pBindings = &tb;
    if (f.vkCreateDescriptorSetLayout(dev, &dl, nullptr, &texLayout_) != VK_SUCCESS) return false;

    auto makePool = [&](VkDescriptorPool& pool, VkDescriptorType t1, uint32_t n1, VkDescriptorType t2, uint32_t n2, uint32_t maxSets) {
        VkDescriptorPoolSize ps[2] = {{t1, n1}, {t2, n2}};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dp.maxSets = maxSets; dp.poolSizeCount = n2 ? 2 : 1; dp.pPoolSizes = ps;
        return f.vkCreateDescriptorPool(dev, &dp, nullptr, &pool) == VK_SUCCESS;
    };
    {
        VkDescriptorPoolSize ps[3] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kFramesInFlight},
                                      {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * kFramesInFlight}};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dp.maxSets = kFramesInFlight; dp.poolSizeCount = 3; dp.pPoolSizes = ps;
        if (f.vkCreateDescriptorPool(dev, &dp, nullptr, &lightPool_) != VK_SUCCESS) return false;
    }
    if (!makePool(dynPool_, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, kFramesInFlight, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 0, kFramesInFlight) ||
        !makePool(texPool_, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxTextures, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 0, kMaxTextures)) return false;

    // shadow sampler (the atlas image is created below, once the descriptor sets exist)
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR; sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    sci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    sci.compareEnable = VK_TRUE; sci.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    if (f.vkCreateSampler(dev, &sci, nullptr, &shadowSampler_) != VK_SUCCESS) return false;

    for (auto& r : res_) {
        if (!ctx_.createBuffer(kVertBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, r.verts) ||
            !ctx_.createBuffer(kUboBytes + kDynRange, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, r.ubo) ||
            !ctx_.createBuffer(sizeof(FrameUBO), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, r.lights) ||
            !ctx_.createBuffer(sizeof points_, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, r.points) ||
            !ctx_.createBuffer(kClusterBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, r.clusters) ||
            !ctx_.createBuffer(kInstBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, r.inst)) return false;
        std::memset(r.clusters.mapped, 0, size_t(kClusterBytes));
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = lightPool_; ai.descriptorSetCount = 1; ai.pSetLayouts = &lightLayout_;
        if (f.vkAllocateDescriptorSets(dev, &ai, &r.lightSet) != VK_SUCCESS) return false;
        ai.descriptorPool = dynPool_; ai.pSetLayouts = &dynLayout_;
        if (f.vkAllocateDescriptorSets(dev, &ai, &r.dynSet) != VK_SUCCESS) return false;
        VkDescriptorBufferInfo lbi{r.lights.buffer, 0, sizeof(FrameUBO)}, dbi{r.ubo.buffer, 0, kDynRange};
        VkDescriptorBufferInfo pbi{r.points.buffer, 0, sizeof points_}, cbi{r.clusters.buffer, 0, kClusterBytes};
        VkWriteDescriptorSet w[4]{};
        w[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, r.lightSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &lbi, nullptr};
        w[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, r.dynSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, nullptr, &dbi, nullptr};
        w[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, r.lightSet, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &pbi, nullptr};
        w[3] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, r.lightSet, 3, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &cbi, nullptr};
        f.vkUpdateDescriptorSets(dev, 4, w, 0, nullptr);
    }
    if (!ensureShadowAtlas(kShadowRes)) return false;
    if (!createPipelineLayouts()) return false;

    // built-in white 1x1 texture = id 1 (raylib's default texture)
    const uint8_t white[4] = {255, 255, 255, 255};
    if (createTexture(1, 1, white, false) != 1) return false;

    setSun(-0.45f, -1.0f, -0.35f, 1.0f, 0.95f, 0.85f, 1.6f);
    const float sky[3] = {0.16f, 0.21f, 0.32f}, gnd[3] = {0.06f, 0.05f, 0.05f};
    setAmbient(sky, gnd);
    setDefaultMaterial(0.6f, 0.0f);
    {   // a clear-day sky (off until setSky turns it on)
        const float z[3] = {0.10f, 0.22f, 0.55f}, h[3] = {0.55f, 0.65f, 0.80f}, g2[3] = {0.18f, 0.17f, 0.16f};
        setSky(false, z, h, g2);
    }
    setFog(0);
    startTime_ = nowSeconds();
    std::printf("renderer: %s\n", ctx_.deviceName());
    return true;
}

bool Renderer::createPipelineLayouts() {
    const Fns& f = ctx_.fn();
    VkDevice dev = ctx_.device();
    mods_[0] = makeModule(ctx_, lit_vert_spv, sizeof lit_vert_spv);
    mods_[1] = makeModule(ctx_, lit_frag_spv, sizeof lit_frag_spv);
    mods_[2] = makeModule(ctx_, ui_vert_spv, sizeof ui_vert_spv);
    mods_[3] = makeModule(ctx_, ui_frag_spv, sizeof ui_frag_spv);
    mods_[4] = makeModule(ctx_, shadow_vert_spv, sizeof shadow_vert_spv);
    mods_[5] = makeModule(ctx_, sprite_vert_spv, sizeof sprite_vert_spv);
    mods_[6] = makeModule(ctx_, sprite_frag_spv, sizeof sprite_frag_spv);
    mods_[7] = makeModule(ctx_, lit_inst_vert_spv, sizeof lit_inst_vert_spv);
    mods_[8] = makeModule(ctx_, shadow_inst_vert_spv, sizeof shadow_inst_vert_spv);
    mods_[9] = makeModule(ctx_, sky_vert_spv, sizeof sky_vert_spv);
    mods_[10] = makeModule(ctx_, sky_frag_spv, sizeof sky_frag_spv);

    VkPushConstantRange litPc{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 96};
    VkPipelineLayoutCreateInfo l{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    VkDescriptorSetLayout litSets[2] = {lightLayout_, texLayout_};
    l.setLayoutCount = 2; l.pSetLayouts = litSets; l.pushConstantRangeCount = 1; l.pPushConstantRanges = &litPc;
    if (f.vkCreatePipelineLayout(dev, &l, nullptr, &litLayout_) != VK_SUCCESS) return false;
    VkPushConstantRange uiPc{VK_SHADER_STAGE_VERTEX_BIT, 0, 16};
    VkPipelineLayoutCreateInfo l2{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    l2.pushConstantRangeCount = 1; l2.pPushConstantRanges = &uiPc;
    if (f.vkCreatePipelineLayout(dev, &l2, nullptr, &uiLayout_) != VK_SUCCESS) return false;
    VkDescriptorSetLayout cs[2] = {dynLayout_, texLayout_};
    VkPipelineLayoutCreateInfo l3{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    l3.setLayoutCount = 2; l3.pSetLayouts = cs;
    if (f.vkCreatePipelineLayout(dev, &l3, nullptr, &customLayout_) != VK_SUCCESS) return false;
    VkPushConstantRange spPc{VK_SHADER_STAGE_VERTEX_BIT, 0, 12};
    VkPipelineLayoutCreateInfo l5{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    l5.setLayoutCount = 1; l5.pSetLayouts = &texLayout_; l5.pushConstantRangeCount = 1; l5.pPushConstantRanges = &spPc;
    if (f.vkCreatePipelineLayout(dev, &l5, nullptr, &spriteLayout_) != VK_SUCCESS) return false;
    VkPushConstantRange shPc{VK_SHADER_STAGE_VERTEX_BIT, 0, 64};
    VkPipelineLayoutCreateInfo l4{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    l4.pushConstantRangeCount = 1; l4.pPushConstantRanges = &shPc;
    if (f.vkCreatePipelineLayout(dev, &l4, nullptr, &shadowLayout_) != VK_SUCCESS) return false;

    // depth-only pipelines for the sun shadow map (plain and instanced)
    auto makeShadow = [&](VkShaderModule mod, bool inst, VkPipeline& p) -> bool {
        VkPipelineShaderStageCreateInfo st{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, mod, "main", nullptr};
        VkVertexInputBindingDescription bd[2] = {{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX}, {1, kInstStride, VK_VERTEX_INPUT_RATE_INSTANCE}};
        VkVertexInputAttributeDescription at[5] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
            {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0}, {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16}, {6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32}, {7, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 48}};
        VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vin.vertexBindingDescriptionCount = inst ? 2 : 1; vin.pVertexBindingDescriptions = bd; vin.vertexAttributeDescriptionCount = inst ? 5 : 1; vin.pVertexAttributeDescriptions = at;
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = 1; vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.lineWidth = 1.0f;
        rs.depthBiasEnable = VK_TRUE; rs.depthBiasConstantFactor = 1.5f; rs.depthBiasSlopeFactor = 2.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = ds.depthWriteEnable = VK_TRUE; ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dsy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dsy.dynamicStateCount = 2; dsy.pDynamicStates = dyn;
        VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        ri.depthAttachmentFormat = kDepthFormat;
        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.pNext = &ri; gp.stageCount = 1; gp.pStages = &st; gp.pVertexInputState = &vin; gp.pInputAssemblyState = &ia;
        gp.pViewportState = &vp; gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
        gp.pColorBlendState = &cb; gp.pDynamicState = &dsy; gp.layout = shadowLayout_;
        return f.vkCreateGraphicsPipelines(dev, nullptr, 1, &gp, nullptr, &p) == VK_SUCCESS;
    };
    if (!makeShadow(mods_[4], false, shadowPipe_) || !makeShadow(mods_[8], true, shadowInstPipe_)) return false;
    return true;
}

// ------------------------------------------------------------------------------------- pipelines
VkPipeline Renderer::getPipeline(const Cmd& c) {
    // Bit fields: kind 0-3, topo 4, blend 5-6, depth test 7, depth write 8, cull 9, offscreen 10, MSAA 11, shader 12+.
    uint64_t key = uint64_t(c.kind & 15) | uint64_t(c.topo) << 4 | uint64_t(c.st.blend) << 5 | uint64_t(c.st.depthTest) << 7 |
                   uint64_t(c.st.depthWrite) << 8 | uint64_t(c.st.cullBack && (c.kind == kCustom || c.kind == kInst)) << 9 |
                   uint64_t(c.pass != 0) << 10 | uint64_t(c.pass == 0 && ctx_.samples() > 1) << 11 | uint64_t(uint32_t(c.shader)) << 12;
    auto it = pipes_.find(key);
    if (it != pipes_.end()) return it->second;
    VkPipeline p = buildPipeline(c);
    pipes_[key] = p;
    return p;
}

VkPipeline Renderer::buildPipeline(const Cmd& c) {
    const Fns& f = ctx_.fn();
    VkShaderModule vs, fs; VkPipelineLayout layout;
    if (c.kind == kLit) { vs = mods_[0]; fs = mods_[1]; layout = litLayout_; }
    else if (c.kind == kInst) { vs = mods_[7]; fs = mods_[1]; layout = litLayout_; }
    else if (c.kind == kSky) { vs = mods_[9]; fs = mods_[10]; layout = litLayout_; }
    else if (c.kind == kUi) { vs = mods_[2]; fs = mods_[3]; layout = uiLayout_; }
    else if (c.kind == kSprite) { vs = mods_[5]; fs = mods_[6]; layout = spriteLayout_; }
    else { const Shader& s = shaders_[size_t(c.shader - 1)]; vs = s.vs; fs = s.fs; layout = customLayout_; }

    VkPipelineShaderStageCreateInfo st[2]{};
    st[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr};
    st[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr};
    VkVertexInputBindingDescription bd[2] = {{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX}, {1, kInstStride, VK_VERTEX_INPUT_RATE_INSTANCE}};
    VkVertexInputAttributeDescription at[10] = {
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32_SFLOAT, 12},
        {2, 0, VK_FORMAT_R32G32B32_SFLOAT, 20}, {3, 0, VK_FORMAT_R8G8B8A8_UNORM, 32},
        {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0}, {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16},
        {6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32}, {7, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 48}, {8, 1, VK_FORMAT_R8G8B8A8_UNORM, 64},
        {9, 1, VK_FORMAT_R8G8B8A8_UNORM, 68}};
    const bool inst = c.kind == kInst;
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vin.vertexBindingDescriptionCount = c.kind == kSky ? 0 : inst ? 2 : 1; vin.pVertexBindingDescriptions = bd;
    vin.vertexAttributeDescriptionCount = c.kind == kSky ? 0 : inst ? 10 : 4; vin.pVertexAttributeDescriptions = at;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = c.topo == Topo::Lines ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.lineWidth = 1.0f;
    rs.cullMode = ((c.kind == kCustom || c.kind == kInst) && c.st.cullBack) ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    // The y flip in clipFix keeps on-screen orientation (raylib's CCW front faces stay CCW). Render-target passes
    // skip the flip, so the same triangles look clockwise in framebuffer space.
    rs.frontFace = c.pass ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = (c.pass == 0 && ctx_.samples() > 1) ? VK_SAMPLE_COUNT_4_BIT : VK_SAMPLE_COUNT_1_BIT;   // only the window pass is multisampled
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = c.st.depthTest; ds.depthWriteEnable = c.st.depthWrite; ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = 0xF;
    switch (c.st.blend) {
        case Blend::Off: break;
        case Blend::Alpha:
            cba.blendEnable = VK_TRUE; cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; break;
        case Blend::Additive:
            cba.blendEnable = VK_TRUE; cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE; break;
        case Blend::Multiplied:
            cba.blendEnable = VK_TRUE; cba.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR; cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_DST_ALPHA; cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; break;
    }
    cba.colorBlendOp = cba.alphaBlendOp = VK_BLEND_OP_ADD;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1; cb.pAttachments = &cba;
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dsy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dsy.dynamicStateCount = 2; dsy.pDynamicStates = dyn;
    VkFormat color = c.pass ? VK_FORMAT_R8G8B8A8_UNORM : ctx_.colorFormat();
    VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1; ri.pColorAttachmentFormats = &color; ri.depthAttachmentFormat = kDepthFormat;
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.pNext = &ri; gp.stageCount = 2; gp.pStages = st; gp.pVertexInputState = &vin; gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vp; gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cb; gp.pDynamicState = &dsy; gp.layout = layout;
    VkPipeline p = nullptr;
    if (f.vkCreateGraphicsPipelines(ctx_.device(), nullptr, 1, &gp, nullptr, &p) != VK_SUCCESS) {
        std::fprintf(stderr, "renderer: pipeline creation failed\n");
        return nullptr;
    }
    return p;
}

// ------------------------------------------------------------------------------------- shutdown
void Renderer::shutdown() {
    if (!ctx_.device()) return;
    const Fns& f = ctx_.fn();
    VkDevice dev = ctx_.device();
    f.vkDeviceWaitIdle(dev);
    for (auto& m : meshes_) for (auto& b : m.buf) ctx_.destroyBuffer(b);
    for (auto& d : dead_) { for (auto& b : d) ctx_.destroyBuffer(b); d.clear(); }
    meshes_.clear();
    for (auto& r : res_) { ctx_.destroyBuffer(r.verts); ctx_.destroyBuffer(r.ubo); ctx_.destroyBuffer(r.lights); ctx_.destroyBuffer(r.inst);
                       ctx_.destroyBuffer(r.points); ctx_.destroyBuffer(r.clusters); }
    for (auto& kv : pipes_) if (kv.second) f.vkDestroyPipeline(dev, kv.second, nullptr);
    pipes_.clear();
    if (shadowPipe_) f.vkDestroyPipeline(dev, shadowPipe_, nullptr);
    if (shadowInstPipe_) f.vkDestroyPipeline(dev, shadowInstPipe_, nullptr);
    for (VkPipelineLayout l : {litLayout_, uiLayout_, customLayout_, shadowLayout_, spriteLayout_}) if (l) f.vkDestroyPipelineLayout(dev, l, nullptr);
    for (auto m : mods_) if (m) f.vkDestroyShaderModule(dev, m, nullptr);
    for (auto& s : shaders_) { if (s.vs) f.vkDestroyShaderModule(dev, s.vs, nullptr); if (s.fs) f.vkDestroyShaderModule(dev, s.fs, nullptr); }
    for (auto& t : textures_) { if (t.sampler) f.vkDestroySampler(dev, t.sampler, nullptr); if (!t.external) ctx_.destroyImage(t.img); }
    for (auto& t : targets_) { ctx_.destroyImage(t.color); ctx_.destroyImage(t.depth); }
    targets_.clear();
    if (shadowSampler_) f.vkDestroySampler(dev, shadowSampler_, nullptr);
    ctx_.destroyImage(shadow_);
    shadowRes_ = 0;
    for (VkDescriptorPool p : {lightPool_, dynPool_, texPool_}) if (p) f.vkDestroyDescriptorPool(dev, p, nullptr);
    for (VkDescriptorSetLayout l : {lightLayout_, dynLayout_, texLayout_}) if (l) f.vkDestroyDescriptorSetLayout(dev, l, nullptr);
    shaders_.clear(); textures_.clear();
    litLayout_ = uiLayout_ = customLayout_ = shadowLayout_ = spriteLayout_ = nullptr; shadowPipe_ = nullptr; shadowInstPipe_ = nullptr; shadowSampler_ = nullptr;
    lightPool_ = dynPool_ = texPool_ = nullptr; lightLayout_ = dynLayout_ = texLayout_ = nullptr;
    for (auto& m : mods_) m = nullptr;
    ctx_.shutdown();
}

// ------------------------------------------------------------------------------------- shaders
int Renderer::createShader(const PortedShader& p) {
    if (p.blockSize > kDynRange) { std::fprintf(stderr, "shader %s: uniform block too large\n", p.name); return 0; }
    const Fns& f = ctx_.fn();
    Shader s;
    s.src = &p;
    s.vs = makeModule(ctx_, p.vs, p.vsBytes);
    s.fs = makeModule(ctx_, p.fs, p.fsBytes);
    if (!s.vs || !s.fs) return 0;
    s.block.assign(p.blockSize ? p.blockSize : 16, 0);
    for (int i = 0; i < p.nUniforms; ++i) {
        const ShaderUniformInfo& u = p.uniforms[i];
        int off = int(u.offset);
        if (!std::strcmp(u.name, "mvp")) s.offMvp = off;
        else if (!std::strcmp(u.name, "matModel")) s.offModel = off;
        else if (!std::strcmp(u.name, "matNormal")) s.offNormal = off;
        else if (!std::strcmp(u.name, "matView")) s.offView = off;
        else if (!std::strcmp(u.name, "matProjection")) s.offProj = off;
        else if (!std::strcmp(u.name, "colDiffuse")) s.offDiffuse = off;
        else if (!std::strcmp(u.name, "_screen")) s.offScreen = off;
    }
    (void)f;
    shaders_.push_back(std::move(s));
    return int(shaders_.size());
}

void Renderer::destroyShader(int id) {
    if (id < 1 || size_t(id) > shaders_.size()) return;
    const Fns& f = ctx_.fn();
    Shader& s = shaders_[size_t(id - 1)];
    ctx_.fn().vkDeviceWaitIdle(ctx_.device());
    if (s.vs) f.vkDestroyShaderModule(ctx_.device(), s.vs, nullptr);
    if (s.fs) f.vkDestroyShaderModule(ctx_.device(), s.fs, nullptr);
    s.vs = s.fs = nullptr; s.src = nullptr;   // slot stays (ids are stable); pipelines for it are leaked until shutdown
}

uint8_t* Renderer::shaderBlock(int id) {
    return (id < 1 || size_t(id) > shaders_.size()) ? nullptr : shaders_[size_t(id - 1)].block.data();
}
int Renderer::uniformIndex(int id, const char* name) const {
    if (id < 1 || size_t(id) > shaders_.size() || !shaders_[size_t(id - 1)].src) return -1;
    const PortedShader* p = shaders_[size_t(id - 1)].src;
    for (int i = 0; i < p->nUniforms; ++i) if (!std::strcmp(p->uniforms[i].name, name)) return i;
    return -1;
}
const ShaderUniformInfo* Renderer::uniformInfo(int id, int index) const {
    if (id < 1 || size_t(id) > shaders_.size() || !shaders_[size_t(id - 1)].src) return nullptr;
    const PortedShader* p = shaders_[size_t(id - 1)].src;
    return (index < 0 || index >= p->nUniforms) ? nullptr : &p->uniforms[index];
}

// ------------------------------------------------------------------------------------- textures
bool Renderer::makeSampler(Texture& t) {
    const Fns& f = ctx_.fn();
    if (t.sampler) f.vkDestroySampler(ctx_.device(), t.sampler, nullptr);
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    bool point = t.filter == 0;
    sci.magFilter = sci.minFilter = point ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    sci.mipmapMode = t.filter >= 2 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    static const VkSamplerAddressMode wraps[4] = {VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                                  VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT, VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE};
    sci.addressModeU = sci.addressModeV = sci.addressModeW = wraps[t.wrap & 3];
    sci.maxLod = t.useMips ? float(t.mips - 1) : 0.0f;
    if (f.vkCreateSampler(ctx_.device(), &sci, nullptr, &t.sampler) != VK_SUCCESS) return false;
    VkDescriptorImageInfo ii{t.sampler, t.img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = t.set; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &ii;
    f.vkUpdateDescriptorSets(ctx_.device(), 1, &w, 0, nullptr);
    return true;
}

int Renderer::createTexture(int w, int h, const void* rgba, bool mipmaps) {
    if (w < 1 || h < 1 || textures_.size() >= kMaxTextures) return 0;
    const Fns& f = ctx_.fn();
    uint32_t mips = 1;
    { int m = std::max(w, h); while (m > 1) { m >>= 1; ++mips; } }   // the chain always exists; sampling it is opt-in (as in raylib)
    Texture t;
    t.w = w; t.h = h; t.mips = int(mips); t.filter = 1; t.useMips = mipmaps;
    if (!ctx_.createColorImage(uint32_t(w), uint32_t(h), mips, t.img)) return 0;
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = texPool_; ai.descriptorSetCount = 1; ai.pSetLayouts = &texLayout_;
    if (f.vkAllocateDescriptorSets(ctx_.device(), &ai, &t.set) != VK_SUCCESS) return 0;

    Buffer stage;
    VkDeviceSize bytes = VkDeviceSize(w) * VkDeviceSize(h) * 4;
    if (!ctx_.createBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, stage)) return 0;
    if (rgba) std::memcpy(stage.mapped, rgba, size_t(bytes)); else std::memset(stage.mapped, 0, size_t(bytes));
    constexpr VkPipelineStageFlags2 kXfer = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    ctx_.submitOneTime([&](VkCommandBuffer cmd) {
        ctx_.imageBarrier(cmd, t.img.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                          kXfer, 0, kXfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_ASPECT_COLOR_BIT, 0, mips);
        VkBufferImageCopy c{};
        c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        c.imageExtent = {uint32_t(w), uint32_t(h), 1};
        f.vkCmdCopyBufferToImage(cmd, stage.buffer, t.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        int32_t mw = w, mh = h;
        for (uint32_t i = 1; i < mips; ++i) {
            ctx_.imageBarrier(cmd, t.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                              kXfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, kXfer, VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_ASPECT_COLOR_BIT, i - 1, 1);
            VkImageBlit b{};
            b.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i - 1, 0, 1};
            b.srcOffsets[1] = {mw, mh, 1};
            int32_t nw = std::max(1, mw / 2), nh = std::max(1, mh / 2);
            b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1};
            b.dstOffsets[1] = {nw, nh, 1};
            f.vkCmdBlitImage(cmd, t.img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_LINEAR);
            mw = nw; mh = nh;
        }
        if (mips > 1)
            ctx_.imageBarrier(cmd, t.img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                              kXfer, VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                              VK_IMAGE_ASPECT_COLOR_BIT, 0, mips - 1);
        ctx_.imageBarrier(cmd, t.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          kXfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT, mips - 1, 1);
    });
    ctx_.destroyBuffer(stage);
    if (!makeSampler(t)) return 0;
    t.used = true;
    textures_.push_back(t);
    return int(textures_.size());
}

void Renderer::updateTexture(int id, int x, int y, int w, int h, const void* pixels, int pitch) {
    if (id < 1 || size_t(id) > textures_.size() || !textures_[size_t(id - 1)].used || w < 1 || h < 1 || !pixels) return;
    Texture& t = textures_[size_t(id - 1)];
    if (x < 0 || y < 0 || x + w > t.w || y + h > t.h) return;
    Buffer stage;
    if (!ctx_.createBuffer(VkDeviceSize(w) * VkDeviceSize(h) * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, stage)) return;
    for (int r = 0; r < h; ++r) std::memcpy(static_cast<uint8_t*>(stage.mapped) + size_t(r) * size_t(w) * 4, static_cast<const uint8_t*>(pixels) + size_t(r) * size_t(pitch), size_t(w) * 4);
    const Fns& f = ctx_.fn();
    ctx_.submitOneTime([&](VkCommandBuffer cmd) {
        ctx_.imageBarrier(cmd, t.img.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
        VkBufferImageCopy c{};
        c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        c.imageOffset = {x, y, 0}; c.imageExtent = {uint32_t(w), uint32_t(h), 1};
        f.vkCmdCopyBufferToImage(cmd, stage.buffer, t.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        ctx_.imageBarrier(cmd, t.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                          VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    });
    ctx_.destroyBuffer(stage);
}

void Renderer::destroyTexture(int id) {
    if (id <= 1 || size_t(id) > textures_.size() || !textures_[size_t(id - 1)].used) return;
    Texture& t = textures_[size_t(id - 1)];
    ctx_.fn().vkDeviceWaitIdle(ctx_.device());
    if (t.sampler) ctx_.fn().vkDestroySampler(ctx_.device(), t.sampler, nullptr);
    if (!t.external) ctx_.destroyImage(t.img);
    t.sampler = nullptr; t.used = false;
}
void Renderer::generateMipmaps(int id) {
    if (id < 1 || size_t(id) > textures_.size() || !textures_[size_t(id - 1)].used) return;
    ctx_.fn().vkDeviceWaitIdle(ctx_.device());
    textures_[size_t(id - 1)].useMips = true; makeSampler(textures_[size_t(id - 1)]);
}
void Renderer::setTextureFilter(int id, int filter) {
    if (id < 1 || size_t(id) > textures_.size() || !textures_[size_t(id - 1)].used) return;
    ctx_.fn().vkDeviceWaitIdle(ctx_.device());
    textures_[size_t(id - 1)].filter = filter; makeSampler(textures_[size_t(id - 1)]);
}
void Renderer::setTextureWrap(int id, int wrap) {
    if (id < 1 || size_t(id) > textures_.size() || !textures_[size_t(id - 1)].used) return;
    ctx_.fn().vkDeviceWaitIdle(ctx_.device());
    textures_[size_t(id - 1)].wrap = wrap; makeSampler(textures_[size_t(id - 1)]);
}

// ------------------------------------------------------------------------------------- frame
bool Renderer::beginFrame(float r, float g, float b, float a) {
    if (win_->consumeResized() && !win_->minimized()) ctx_.resize(uint32_t(win_->width()), uint32_t(win_->height()));
    if (win_->minimized()) return false;
    if (!ctx_.beginFrame(frame_)) { ctx_.resize(uint32_t(win_->width()), uint32_t(win_->height())); return false; }
    slot_ = ctx_.frameIndex();
    for (auto& b : dead_[slot_]) ctx_.destroyBuffer(b);   // this slot's previous frames have finished
    dead_[slot_].clear();
    passes_.assign(1, Pass{});
    curPass_ = 0;
    setClear(r, g, b, a);
    nVerts_ = 0; nInst_ = 0; uboUsed_ = 0; nPoint_ = 0; mainSeg_ = -1;
    cmds_.clear(); segs_.clear(); curSeg_ = -1; overlay_ = false; inFrame_ = true;
    st_ = State{};
    return true;
}

void Renderer::setMsaa(bool on) {
    if ((ctx_.samples() > 1) == on) return;
    ctx_.fn().vkDeviceWaitIdle(ctx_.device());
    for (auto& kv : pipes_) if (kv.second) ctx_.fn().vkDestroyPipeline(ctx_.device(), kv.second, nullptr);
    pipes_.clear();
    ctx_.setSamples(on ? 4 : 1);
}

void Renderer::requestScreenshot(const std::string& path) {
    if (inFrame_) { shotPath_ = path; return; }
    std::vector<uint8_t> px; uint32_t w = 0, h = 0;
    if (!ctx_.captureLastPresented(px, w, h)) { std::fprintf(stderr, "screenshot: nothing has been presented yet\n"); return; }
    bool ok = writer_ ? writer_(path, px.data(), int(w), int(h)) : false;
    if (!writer_) if (FILE* o = std::fopen(path.c_str(), "wb")) {
        std::fprintf(o, "P6\n%u %u\n255\n", w, h);
        for (size_t i = 0; i < px.size(); i += 4) std::fwrite(&px[i], 1, 3, o);
        std::fclose(o); ok = true;
    }
    if (ok) std::printf("screenshot: %s (%ux%u)\n", path.c_str(), w, h);
}

void Renderer::setClear(float r, float g, float b, float a) {
    if (passes_.empty()) return;
    Pass& p = passes_[size_t(curPass_)];
    p.clear[0] = r; p.clear[1] = g; p.clear[2] = b; p.clear[3] = a; p.clearSet = true;
}
int Renderer::targetWidth() const {
    if (curPass_ > 0 && size_t(curPass_) < passes_.size()) return targets_[size_t(passes_[size_t(curPass_)].target - 1)].w;
    return int(frame_.extent.width);
}
int Renderer::targetHeight() const {
    if (curPass_ > 0 && size_t(curPass_) < passes_.size()) return targets_[size_t(passes_[size_t(curPass_)].target - 1)].h;
    return int(frame_.extent.height);
}

Renderer::State Renderer::drawState() const {
    State s = st_;
    if (overlay_) { s.depthTest = false; s.depthWrite = false; }
    return s;
}

bool Renderer::sameBatch(const Cmd& a, const Cmd& b) const {
    return a.kind == b.kind && a.kind != kCustom && a.kind != kInst && a.texture == b.texture && a.topo == b.topo && a.segment == b.segment && a.overlay == b.overlay && a.pass == b.pass &&
           a.st.vpOn == b.st.vpOn && (!a.st.vpOn || !std::memcmp(a.st.vp, b.st.vp, sizeof a.st.vp)) &&
           a.st.depthTest == b.st.depthTest && a.st.depthWrite == b.st.depthWrite && a.st.blend == b.st.blend &&
           a.st.scissorOn == b.st.scissorOn && (!a.st.scissorOn || (!std::memcmp(a.st.sc, b.st.sc, sizeof a.st.sc))) &&
           a.first + a.count == b.first && !std::memcmp(a.mat, b.mat, sizeof a.mat);
}

void Renderer::pushCmd(const Cmd& c) {
    if (!cmds_.empty() && sameBatch(cmds_.back(), c)) { cmds_.back().count += c.count; return; }
    cmds_.push_back(c);
}

Vertex* Renderer::reserve(uint32_t n) {
    if (nVerts_ + n > maxVerts_) { dropped_ += n; return nullptr; }
    Vertex* p = static_cast<Vertex*>(res_[slot_].verts.mapped) + nVerts_;
    return p;
}

void Renderer::begin3D(const float vp[16], float cx, float cy, float cz, bool overlay) {
    if (!inFrame_) return;
    std::vector<float> s(20);
    std::memcpy(s.data(), vp, 64);
    s[16] = cx; s[17] = cy; s[18] = cz; s[19] = curPass_ ? -1.0f : 1.0f;   // w < 0: no y flip (render target)
    segs_.push_back(std::move(s));
    curSeg_ = int(segs_.size()) - 1;
    if (mainSeg_ < 0 && curPass_ == 0 && !overlay) mainSeg_ = curSeg_;
    overlay_ = overlay;
    st_.depthTest = true;          // like raylib's BeginMode3D
}
void Renderer::end3D() { overlay_ = false; curSeg_ = -1; st_.depthTest = false; }

void Renderer::tri(const Vertex& a, const Vertex& b, const Vertex& c) {
    if (!inFrame_ || curSeg_ < 0) return;
    Vertex* p = reserve(3);
    if (!p) return;
    p[0] = a; p[1] = b; p[2] = c;
    Cmd cmd{}; cmd.kind = kLit; cmd.topo = Topo::Triangles; cmd.st = drawState(); cmd.overlay = overlay_;
    cmd.segment = curSeg_; cmd.first = nVerts_; cmd.count = 3; cmd.pass = uint8_t(curPass_);
    cmd.texture = litTex_;
    std::memcpy(cmd.mat, mat_, sizeof mat_);
    nVerts_ += 3; pushCmd(cmd);
}

void Renderer::drawMeshInstanced(int mesh, const float* models, const uint8_t* colors, uint32_t count, const uint8_t* materials) {
    if (!inFrame_ || curSeg_ < 0 || count == 0 || mesh <= 0 || size_t(mesh) > meshes_.size() || !meshes_[size_t(mesh - 1)].used) return;
    GpuMesh& m = meshes_[size_t(mesh - 1)];
    if (m.dynamic && m.dirty[slot_]) {
        std::memcpy(m.buf[slot_].mapped, m.cpu.data(), m.cpu.size() * sizeof(Vertex));
        m.dirty[slot_] = false;
    }
    if (nInst_ + count > maxInst_) { dropped_ += (nInst_ + count - maxInst_) * m.count; count = maxInst_ - nInst_; if (!count) return; }
    uint8_t* dst = static_cast<uint8_t*>(res_[slot_].inst.mapped) + size_t(nInst_) * kInstStride;
    static const uint8_t white[4] = {255, 255, 255, 255}, noMat[4] = {0, 0, 0, 0};
    for (uint32_t i = 0; i < count; ++i, dst += kInstStride) {
        std::memcpy(dst, models + size_t(i) * 16, 64);
        std::memcpy(dst + 64, colors ? colors + size_t(i) * 4 : white, 4);
        std::memcpy(dst + 68, materials ? materials + size_t(i) * 4 : noMat, 4);
    }
    Cmd c{}; c.kind = kInst; c.topo = Topo::Triangles; c.st = drawState(); c.overlay = overlay_;
    c.segment = curSeg_; c.mesh = mesh; c.first = nInst_; c.count = count; c.pass = uint8_t(curPass_); c.texture = litTex_;
    std::memcpy(c.mat, mat_, sizeof mat_);
    nInst_ += count;
    cmds_.push_back(c);
}

void Renderer::line(const Vertex& a, const Vertex& b) {
    if (!inFrame_ || curSeg_ < 0) return;
    Vertex* p = reserve(2);
    if (!p) return;
    p[0] = a; p[1] = b;
    p[0].nx = p[0].ny = p[0].nz = p[1].nx = p[1].ny = p[1].nz = 0;   // unlit
    Cmd cmd{}; cmd.kind = kLit; cmd.topo = Topo::Lines; cmd.st = drawState(); cmd.overlay = overlay_;
    cmd.segment = curSeg_; cmd.first = nVerts_; cmd.count = 2; cmd.pass = uint8_t(curPass_);
    cmd.texture = 1;
    nVerts_ += 2; pushCmd(cmd);
}

void Renderer::tri2D(const Vertex2D& a, const Vertex2D& b, const Vertex2D& c) {
    if (!inFrame_) return;
    Vertex* p = reserve(3);
    if (!p) return;
    const Vertex2D* in[3] = {&a, &b, &c};
    for (int i = 0; i < 3; ++i) {
        float x = in[i]->x, y = in[i]->y;
        if (xf2On_) { float nx = xf2_[0] * x + xf2_[2] * y + xf2_[4]; y = xf2_[1] * x + xf2_[3] * y + xf2_[5]; x = nx; }
        p[i] = {x, y, 0, 0, 0, 0, 0, 0, in[i]->r, in[i]->g, in[i]->b, in[i]->a};
    }
    Cmd cmd{}; cmd.kind = kUi; cmd.topo = Topo::Triangles; cmd.st = st_;
    cmd.st.depthTest = cmd.st.depthWrite = false; cmd.pass = uint8_t(curPass_);
    cmd.first = nVerts_; cmd.count = 3;
    nVerts_ += 3; pushCmd(cmd);
}

uint32_t Renderer::snapshotUniforms(int shader, const StdUniforms& u) {
    Shader& s = shaders_[size_t(shader - 1)];
    const uint32_t align = std::max(ctx_.uboAlign(), 16u);
    const uint32_t slice = (uint32_t(s.block.size()) + align - 1) / align * align;
    if (uboUsed_ + slice > uboSize_) return ~0u;
    uint8_t* dst = static_cast<uint8_t*>(res_[slot_].ubo.mapped) + uboUsed_;
    std::memcpy(dst, s.block.data(), s.block.size());
    float conv[16];
    auto put = [&](int off, const void* src, size_t bytes) { if (off >= 0) std::memcpy(dst + off, src, bytes); };
    if (curPass_) clipFixRT(u.mvp, conv); else clipFix(u.mvp, conv);
    put(s.offMvp, conv, 64);
    put(s.offModel, u.model, 64); put(s.offNormal, u.normal, 64);
    put(s.offView, u.view, 64); put(s.offProj, u.proj, 64);
    put(s.offDiffuse, u.diffuse, 16);
    float screen[2] = {float(targetWidth()), float(targetHeight())};
    put(s.offScreen, screen, 8);
    uint32_t off = uboUsed_;
    uboUsed_ += slice;
    return off;
}

void Renderer::sprite(const float xy[8], const float uv[8], const uint8_t c[4], int texture) {
    if (!inFrame_) return;
    Vertex* p = reserve(6);
    if (!p) return;
    Vertex q[4];
    for (int i = 0; i < 4; ++i) {
        float x = xy[i * 2], y = xy[i * 2 + 1];
        if (xf2On_) { float nx = xf2_[0] * x + xf2_[2] * y + xf2_[4]; y = xf2_[1] * x + xf2_[3] * y + xf2_[5]; x = nx; }
        q[i] = {x, y, 0, uv[i * 2], uv[i * 2 + 1], 0, 0, 1, c[0], c[1], c[2], c[3]};
    }
    p[0] = q[0]; p[1] = q[1]; p[2] = q[2]; p[3] = q[0]; p[4] = q[2]; p[5] = q[3];
    Cmd cmd{}; cmd.kind = kSprite; cmd.topo = Topo::Triangles; cmd.st = st_;
    cmd.st.depthTest = cmd.st.depthWrite = false; cmd.pass = uint8_t(curPass_);
    cmd.texture = texture > 0 ? texture : 1;
    cmd.first = nVerts_; cmd.count = 6;
    nVerts_ += 6; pushCmd(cmd);
}

void Renderer::drawCustom(int shader, const Vertex* v, uint32_t n, Topo topo, const StdUniforms& u, int texture) {
    if (!inFrame_ || shader < 1 || size_t(shader) > shaders_.size() || !shaders_[size_t(shader - 1)].src || n == 0) return;
    if (nVerts_ + n > maxVerts_) { dropped_ += n; return; }
    uint32_t off = snapshotUniforms(shader, u);
    if (off == ~0u) { dropped_ += n; return; }
    std::memcpy(static_cast<Vertex*>(res_[slot_].verts.mapped) + nVerts_, v, size_t(n) * sizeof(Vertex));
    Cmd c{}; c.kind = kCustom; c.topo = topo; c.st = st_; c.shader = shader; c.texture = texture > 0 ? texture : 1;
    c.first = nVerts_; c.count = n; c.uboOffset = off; c.pass = uint8_t(curPass_);
    nVerts_ += n;
    cmds_.push_back(c);
}

// ------------------------------------------------------------------------------------- render targets
int Renderer::createRenderTarget(int w, int h, int* textureId) {
    if (w < 1 || h < 1 || textures_.size() >= kMaxTextures) return 0;
    const Fns& f = ctx_.fn();
    Target t;
    t.w = w; t.h = h;
    if (!ctx_.createColorImage(uint32_t(w), uint32_t(h), 1, t.color)) return 0;
    if (!ctx_.createDepthImage(uint32_t(w), uint32_t(h), t.depth)) return 0;
    // colour image becomes a sampled texture (owned by the target)
    Texture tex;
    tex.img = t.color; tex.w = w; tex.h = h; tex.mips = 1; tex.filter = 1; tex.wrap = 1; tex.external = true;
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = texPool_; ai.descriptorSetCount = 1; ai.pSetLayouts = &texLayout_;
    if (f.vkAllocateDescriptorSets(ctx_.device(), &ai, &tex.set) != VK_SUCCESS) return 0;
    if (!makeSampler(tex)) return 0;
    tex.used = true;
    textures_.push_back(tex);
    t.texture = int(textures_.size());
    // start defined: cleared to transparent black and readable
    ctx_.submitOneTime([&](VkCommandBuffer cmd) {
        ctx_.imageBarrier(cmd, t.color.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                          VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        VkClearColorValue z{};
        VkImageSubresourceRange r{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        f.vkCmdClearColorImage(cmd, t.color.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &z, 1, &r);
        ctx_.imageBarrier(cmd, t.color.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                          VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });
    t.used = true;
    if (textureId) *textureId = t.texture;
    for (size_t i = 0; i < targets_.size(); ++i)
        if (!targets_[i].used) { targets_[i] = t; return int(i) + 1; }
    targets_.push_back(t);
    return int(targets_.size());
}

void Renderer::destroyRenderTarget(int id) {
    if (id < 1 || size_t(id) > targets_.size() || !targets_[size_t(id - 1)].used) return;
    Target& t = targets_[size_t(id - 1)];
    ctx_.fn().vkDeviceWaitIdle(ctx_.device());
    if (t.texture) {
        Texture& tx = textures_[size_t(t.texture - 1)];
        if (tx.sampler) ctx_.fn().vkDestroySampler(ctx_.device(), tx.sampler, nullptr);
        tx.sampler = nullptr; tx.used = false;
    }
    ctx_.destroyImage(t.color); ctx_.destroyImage(t.depth);
    t = Target{};
}

void Renderer::beginTarget(int id) {
    if (!inFrame_ || id < 1 || size_t(id) > targets_.size() || !targets_[size_t(id - 1)].used || passes_.size() >= 250) return;
    Pass p; p.target = id;
    passes_.push_back(p);
    curPass_ = int(passes_.size()) - 1;
    st_ = State{};            // each target starts from default state, like a fresh render context
    curSeg_ = -1; overlay_ = false;
}
void Renderer::endTarget() {
    if (curPass_ == 0) return;
    curPass_ = 0;
    st_ = State{};
    curSeg_ = -1; overlay_ = false;
}

// ------------------------------------------------------------------------------------- GPU meshes
int Renderer::createMesh(const Vertex* v, uint32_t n, bool dynamic) {
    if (!n) return 0;
    GpuMesh m;
    m.count = n; m.dynamic = dynamic; m.used = true;
    if (dynamic) {
        m.cpu.assign(v, v + n);
        for (int i = 0; i < kFramesInFlight; ++i) {
            if (!ctx_.createBuffer(VkDeviceSize(n) * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, m.buf[i])) return 0;
            std::memcpy(m.buf[i].mapped, v, size_t(n) * sizeof(Vertex));
        }
    } else if (!ctx_.createDeviceBuffer(v, VkDeviceSize(n) * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, m.buf[0])) return 0;
    // reuse a freed slot if there is one
    for (size_t i = 0; i < meshes_.size(); ++i)
        if (!meshes_[i].used) { meshes_[i] = std::move(m); return int(i) + 1; }
    meshes_.push_back(std::move(m));
    return int(meshes_.size());
}

void Renderer::updateMeshAttribute(int id, int attrib, const void* data, size_t bytes, size_t byteOffset) {
    if (id < 1 || size_t(id) > meshes_.size() || !meshes_[size_t(id - 1)].used || !data) return;
    GpuMesh& m = meshes_[size_t(id - 1)];
    if (!m.dynamic) return;   // static meshes are immutable (upload with dynamic=true to update)
    size_t elem = attrib == 0 || attrib == 2 ? 12 : attrib == 1 ? 8 : attrib == 3 ? 4 : 0;
    if (!elem) return;
    size_t first = byteOffset / elem, n = std::min(bytes / elem, m.cpu.size() > first ? m.cpu.size() - first : 0);
    const uint8_t* src = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; ++i) {
        Vertex& d = m.cpu[first + i];
        const uint8_t* e = src + i * elem;
        if (attrib == 0) std::memcpy(&d.x, e, 12);
        else if (attrib == 1) std::memcpy(&d.u, e, 8);
        else if (attrib == 2) std::memcpy(&d.nx, e, 12);
        else std::memcpy(&d.r, e, 4);
    }
    for (bool& d : m.dirty) d = true;
}

void Renderer::destroyMesh(int id) {
    if (id < 1 || size_t(id) > meshes_.size() || !meshes_[size_t(id - 1)].used) return;
    GpuMesh& m = meshes_[size_t(id - 1)];
    for (auto& b : m.buf) if (b.buffer) dead_[slot_].push_back(b);   // the GPU may still be reading them
    m = GpuMesh{};
}

void Renderer::drawCustomMesh(int shader, int mesh, Topo topo, const StdUniforms& u, int texture) {
    if (!inFrame_ || shader < 1 || size_t(shader) > shaders_.size() || !shaders_[size_t(shader - 1)].src) return;
    if (mesh < 1 || size_t(mesh) > meshes_.size() || !meshes_[size_t(mesh - 1)].used) return;
    GpuMesh& m = meshes_[size_t(mesh - 1)];
    if (m.dynamic && m.dirty[slot_]) {   // refresh this frame slot's copy (its previous use has retired)
        std::memcpy(m.buf[slot_].mapped, m.cpu.data(), m.cpu.size() * sizeof(Vertex));
        m.dirty[slot_] = false;
    }
    uint32_t off = snapshotUniforms(shader, u);
    if (off == ~0u) { dropped_ += m.count; return; }
    Cmd c{}; c.kind = kCustom; c.topo = topo; c.st = st_; c.shader = shader; c.texture = texture > 0 ? texture : 1;
    c.mesh = mesh; c.first = 0; c.count = m.count; c.uboOffset = off; c.pass = uint8_t(curPass_);
    cmds_.push_back(c);
}

void Renderer::setSun(float dx, float dy, float dz, float r, float g, float b, float k) {
    float l = std::sqrt(dx * dx + dy * dy + dz * dz); if (l == 0) l = 1;
    FrameUBO& U = frame_u_;
    U.sunDir[0] = dx / l; U.sunDir[1] = dy / l; U.sunDir[2] = dz / l; U.sunDir[3] = 0;
    U.sunColor[0] = r * k; U.sunColor[1] = g * k; U.sunColor[2] = b * k; U.sunColor[3] = 0;
}
void Renderer::setAmbient(const float sky[3], const float gnd[3]) {
    for (int i = 0; i < 3; ++i) { frame_u_.ambSky[i] = sky[i]; frame_u_.ambGround[i] = gnd[i]; }
}
bool Renderer::addPointLight(float x, float y, float z, float range, float r, float g, float b, float k) {
    if (nPoint_ >= kMaxPointLights || range <= 0) return false;
    float* p = points_[nPoint_++];
    p[0] = x; p[1] = y; p[2] = z; p[3] = range; p[4] = r; p[5] = g; p[6] = b; p[7] = k;
    return true;
}
void Renderer::setSky(bool on, const float zenith[3], const float horizon[3], const float ground[3], float exponent, float sunDiscDeg) {
    FrameUBO& U = frame_u_;
    for (int i = 0; i < 3; ++i) { U.skyZenith[i] = zenith[i]; U.skyHorizon[i] = horizon[i]; U.skyGround[i] = ground[i]; }
    U.skyZenith[3] = exponent > 0 ? exponent : 0.5f;
    U.skyHorizon[3] = std::cos(std::max(sunDiscDeg, 0.01f) * 3.14159265f / 180.0f);
    U.skyGround[3] = on ? 1.0f : 0.0f;
}

// The shadow atlas: kShadowRes for the fixed sphere, 2x2 tiles of kShadowRes for cascades.
bool Renderer::ensureShadowAtlas(uint32_t res) {
    if (res == shadowRes_ && shadow_.image) return true;
    const Fns& f = ctx_.fn();
    if (shadow_.image) { f.vkDeviceWaitIdle(ctx_.device()); ctx_.destroyImage(shadow_); }
    if (!ctx_.createDepthImage(res, res, shadow_)) { shadowRes_ = 0; return false; }
    shadowRes_ = res;
    for (auto& r : res_) {
        VkDescriptorImageInfo ii{shadowSampler_, shadow_.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, r.lightSet, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii, nullptr, nullptr};
        f.vkUpdateDescriptorSets(ctx_.device(), 1, &w, 0, nullptr);
    }
    return true;
}

// Sun view-projections (GL convention, column-major) for the fixed sphere or the cascades of the main camera.
void Renderer::fitShadows(float lvp[4][16]) {
    FrameUBO& U = frame_u_;
    const float fx = U.sunDir[0], fy = U.sunDir[1], fz = U.sunDir[2];
    float ux = 0, uy = 1, uz = 0;
    if (std::fabs(fy) > 0.98f) { ux = 1; uy = 0; }
    float rx = fy * uz - fz * uy, ry = fz * ux - fx * uz, rz = fx * uy - fy * ux;   // right = forward x up
    { float l = std::sqrt(rx * rx + ry * ry + rz * rz); rx /= l; ry /= l; rz /= l; }
    ux = ry * fz - rz * fy; uy = rz * fx - rx * fz; uz = rx * fy - ry * fx;           // up = right x forward
    auto build = [&](float* M, float cx, float cy, float R, float dmin, float dmax) {
        float k = 2.0f / (dmax - dmin);
        M[0] = rx / R; M[4] = ry / R; M[8] = rz / R;  M[12] = -cx / R;
        M[1] = ux / R; M[5] = uy / R; M[9] = uz / R;  M[13] = -cy / R;
        M[2] = fx * k; M[6] = fy * k; M[10] = fz * k; M[14] = -dmin * k - 1.0f;
        M[3] = 0; M[7] = 0; M[11] = 0; M[15] = 1;
    };
    auto fixedSphere = [&]() {
        const float* c = shadowC_;
        const float R = shadowR_, cz = fx * c[0] + fy * c[1] + fz * c[2];
        build(lvp[0], rx * c[0] + ry * c[1] + rz * c[2], ux * c[0] + uy * c[1] + uz * c[2], R, cz - 2 * R + 0.1f, cz + 2 * R);
        U.cascadeTile[0][0] = 0; U.cascadeTile[0][1] = 0; U.cascadeTile[0][2] = 1; U.cascadeTile[0][3] = 2 * R / float(kShadowRes);
        U.counts[1] = 1;
    };
    float inv[16];
    if (cascades_ < 2 || mainSeg_ < 0 || !invert4(segs_[size_t(mainSeg_)].data(), inv)) { fixedSphere(); return; }
    const float* cam = segs_[size_t(mainSeg_)].data() + 16;
    float nc[4][3], fc[4][3], ncen[3] = {0, 0, 0}, fcen[3] = {0, 0, 0};
    for (int i = 0; i < 4; ++i) {
        float x = (i & 1) ? 1.0f : -1.0f, y = (i & 2) ? 1.0f : -1.0f, o[4];
        xform4(inv, x, y, -1, o);
        for (int k = 0; k < 3; ++k) { nc[i][k] = o[k] / o[3]; ncen[k] += nc[i][k] * 0.25f; }
        xform4(inv, x, y, 1, o);
        for (int k = 0; k < 3; ++k) { fc[i][k] = o[k] / o[3]; fcen[k] += fc[i][k] * 0.25f; }
    }
    float fw[3] = {fcen[0] - ncen[0], fcen[1] - ncen[1], fcen[2] - ncen[2]};
    { float l = std::sqrt(fw[0] * fw[0] + fw[1] * fw[1] + fw[2] * fw[2]); if (l < 1e-6f) { fixedSphere(); return; } for (float& v : fw) v /= l; }
    const float n = (ncen[0] - cam[0]) * fw[0] + (ncen[1] - cam[1]) * fw[1] + (ncen[2] - cam[2]) * fw[2];
    const float zFar = (fcen[0] - cam[0]) * fw[0] + (fcen[1] - cam[1]) * fw[1] + (fcen[2] - cam[2]) * fw[2];
    const float maxD = std::min(cascadeDist_, zFar);
    if (!(zFar > n) || maxD <= n) { fixedSphere(); return; }
    const int N = cascades_;
    float split[5];
    split[0] = n;
    for (int i = 1; i <= N; ++i) {
        float t = float(i) / float(N), nl = std::max(n, 0.05f);
        split[i] = 0.7f * nl * std::pow(maxD / nl, t) + 0.3f * (n + (maxD - n) * t);
    }
    split[N] = maxD;
    const float tileRes = float(kShadowRes);
    for (int c = 0; c < N; ++c) {
        float pts[8][3], cen[3] = {0, 0, 0};
        for (int e = 0; e < 2; ++e) {
            float t = (split[c + e] - n) / (zFar - n);
            for (int i = 0; i < 4; ++i)
                for (int k = 0; k < 3; ++k) { pts[e * 4 + i][k] = nc[i][k] + (fc[i][k] - nc[i][k]) * t; cen[k] += pts[e * 4 + i][k] / 8.0f; }
        }
        float R = 0;
        for (auto& p : pts) R = std::max(R, std::sqrt((p[0] - cen[0]) * (p[0] - cen[0]) + (p[1] - cen[1]) * (p[1] - cen[1]) + (p[2] - cen[2]) * (p[2] - cen[2])));
        R = std::ceil(R * 4.0f) / 4.0f;   // steadier size while the camera turns
        const float texel = 2 * R / tileRes;
        float cx = rx * cen[0] + ry * cen[1] + rz * cen[2], cy = ux * cen[0] + uy * cen[1] + uz * cen[2];
        const float cz = fx * cen[0] + fy * cen[1] + fz * cen[2];
        cx = std::floor(cx / texel) * texel; cy = std::floor(cy / texel) * texel;   // texel snapping: no shimmer when moving
        build(lvp[c], cx, cy, R, cz - R - std::max(2 * R, 60.0f), cz + R);
        U.cascadeTile[c][0] = float(c & 1) * 0.5f; U.cascadeTile[c][1] = float(c >> 1) * 0.5f; U.cascadeTile[c][2] = 0.5f; U.cascadeTile[c][3] = texel;
    }
    U.counts[1] = float(N);
}

// Assigns point lights to a 16 x 9 x 24 froxel grid of the main camera (exponential depth slices).
void Renderer::buildClusters(FrameRes& R) {
    FOUNDRY_ZONE("render.clusters");
    FrameUBO& U = frame_u_;
    clustered_ = false;
    U.counts[3] = 0;
    if (nPoint_ < kClusterMinLights || mainSeg_ < 0) return;
    const float* vp = segs_[size_t(mainSeg_)].data();
    const float* cam = vp + 16;
    float inv[16];
    if (!invert4(vp, inv)) return;
    float o[4], nc[3], fc[3];
    xform4(inv, 0, 0, -1, o); for (int k = 0; k < 3; ++k) nc[k] = o[k] / o[3];
    xform4(inv, 0, 0, 1, o);  for (int k = 0; k < 3; ++k) fc[k] = o[k] / o[3];
    float fw[3] = {fc[0] - nc[0], fc[1] - nc[1], fc[2] - nc[2]};
    { float l = std::sqrt(fw[0] * fw[0] + fw[1] * fw[1] + fw[2] * fw[2]); if (l < 1e-6f) return; for (float& v : fw) v /= l; }
    const float zn = std::max((nc[0] - cam[0]) * fw[0] + (nc[1] - cam[1]) * fw[1] + (nc[2] - cam[2]) * fw[2], 0.01f);
    const float zf = (fc[0] - cam[0]) * fw[0] + (fc[1] - cam[1]) * fw[1] + (fc[2] - cam[2]) * fw[2];
    if (!(zf > zn * 1.01f)) return;
    const float lnRange = std::log(zf / zn);
    auto slice = [&](float z) { return std::clamp(int(std::log(z / zn) / lnRange * kClZ), 0, kClZ - 1); };

    struct Range { int x0, x1, y0, y1, z0, z1; };
    static thread_local std::vector<Range> ranges;
    ranges.assign(size_t(nPoint_), Range{0, -1, 0, -1, 0, -1});
    clusterTmp_.assign(kClusters, 0);
    for (int i = 0; i < nPoint_; ++i) {
        const float* p = points_[i];
        const float r = p[3];
        const float d = (p[0] - cam[0]) * fw[0] + (p[1] - cam[1]) * fw[1] + (p[2] - cam[2]) * fw[2];
        const float z0 = std::max(d - r, zn), z1 = std::min(d + r, zf);
        if (z0 > z1) continue;
        float mnx = 1e30f, mxx = -1e30f, mny = 1e30f, mxy = -1e30f;
        bool behind = false;
        for (int c = 0; c < 8 && !behind; ++c) {
            xform4(vp, p[0] + ((c & 1) ? r : -r), p[1] + ((c & 2) ? r : -r), p[2] + ((c & 4) ? r : -r), o);
            if (o[3] <= 1e-4f) { behind = true; break; }
            float x = o[0] / o[3], y = o[1] / o[3];
            mnx = std::min(mnx, x); mxx = std::max(mxx, x); mny = std::min(mny, y); mxy = std::max(mxy, y);
        }
        if (behind) { mnx = mny = -1; mxx = mxy = 1; }
        if (mnx > 1 || mxx < -1 || mny > 1 || mxy < -1) continue;
        Range& g = ranges[size_t(i)];
        g.x0 = std::clamp(int((mnx * 0.5f + 0.5f) * kClX), 0, kClX - 1); g.x1 = std::clamp(int((mxx * 0.5f + 0.5f) * kClX), 0, kClX - 1);
        g.y0 = std::clamp(int((0.5f - 0.5f * mxy) * kClY), 0, kClY - 1); g.y1 = std::clamp(int((0.5f - 0.5f * mny) * kClY), 0, kClY - 1);   // screen rows: top = 0
        g.z0 = slice(z0); g.z1 = slice(z1);
        for (int z = g.z0; z <= g.z1; ++z)
            for (int y = g.y0; y <= g.y1; ++y)
                for (int x = g.x0; x <= g.x1; ++x) ++clusterTmp_[size_t((z * kClY + y) * kClX + x)];
    }
    uint32_t* out = static_cast<uint32_t*>(R.clusters.mapped);
    uint32_t next = kClusters * 2;
    const uint32_t cap = kClusters * 2 + kClusterIndices;
    for (int c = 0; c < kClusters; ++c) {
        uint32_t n = std::min(clusterTmp_[size_t(c)], cap - next);
        out[c * 2] = next; out[c * 2 + 1] = 0;
        clusterTmp_[size_t(c)] = n;
        next += n;
    }
    for (int i = 0; i < nPoint_; ++i) {
        const Range& g = ranges[size_t(i)];
        for (int z = g.z0; z <= g.z1; ++z)
            for (int y = g.y0; y <= g.y1; ++y)
                for (int x = g.x0; x <= g.x1; ++x) {
                    const int c = (z * kClY + y) * kClX + x;
                    if (out[c * 2 + 1] < clusterTmp_[size_t(c)]) out[out[c * 2] + out[c * 2 + 1]++] = uint32_t(i);
                }
    }
    U.cluster[0] = kClX; U.cluster[1] = kClY; U.cluster[2] = kClZ; U.cluster[3] = lnRange;
    U.clusterCam[0] = zn; U.clusterCam[1] = zf; U.clusterCam[2] = 1.0f / float(frame_.extent.width); U.clusterCam[3] = 1.0f / float(frame_.extent.height);
    for (int k = 0; k < 3; ++k) { U.clusterFwd[k] = fw[k]; U.clusterPos[k] = cam[k]; }
    U.counts[3] = 1;
    clustered_ = true;
}

void Renderer::endFrame() {
    if (!inFrame_) return;
    FOUNDRY_ZONE("render.endFrame");
    const Fns& f = ctx_.fn();
    VkCommandBuffer cmd = frame_.cmd;
    FrameRes& R = res_[slot_];

    // ---- lights, clusters, sun shadow atlas ----
    {
        FrameUBO& U = frame_u_;
        U.counts[0] = float(nPoint_);
        U.counts[2] = float(std::fmod(nowSeconds() - startTime_, 3600.0));
        std::memcpy(R.points.mapped, points_, size_t(nPoint_) * sizeof points_[0]);
        buildClusters(R);
        if (clustered_) {   // segments drawn with the main camera use the clusters (|camPos.w| = 2)
            const std::vector<float>& m = segs_[size_t(mainSeg_)];
            for (size_t i = 0; i < segs_.size(); ++i)
                if (!std::memcmp(segs_[i].data(), m.data(), 19 * sizeof(float)) && segs_[i][19] > 0) segs_[i][19] = 2.0f;
        }
        float lvp[4][16];
        fitShadows(lvp);
        const int nCasc = int(U.counts[1]);
        const bool cascaded = cascades_ >= 2 && nCasc >= 2;
        ensureShadowAtlas(cascaded ? kShadowRes * 2 : kShadowRes);
        U.shadowParams[0] = 1.0f / float(shadowRes_);
        for (int c = 0; c < nCasc; ++c) std::memcpy(U.cascadeVP[c], lvp[c], 64);
        if (!shadowOn_) U.counts[1] = 0;

        constexpr VkPipelineStageFlags2 kFrag = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        ctx_.imageBarrier(cmd, shadow_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, kFrag, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
        VkRenderingAttachmentInfo sd{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        sd.imageView = shadow_.view; sd.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        sd.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; sd.storeOp = VK_ATTACHMENT_STORE_OP_STORE; sd.clearValue.depthStencil = {1.0f, 0};
        VkRenderingInfo sri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        sri.renderArea = {{0, 0}, {shadowRes_, shadowRes_}}; sri.layerCount = 1; sri.pDepthAttachment = &sd;
        f.vkCmdBeginRendering(cmd, &sri);
        auto casts = [](const Cmd& c2) { return c2.pass == 0 && c2.st.depthTest && c2.st.depthWrite && !c2.overlay && c2.mat[3] < 0.5f; };
        for (int c = 0; shadowOn_ && c < nCasc; ++c) {
            const float* tile = U.cascadeTile[c];
            const float size = tile[2] * float(shadowRes_);
            VkViewport svp{tile[0] * float(shadowRes_), tile[1] * float(shadowRes_), size, size, 0, 1};
            VkRect2D ssc{{int32_t(svp.x), int32_t(svp.y)}, {uint32_t(size), uint32_t(size)}};
            f.vkCmdSetViewport(cmd, 0, 1, &svp);
            f.vkCmdSetScissor(cmd, 0, 1, &ssc);
            if (nVerts_) {
                VkDeviceSize off = 0;
                f.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipe_);
                f.vkCmdPushConstants(cmd, shadowLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, 64, lvp[c]);
                f.vkCmdBindVertexBuffers(cmd, 0, 1, &R.verts.buffer, &off);
                for (const Cmd& c2 : cmds_)   // only opaque built-in lit geometry casts shadows
                    if (c2.kind == kLit && c2.topo == Topo::Triangles && casts(c2)) f.vkCmdDraw(cmd, c2.count, 1, c2.first, 0);
            }
            if (nInst_) {
                f.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowInstPipe_);
                f.vkCmdPushConstants(cmd, shadowLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, 64, lvp[c]);
                for (const Cmd& c2 : cmds_)
                    if (c2.kind == kInst && casts(c2)) {
                        const GpuMesh& gm = meshes_[size_t(c2.mesh - 1)];
                        VkBuffer bufs[2] = {gm.dynamic ? gm.buf[slot_].buffer : gm.buf[0].buffer, R.inst.buffer};
                        VkDeviceSize offs[2] = {0, VkDeviceSize(c2.first) * kInstStride};
                        f.vkCmdBindVertexBuffers(cmd, 0, 2, bufs, offs);
                        f.vkCmdDraw(cmd, gm.count, c2.count, 0, 0);
                    }
            }
        }
        f.vkCmdEndRendering(cmd);
        ctx_.imageBarrier(cmd, shadow_.image, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                          VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
        std::memcpy(R.lights.mapped, &frame_u_, sizeof frame_u_);
    }

    // ---- passes: render targets first (in call order), then the window ----
    constexpr VkPipelineStageFlags2 kColorOut = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    constexpr VkPipelineStageFlags2 kFragTests = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    auto drawPass = [&](int passIndex, uint32_t W, uint32_t Hh) {
        VkRect2D fullSc{{0, 0}, {W, Hh}};
        VkViewport fullVp{0, 0, float(W), float(Hh), 0, 1};
        f.vkCmdSetViewport(cmd, 0, 1, &fullVp);
        f.vkCmdSetScissor(cmd, 0, 1, &fullSc);
        VkDeviceSize zero = 0;
        f.vkCmdBindVertexBuffers(cmd, 0, 1, &R.verts.buffer, &zero);
        VkBuffer curVb = R.verts.buffer;
        VkPipeline bound = nullptr; int lastSeg = -2, lastTex = -1; Kind lastKind = Kind(255);
        float lastMat[4] = {-2, -2, -2, -2};
        if (passIndex == 0 && mainSeg_ >= 0 && skyEnabled()) {   // sky behind everything
            Cmd sky{}; sky.kind = kSky; sky.topo = Topo::Triangles; sky.st.blend = Blend::Off; sky.st.depthTest = false; sky.st.depthWrite = false;
            float pcs[24]{}, inv[16];
            if (invert4(segs_[size_t(mainSeg_)].data(), inv) && (bound = getPipeline(sky)) != nullptr) {
                std::memcpy(pcs, inv, 64);
                std::memcpy(pcs + 16, segs_[size_t(mainSeg_)].data() + 16, 16);
                f.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bound);
                f.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, litLayout_, 0, 1, &R.lightSet, 0, nullptr);
                f.vkCmdPushConstants(cmd, litLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 96, pcs);
                f.vkCmdDraw(cmd, 3, 1, 0, 0);
            }
        }
        bool scissored = false, vpCustom = false; int lastSc[4] = {-1, -1, -1, -1}, lastVp[4] = {-1, -1, -1, -1};
        float uiPc[3] = {float(W), float(Hh), passIndex ? -1.0f : 1.0f};
        for (const Cmd& c : cmds_) {
            if (c.pass != passIndex) continue;
            bool want = c.st.scissorOn;
            if (want != scissored || (want && std::memcmp(lastSc, c.st.sc, sizeof lastSc))) {
                VkRect2D r = fullSc;
                if (want) {
                    int x = std::max(0, c.st.sc[0]), y = std::max(0, c.st.sc[1]);
                    r = {{x, y}, {uint32_t(std::max(0, c.st.sc[2])), uint32_t(std::max(0, c.st.sc[3]))}};
                    std::memcpy(lastSc, c.st.sc, sizeof lastSc);
                }
                f.vkCmdSetScissor(cmd, 0, 1, &r);
                scissored = want;
            }
            if (c.st.vpOn != vpCustom || (c.st.vpOn && std::memcmp(lastVp, c.st.vp, sizeof lastVp))) {
                VkViewport v = fullVp;
                if (c.st.vpOn) { v = {float(c.st.vp[0]), float(c.st.vp[1]), float(c.st.vp[2]), float(c.st.vp[3]), 0, 1}; std::memcpy(lastVp, c.st.vp, sizeof lastVp); }
                f.vkCmdSetViewport(cmd, 0, 1, &v);
                vpCustom = c.st.vpOn;
            }
            VkPipeline p = getPipeline(c);
            if (!p) continue;
            if (p != bound) { f.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p); bound = p; lastKind = Kind(255); lastSeg = -2; lastTex = -1; }
            if (c.kind == kLit || c.kind == kInst) {
                if (lastKind != kLit && lastKind != kInst) f.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, litLayout_, 0, 1, &R.lightSet, 0, nullptr);
                if (c.texture != lastTex) {
                    f.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, litLayout_, 1, 1, &textures_[size_t(c.texture - 1)].set, 0, nullptr);
                    lastTex = c.texture;
                }
                if (c.segment != lastSeg || std::memcmp(lastMat, c.mat, sizeof lastMat)) {
                    float pcs[24];
                    std::memcpy(pcs, segs_[size_t(c.segment)].data(), 80);
                    std::memcpy(pcs + 20, c.mat, 16);
                    f.vkCmdPushConstants(cmd, litLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 96, pcs);
                    lastSeg = c.segment;
                    std::memcpy(lastMat, c.mat, sizeof lastMat);
                }
            } else if (c.kind == kUi) {
                if (lastKind != kUi) f.vkCmdPushConstants(cmd, uiLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, 12, uiPc);
            } else if (c.kind == kSprite) {
                if (lastKind != kSprite) f.vkCmdPushConstants(cmd, spriteLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, 12, uiPc);
                if (c.texture != lastTex) {
                    f.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, spriteLayout_, 0, 1, &textures_[size_t(c.texture - 1)].set, 0, nullptr);
                    lastTex = c.texture;
                }
            } else {
                f.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, customLayout_, 0, 1, &R.dynSet, 1, &c.uboOffset);
                if (c.texture != lastTex) {
                    f.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, customLayout_, 1, 1, &textures_[size_t(c.texture - 1)].set, 0, nullptr);
                    lastTex = c.texture;
                }
            }
            lastKind = c.kind;
            if (c.kind == kInst) {
                const GpuMesh& gm = meshes_[size_t(c.mesh - 1)];
                VkBuffer bufs[2] = {gm.dynamic ? gm.buf[slot_].buffer : gm.buf[0].buffer, R.inst.buffer};
                VkDeviceSize offs[2] = {0, VkDeviceSize(c.first) * kInstStride};
                f.vkCmdBindVertexBuffers(cmd, 0, 2, bufs, offs);
                curVb = bufs[0];
                f.vkCmdDraw(cmd, gm.count, c.count, 0, 0);
                continue;
            }
            VkBuffer wantVb = R.verts.buffer;
            if (c.mesh) { const GpuMesh& gm = meshes_[size_t(c.mesh - 1)]; wantVb = gm.dynamic ? gm.buf[slot_].buffer : gm.buf[0].buffer; }
            if (wantVb != curVb) { f.vkCmdBindVertexBuffers(cmd, 0, 1, &wantVb, &zero); curVb = wantVb; }
            f.vkCmdDraw(cmd, c.count, 1, c.first, 0);
        }
    };

    for (size_t pi = 1; pi < passes_.size(); ++pi) {
        const Pass& pass = passes_[pi];
        Target& t = targets_[size_t(pass.target - 1)];
        ctx_.imageBarrier(cmd, t.color.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, kColorOut, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
        ctx_.imageBarrier(cmd, t.depth.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                          kFragTests, 0, kFragTests, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
        VkRenderingAttachmentInfo tc{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        tc.imageView = t.color.view; tc.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        tc.loadOp = pass.clearSet ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD; tc.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        tc.clearValue.color = {{pass.clear[0], pass.clear[1], pass.clear[2], pass.clear[3]}};
        VkRenderingAttachmentInfo td{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        td.imageView = t.depth.view; td.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        td.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; td.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE; td.clearValue.depthStencil = {1.0f, 0};
        VkRenderingInfo tri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        tri.renderArea = {{0, 0}, {uint32_t(t.w), uint32_t(t.h)}}; tri.layerCount = 1;
        tri.colorAttachmentCount = 1; tri.pColorAttachments = &tc; tri.pDepthAttachment = &td;
        f.vkCmdBeginRendering(cmd, &tri);
        drawPass(int(pi), uint32_t(t.w), uint32_t(t.h));
        f.vkCmdEndRendering(cmd);
        ctx_.imageBarrier(cmd, t.color.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          kColorOut, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }

    VkRenderingAttachmentInfo col{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    col.imageView = frame_.msaaView ? frame_.msaaView : frame_.view; col.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    col.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; col.storeOp = frame_.msaaView ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
    if (frame_.msaaView) { col.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT; col.resolveImageView = frame_.view; col.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; }
    col.clearValue.color = {{passes_[0].clear[0], passes_[0].clear[1], passes_[0].clear[2], passes_[0].clear[3]}};
    VkRenderingAttachmentInfo dep{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    dep.imageView = frame_.depthView; dep.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    dep.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; dep.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE; dep.clearValue.depthStencil = {1.0f, 0};
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, frame_.extent}; ri.layerCount = 1;
    ri.colorAttachmentCount = 1; ri.pColorAttachments = &col; ri.pDepthAttachment = &dep;
    f.vkCmdBeginRendering(cmd, &ri);
    drawPass(0, frame_.extent.width, frame_.extent.height);
    f.vkCmdEndRendering(cmd);

    stats_ = {uint32_t(cmds_.size()), nVerts_, uint32_t(passes_.size()), nInst_};
    bool shot = !shotPath_.empty();
    if (shot) ctx_.requestCapture();
    ctx_.endFrame(frame_);
    inFrame_ = false;
    if (dropped_) { std::fprintf(stderr, "renderer: dropped %u vertices (buffer full)\n", dropped_); dropped_ = 0; }
    if (shot) {
        std::vector<uint8_t> px; uint32_t w, h;
        if (ctx_.takeCapture(px, w, h)) {
            bool ok = false;
            if (writer_) ok = writer_(shotPath_, px.data(), int(w), int(h));
            else if (FILE* o = std::fopen(shotPath_.c_str(), "wb")) {
                std::fprintf(o, "P6\n%u %u\n255\n", w, h);
                for (size_t i = 0; i < px.size(); i += 4) std::fwrite(&px[i], 1, 3, o);
                std::fclose(o); ok = true;
            }
            if (ok) std::printf("screenshot: %s (%ux%u)\n", shotPath_.c_str(), w, h);
        }
        shotPath_.clear();
    }
}

} // namespace foundry::render
