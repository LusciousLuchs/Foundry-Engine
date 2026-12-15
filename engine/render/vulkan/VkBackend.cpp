// Vulkan 1.3 backend: dynamic rendering, one host-visible vertex and uniform arena per frame in flight.
#include "render/Backend.hpp"
#include "render/Renderer.hpp"
#include "rhi/vulkan/VkContext.hpp"
#include "rhi/vulkan/shaders/lit.vert.spv.h"
#include "rhi/vulkan/shaders/lit.frag.spv.h"
#include "rhi/vulkan/shaders/ui.vert.spv.h"
#include "rhi/vulkan/shaders/ui.frag.spv.h"
#include "rhi/vulkan/shaders/shadow.vert.spv.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace foundry::render {
namespace {
using namespace rhi::vk;

constexpr uint32_t kShadowRes = 2048;
constexpr VkDeviceSize kVertBytes = 40u << 20, kUboBytes = 8u << 20;
constexpr uint32_t kDynRange = 4096;        // largest uniform block a custom shader may use
constexpr uint32_t kMaxTextures = 2048;

VkShaderModule makeModule(const Context& c, const uint32_t* code, size_t bytes) {
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = bytes; ci.pCode = code;
    VkShaderModule m = nullptr;
    c.fn().vkCreateShaderModule(c.device(), &ci, nullptr, &m);
    return m;
}

class VkBackend final : public Backend {
public:
    ~VkBackend() override { shutdown(); }
    Api api() const override { return Api::Vulkan; }
    bool init(platform::Window& win) override;
    void shutdown() override;
    const char* deviceName() const override { return ctx_.deviceName(); }

    bool beginFrame() override;
    int width() const override { return int(frame_.extent.width ? frame_.extent.width : ctx_.extent().width); }
    int height() const override { return int(frame_.extent.height ? frame_.extent.height : ctx_.extent().height); }
    Vertex* vertexArena() override { return static_cast<Vertex*>(res_[slot_].verts.mapped); }
    uint32_t vertexCapacity() const override { return uint32_t(kVertBytes / sizeof(Vertex)); }
    uint8_t* uniformArena() override { return static_cast<uint8_t*>(res_[slot_].ubo.mapped); }
    uint32_t uniformCapacity() const override { return uint32_t(kUboBytes); }
    uint32_t uniformAlign() const override { return std::max(ctx_.uboAlign(), 16u); }
    void endFrame(const FrameInput& in) override;
    bool takeCapture(std::vector<uint8_t>& px, uint32_t& w, uint32_t& h) override { return ctx_.takeCapture(px, w, h); }
    bool captureLastPresented(std::vector<uint8_t>& px, uint32_t& w, uint32_t& h) override { return ctx_.captureLastPresented(px, w, h); }
    // The window pass flips y (Vulkan's framebuffer is y-down); render targets keep GL's row order.
    ClipConvention clipConvention(bool rt) const override { return {!rt, true}; }
    void setVsync(bool on) override { ctx_.setVsync(on); }
    void setMsaa(bool on) override;
    bool msaa() const override { return ctx_.samples() > 1; }

    bool createShader(int id, const PortedShader& s) override;
    void destroyShader(int id) override;
    bool createTexture(int id, int w, int h, const void* rgba, int mips) override;
    void updateTexture(int id, int x, int y, int w, int h, const void* pixels, int pitch) override;
    void setSampler(int id, int filter, int wrap, bool useMips) override;
    void destroyTexture(int id) override;
    bool createRenderTarget(int id, int w, int h, int textureId) override;
    void destroyRenderTarget(int id) override;
    bool createMesh(int id, const Vertex* v, uint32_t n, bool dynamic) override;
    void updateMesh(int id, const Vertex* v, uint32_t n) override;
    void destroyMesh(int id) override;

private:
    struct Shader { VkShaderModule vs = nullptr, fs = nullptr; };
    struct Texture {
        Image img;
        VkSampler sampler = nullptr;
        VkDescriptorSet set = nullptr;
        int mips = 1;
        bool used = false, external = false;   // external: image owned by a render target
    };
    struct GpuMesh {
        Buffer buf[kFramesInFlight];
        std::vector<Vertex> cpu;     // dynamic meshes: the latest contents
        bool dynamic = false, used = false;
        bool dirty[kFramesInFlight]{};
    };
    struct Target { Image color, depth; int texture = 0, w = 0, h = 0; bool used = false; };
    struct FrameRes { Buffer verts, ubo, lights; VkDescriptorSet lightSet = nullptr, dynSet = nullptr; };

    bool createPipelineLayouts();
    VkPipeline getPipeline(const DrawCmd& c);
    VkPipeline buildPipeline(const DrawCmd& c);
    Texture* tex(int id) { return id >= 1 && size_t(id) <= textures_.size() && textures_[size_t(id - 1)].used ? &textures_[size_t(id - 1)] : nullptr; }
    template <class T> static T& slot(std::vector<T>& v, int id) { if (size_t(id) > v.size()) v.resize(size_t(id)); return v[size_t(id - 1)]; }

    platform::Window* win_ = nullptr;
    Context ctx_;
    Frame frame_;
    FrameRes res_[kFramesInFlight];
    int slot_ = 0;
    VkDescriptorSetLayout lightLayout_ = nullptr, dynLayout_ = nullptr, texLayout_ = nullptr;
    VkDescriptorPool lightPool_ = nullptr, dynPool_ = nullptr, texPool_ = nullptr;
    VkPipelineLayout litLayout_ = nullptr, uiLayout_ = nullptr, customLayout_ = nullptr, shadowLayout_ = nullptr;
    VkShaderModule mods_[5]{};      // lit.vert lit.frag ui.vert ui.frag shadow.vert
    VkPipeline shadowPipe_ = nullptr;
    std::unordered_map<uint64_t, VkPipeline> pipes_;
    Image shadow_;
    VkSampler shadowSampler_ = nullptr;
    std::vector<Shader> shaders_;
    std::vector<Texture> textures_;
    std::vector<GpuMesh> meshes_;
    std::vector<Target> targets_;
    std::vector<Buffer> dead_[kFramesInFlight];   // buffers waiting for their frame slot to retire
};

// ------------------------------------------------------------------------------------- init
bool VkBackend::init(platform::Window& win) {
    win_ = &win;
    if (!ctx_.init(win.nativeHandle(), win.nativeInstance(), uint32_t(win.width()), uint32_t(win.height()))) return false;
    const Fns& f = ctx_.fn();
    VkDevice dev = ctx_.device();

    VkDescriptorSetLayoutBinding lb[2] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = 2; dl.pBindings = lb;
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
        dp.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        dp.maxSets = maxSets; dp.poolSizeCount = n2 ? 2 : 1; dp.pPoolSizes = ps;
        return f.vkCreateDescriptorPool(dev, &dp, nullptr, &pool) == VK_SUCCESS;
    };
    if (!makePool(lightPool_, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kFramesInFlight, kFramesInFlight) ||
        !makePool(dynPool_, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, kFramesInFlight, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 0, kFramesInFlight) ||
        !makePool(texPool_, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxTextures, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 0, kMaxTextures)) return false;

    if (!ctx_.createDepthImage(kShadowRes, kShadowRes, shadow_)) return false;
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR; sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    sci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    sci.compareEnable = VK_TRUE; sci.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    if (f.vkCreateSampler(dev, &sci, nullptr, &shadowSampler_) != VK_SUCCESS) return false;

    for (auto& r : res_) {
        if (!ctx_.createBuffer(kVertBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, r.verts) ||
            !ctx_.createBuffer(kUboBytes + kDynRange, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, r.ubo) ||
            !ctx_.createBuffer(sizeof(LightsBlock), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, r.lights)) return false;
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = lightPool_; ai.descriptorSetCount = 1; ai.pSetLayouts = &lightLayout_;
        if (f.vkAllocateDescriptorSets(dev, &ai, &r.lightSet) != VK_SUCCESS) return false;
        ai.descriptorPool = dynPool_; ai.pSetLayouts = &dynLayout_;
        if (f.vkAllocateDescriptorSets(dev, &ai, &r.dynSet) != VK_SUCCESS) return false;
        VkDescriptorBufferInfo lbi{r.lights.buffer, 0, sizeof(LightsBlock)}, dbi{r.ubo.buffer, 0, kDynRange};
        VkDescriptorImageInfo ii{shadowSampler_, shadow_.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w[3]{};
        w[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, r.lightSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &lbi, nullptr};
        w[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, r.lightSet, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii, nullptr, nullptr};
        w[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, r.dynSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, nullptr, &dbi, nullptr};
        f.vkUpdateDescriptorSets(dev, 3, w, 0, nullptr);
    }
    return createPipelineLayouts();
}

bool VkBackend::createPipelineLayouts() {
    const Fns& f = ctx_.fn();
    VkDevice dev = ctx_.device();
    mods_[0] = makeModule(ctx_, lit_vert_spv, sizeof lit_vert_spv);
    mods_[1] = makeModule(ctx_, lit_frag_spv, sizeof lit_frag_spv);
    mods_[2] = makeModule(ctx_, ui_vert_spv, sizeof ui_vert_spv);
    mods_[3] = makeModule(ctx_, ui_frag_spv, sizeof ui_frag_spv);
    mods_[4] = makeModule(ctx_, shadow_vert_spv, sizeof shadow_vert_spv);

    VkPushConstantRange litPc{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80};
    VkPipelineLayoutCreateInfo l{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    l.setLayoutCount = 1; l.pSetLayouts = &lightLayout_; l.pushConstantRangeCount = 1; l.pPushConstantRanges = &litPc;
    if (f.vkCreatePipelineLayout(dev, &l, nullptr, &litLayout_) != VK_SUCCESS) return false;
    VkPushConstantRange uiPc{VK_SHADER_STAGE_VERTEX_BIT, 0, 16};
    VkPipelineLayoutCreateInfo l2{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    l2.pushConstantRangeCount = 1; l2.pPushConstantRanges = &uiPc;
    if (f.vkCreatePipelineLayout(dev, &l2, nullptr, &uiLayout_) != VK_SUCCESS) return false;
    VkDescriptorSetLayout cs[3] = {dynLayout_, texLayout_, lightLayout_};   // set 2: lights + sun shadow map
    VkPipelineLayoutCreateInfo l3{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    l3.setLayoutCount = 3; l3.pSetLayouts = cs;
    if (f.vkCreatePipelineLayout(dev, &l3, nullptr, &customLayout_) != VK_SUCCESS) return false;
    VkPushConstantRange shPc{VK_SHADER_STAGE_VERTEX_BIT, 0, 64};
    VkPipelineLayoutCreateInfo l4{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    l4.pushConstantRangeCount = 1; l4.pPushConstantRanges = &shPc;
    if (f.vkCreatePipelineLayout(dev, &l4, nullptr, &shadowLayout_) != VK_SUCCESS) return false;

    // depth-only pipeline for the sun shadow map
    VkPipelineShaderStageCreateInfo st{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, mods_[4], "main", nullptr};
    VkVertexInputBindingDescription bd{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription at{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0};
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vin.vertexBindingDescriptionCount = 1; vin.pVertexBindingDescriptions = &bd; vin.vertexAttributeDescriptionCount = 1; vin.pVertexAttributeDescriptions = &at;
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
    return f.vkCreateGraphicsPipelines(dev, nullptr, 1, &gp, nullptr, &shadowPipe_) == VK_SUCCESS;
}

// ------------------------------------------------------------------------------------- pipelines
VkPipeline VkBackend::getPipeline(const DrawCmd& c) {
    uint64_t key = uint64_t(c.kind) | uint64_t(c.topo) << 2 | uint64_t(c.st.blend) << 3 | uint64_t(c.st.depthTest) << 5 |
                   uint64_t(c.st.depthWrite) << 6 | uint64_t(c.st.cullBack && c.kind == kCustom) << 7 | uint64_t(c.pass != 0) << 40 |
                   uint64_t(c.pass == 0 && ctx_.samples() > 1) << 41 | uint64_t(uint32_t(c.kind == kCustom ? c.shader : 0)) << 8;
    auto it = pipes_.find(key);
    if (it != pipes_.end()) return it->second;
    VkPipeline p = buildPipeline(c);
    pipes_[key] = p;
    return p;
}

VkPipeline VkBackend::buildPipeline(const DrawCmd& c) {
    const Fns& f = ctx_.fn();
    VkShaderModule vs, fs; VkPipelineLayout layout;
    if (c.kind == kLit) { vs = mods_[0]; fs = mods_[1]; layout = litLayout_; }
    else if (c.kind == kUi) { vs = mods_[2]; fs = mods_[3]; layout = uiLayout_; }
    else { const Shader& s = shaders_[size_t(c.shader - 1)]; vs = s.vs; fs = s.fs; layout = customLayout_; }
    if (!vs || !fs) return nullptr;

    VkPipelineShaderStageCreateInfo st[2]{};
    st[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr};
    st[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr};
    VkVertexInputBindingDescription bd{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription at[4] = {
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32_SFLOAT, 12},
        {2, 0, VK_FORMAT_R32G32B32_SFLOAT, 20}, {3, 0, VK_FORMAT_R8G8B8A8_UNORM, 32}};
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vin.vertexBindingDescriptionCount = 1; vin.pVertexBindingDescriptions = &bd;
    vin.vertexAttributeDescriptionCount = 4; vin.pVertexAttributeDescriptions = at;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = c.topo == Topo::Lines ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.lineWidth = 1.0f;
    rs.cullMode = (c.kind == kCustom && c.st.cullBack) ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    // The y flip keeps on-screen orientation (raylib's CCW front faces stay CCW). Render-target passes skip the flip,
    // so the same triangles look clockwise in framebuffer space.
    rs.frontFace = c.pass ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = (c.pass == 0 && ctx_.samples() > 1) ? VK_SAMPLE_COUNT_4_BIT : VK_SAMPLE_COUNT_1_BIT;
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
void VkBackend::shutdown() {
    if (!ctx_.device()) { ctx_.shutdown(); return; }
    const Fns& f = ctx_.fn();
    VkDevice dev = ctx_.device();
    f.vkDeviceWaitIdle(dev);
    for (auto& m : meshes_) for (auto& b : m.buf) ctx_.destroyBuffer(b);
    for (auto& d : dead_) { for (auto& b : d) ctx_.destroyBuffer(b); d.clear(); }
    meshes_.clear();
    for (auto& r : res_) { ctx_.destroyBuffer(r.verts); ctx_.destroyBuffer(r.ubo); ctx_.destroyBuffer(r.lights); }
    for (auto& kv : pipes_) if (kv.second) f.vkDestroyPipeline(dev, kv.second, nullptr);
    pipes_.clear();
    if (shadowPipe_) f.vkDestroyPipeline(dev, shadowPipe_, nullptr);
    for (VkPipelineLayout l : {litLayout_, uiLayout_, customLayout_, shadowLayout_}) if (l) f.vkDestroyPipelineLayout(dev, l, nullptr);
    for (auto m : mods_) if (m) f.vkDestroyShaderModule(dev, m, nullptr);
    for (auto& s : shaders_) { if (s.vs) f.vkDestroyShaderModule(dev, s.vs, nullptr); if (s.fs) f.vkDestroyShaderModule(dev, s.fs, nullptr); }
    for (auto& t : textures_) { if (t.sampler) f.vkDestroySampler(dev, t.sampler, nullptr); if (!t.external) ctx_.destroyImage(t.img); }
    for (auto& t : targets_) { ctx_.destroyImage(t.color); ctx_.destroyImage(t.depth); }
    targets_.clear();
    if (shadowSampler_) f.vkDestroySampler(dev, shadowSampler_, nullptr);
    ctx_.destroyImage(shadow_);
    for (VkDescriptorPool p : {lightPool_, dynPool_, texPool_}) if (p) f.vkDestroyDescriptorPool(dev, p, nullptr);
    for (VkDescriptorSetLayout l : {lightLayout_, dynLayout_, texLayout_}) if (l) f.vkDestroyDescriptorSetLayout(dev, l, nullptr);
    shaders_.clear(); textures_.clear();
    litLayout_ = uiLayout_ = customLayout_ = shadowLayout_ = nullptr; shadowPipe_ = nullptr; shadowSampler_ = nullptr;
    lightPool_ = dynPool_ = texPool_ = nullptr; lightLayout_ = dynLayout_ = texLayout_ = nullptr;
    for (auto& m : mods_) m = nullptr;
    ctx_.shutdown();
}

// ------------------------------------------------------------------------------------- shaders
bool VkBackend::createShader(int id, const PortedShader& p) {
    if (p.blockSize > kDynRange) { std::fprintf(stderr, "shader %s: uniform block too large\n", p.name); return false; }
    Shader& s = slot(shaders_, id);
    s.vs = makeModule(ctx_, p.vs, p.vsBytes);
    s.fs = makeModule(ctx_, p.fs, p.fsBytes);
    return s.vs && s.fs;
}

void VkBackend::destroyShader(int id) {
    if (id < 1 || size_t(id) > shaders_.size()) return;
    const Fns& f = ctx_.fn();
    Shader& s = shaders_[size_t(id - 1)];
    f.vkDeviceWaitIdle(ctx_.device());
    if (s.vs) f.vkDestroyShaderModule(ctx_.device(), s.vs, nullptr);
    if (s.fs) f.vkDestroyShaderModule(ctx_.device(), s.fs, nullptr);
    s.vs = s.fs = nullptr;   // pipelines for it are leaked until shutdown
}

// ------------------------------------------------------------------------------------- textures
void VkBackend::setSampler(int id, int filter, int wrap, bool useMips) {
    Texture* t = tex(id);
    if (!t) return;
    const Fns& f = ctx_.fn();
    if (t->sampler) { f.vkDeviceWaitIdle(ctx_.device()); f.vkDestroySampler(ctx_.device(), t->sampler, nullptr); t->sampler = nullptr; }
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    const bool point = filter == 0;
    sci.magFilter = sci.minFilter = point ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    sci.mipmapMode = filter >= 2 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    static const VkSamplerAddressMode wraps[4] = {VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                                  VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT, VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE};
    sci.addressModeU = sci.addressModeV = sci.addressModeW = wraps[wrap & 3];
    sci.maxLod = useMips ? float(t->mips - 1) : 0.0f;
    if (f.vkCreateSampler(ctx_.device(), &sci, nullptr, &t->sampler) != VK_SUCCESS) return;
    VkDescriptorImageInfo ii{t->sampler, t->img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = t->set; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &ii;
    f.vkUpdateDescriptorSets(ctx_.device(), 1, &w, 0, nullptr);
}

bool VkBackend::createTexture(int id, int w, int h, const void* rgba, int mipsIn) {
    const Fns& f = ctx_.fn();
    const uint32_t mips = uint32_t(mipsIn);
    Texture t;
    t.mips = mipsIn;
    if (!ctx_.createColorImage(uint32_t(w), uint32_t(h), mips, t.img)) return false;
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = texPool_; ai.descriptorSetCount = 1; ai.pSetLayouts = &texLayout_;
    if (f.vkAllocateDescriptorSets(ctx_.device(), &ai, &t.set) != VK_SUCCESS) { ctx_.destroyImage(t.img); return false; }

    Buffer stage;
    VkDeviceSize bytes = VkDeviceSize(w) * VkDeviceSize(h) * 4;
    if (!ctx_.createBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, stage)) return false;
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
    t.used = true;
    slot(textures_, id) = t;
    return true;
}

void VkBackend::updateTexture(int id, int x, int y, int w, int h, const void* pixels, int pitch) {
    Texture* tp = tex(id);
    if (!tp) return;
    Texture& t = *tp;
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

void VkBackend::destroyTexture(int id) {
    Texture* t = tex(id);
    if (!t) return;
    ctx_.fn().vkDeviceWaitIdle(ctx_.device());
    if (t->sampler) ctx_.fn().vkDestroySampler(ctx_.device(), t->sampler, nullptr);
    if (t->set) ctx_.fn().vkFreeDescriptorSets(ctx_.device(), texPool_, 1, &t->set);
    if (!t->external) ctx_.destroyImage(t->img);
    *t = Texture{};
}

// ------------------------------------------------------------------------------------- render targets
bool VkBackend::createRenderTarget(int id, int w, int h, int textureId) {
    const Fns& f = ctx_.fn();
    Target t;
    t.w = w; t.h = h; t.texture = textureId;
    if (!ctx_.createColorImage(uint32_t(w), uint32_t(h), 1, t.color)) return false;
    if (!ctx_.createDepthImage(uint32_t(w), uint32_t(h), t.depth)) { ctx_.destroyImage(t.color); return false; }
    Texture tx;
    tx.img = t.color; tx.mips = 1; tx.external = true;
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = texPool_; ai.descriptorSetCount = 1; ai.pSetLayouts = &texLayout_;
    if (f.vkAllocateDescriptorSets(ctx_.device(), &ai, &tx.set) != VK_SUCCESS) return false;
    tx.used = true;
    slot(textures_, textureId) = tx;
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
    slot(targets_, id) = t;
    return true;
}

void VkBackend::destroyRenderTarget(int id) {
    if (id < 1 || size_t(id) > targets_.size() || !targets_[size_t(id - 1)].used) return;
    Target& t = targets_[size_t(id - 1)];
    ctx_.fn().vkDeviceWaitIdle(ctx_.device());
    if (Texture* tx = tex(t.texture)) {
        if (tx->sampler) ctx_.fn().vkDestroySampler(ctx_.device(), tx->sampler, nullptr);
        if (tx->set) ctx_.fn().vkFreeDescriptorSets(ctx_.device(), texPool_, 1, &tx->set);
        *tx = Texture{};
    }
    ctx_.destroyImage(t.color); ctx_.destroyImage(t.depth);
    t = Target{};
}

// ------------------------------------------------------------------------------------- meshes
bool VkBackend::createMesh(int id, const Vertex* v, uint32_t n, bool dynamic) {
    GpuMesh m;
    m.dynamic = dynamic; m.used = true;
    if (dynamic) {
        m.cpu.assign(v, v + n);
        for (int i = 0; i < kFramesInFlight; ++i) {
            if (!ctx_.createBuffer(VkDeviceSize(n) * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, m.buf[i])) return false;
            std::memcpy(m.buf[i].mapped, v, size_t(n) * sizeof(Vertex));
        }
    } else if (!ctx_.createDeviceBuffer(v, VkDeviceSize(n) * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, m.buf[0])) return false;
    slot(meshes_, id) = std::move(m);
    return true;
}

void VkBackend::updateMesh(int id, const Vertex* v, uint32_t n) {
    if (id < 1 || size_t(id) > meshes_.size() || !meshes_[size_t(id - 1)].used) return;
    GpuMesh& m = meshes_[size_t(id - 1)];
    if (!m.dynamic) return;
    m.cpu.assign(v, v + std::min<size_t>(n, m.cpu.size()));
    // This frame slot's copy is refreshed now (its previous use has retired); the others when their frames come.
    std::memcpy(m.buf[slot_].mapped, m.cpu.data(), m.cpu.size() * sizeof(Vertex));
    for (int i = 0; i < kFramesInFlight; ++i) m.dirty[i] = i != slot_;
}

void VkBackend::destroyMesh(int id) {
    if (id < 1 || size_t(id) > meshes_.size() || !meshes_[size_t(id - 1)].used) return;
    GpuMesh& m = meshes_[size_t(id - 1)];
    for (auto& b : m.buf) if (b.buffer) dead_[slot_].push_back(b);   // the GPU may still be reading them
    m = GpuMesh{};
}

// ------------------------------------------------------------------------------------- frames
bool VkBackend::beginFrame() {
    if (win_->consumeResized() && !win_->minimized()) ctx_.resize(uint32_t(win_->width()), uint32_t(win_->height()));
    if (win_->minimized()) return false;
    if (!ctx_.beginFrame(frame_)) { ctx_.resize(uint32_t(win_->width()), uint32_t(win_->height())); return false; }
    slot_ = ctx_.frameIndex();
    for (auto& b : dead_[slot_]) ctx_.destroyBuffer(b);   // this slot's previous frames have finished
    dead_[slot_].clear();
    for (auto& m : meshes_)   // dynamic meshes changed while this slot was busy
        if (m.used && m.dynamic && m.dirty[slot_]) { std::memcpy(m.buf[slot_].mapped, m.cpu.data(), m.cpu.size() * sizeof(Vertex)); m.dirty[slot_] = false; }
    return true;
}

void VkBackend::setMsaa(bool on) {
    if ((ctx_.samples() > 1) == on) return;
    ctx_.fn().vkDeviceWaitIdle(ctx_.device());
    for (auto& kv : pipes_) if (kv.second) ctx_.fn().vkDestroyPipeline(ctx_.device(), kv.second, nullptr);
    pipes_.clear();
    ctx_.setSamples(on ? 4 : 1);
}

void VkBackend::endFrame(const FrameInput& in) {
    const Fns& f = ctx_.fn();
    VkCommandBuffer cmd = frame_.cmd;
    FrameRes& R = res_[slot_];

    // ---- sun shadow map ----
    {
        constexpr VkPipelineStageFlags2 kFrag = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        ctx_.imageBarrier(cmd, shadow_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, kFrag, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
        VkRenderingAttachmentInfo sd{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        sd.imageView = shadow_.view; sd.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        sd.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; sd.storeOp = VK_ATTACHMENT_STORE_OP_STORE; sd.clearValue.depthStencil = {1.0f, 0};
        VkRenderingInfo sri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        sri.renderArea = {{0, 0}, {kShadowRes, kShadowRes}}; sri.layerCount = 1; sri.pDepthAttachment = &sd;
        f.vkCmdBeginRendering(cmd, &sri);
        VkViewport svp{0, 0, float(kShadowRes), float(kShadowRes), 0, 1};
        VkRect2D ssc{{0, 0}, {kShadowRes, kShadowRes}};
        f.vkCmdSetViewport(cmd, 0, 1, &svp);
        f.vkCmdSetScissor(cmd, 0, 1, &ssc);
        if (in.shadowOn && (in.nVerts || (in.casters && !in.casters->empty()))) {
            VkDeviceSize off = 0;
            f.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipe_);
            f.vkCmdPushConstants(cmd, shadowLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, 64, in.lights.shadowVP);
            f.vkCmdBindVertexBuffers(cmd, 0, 1, &R.verts.buffer, &off);
            for (const DrawCmd& c2 : in.cmds)   // only opaque built-in lit geometry casts shadows
                if (c2.pass == 0 && c2.kind == kLit && c2.topo == Topo::Triangles && c2.st.depthTest && c2.st.depthWrite && !c2.overlay)
                    f.vkCmdDraw(cmd, c2.count, 1, c2.first, 0);
            VkBuffer curVb = R.verts.buffer;
            for (const DrawCmd& c2 : in.cmds) {   // custom draws flagged as casters, each with its own light x model
                if (c2.caster < 0 || !in.casters || size_t(c2.caster) >= in.casters->size()) continue;
                VkBuffer vb = R.verts.buffer;
                if (c2.mesh) {
                    if (size_t(c2.mesh) > meshes_.size() || !meshes_[size_t(c2.mesh - 1)].used) continue;
                    const GpuMesh& gm = meshes_[size_t(c2.mesh - 1)];
                    vb = gm.dynamic ? gm.buf[slot_].buffer : gm.buf[0].buffer;
                }
                if (vb != curVb) { f.vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off); curVb = vb; }
                f.vkCmdPushConstants(cmd, shadowLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, 64, (*in.casters)[size_t(c2.caster)].data());
                f.vkCmdDraw(cmd, c2.count, 1, c2.first, 0);
            }
        }
        f.vkCmdEndRendering(cmd);
        ctx_.imageBarrier(cmd, shadow_.image, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                          VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    }
    std::memcpy(R.lights.mapped, &in.lights, sizeof(LightsBlock));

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
        VkPipeline bound = nullptr; int lastSeg = -2, lastTex = -1; int lastKind = -1;
        bool scissored = false, vpCustom = false; int lastSc[4] = {-1, -1, -1, -1}, lastVp[4] = {-1, -1, -1, -1};
        float uiPc[3] = {float(W), float(Hh), passIndex ? -1.0f : 1.0f};
        for (const DrawCmd& c : in.cmds) {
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
            if (p != bound) { f.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p); bound = p; lastKind = -1; lastSeg = -2; lastTex = -1; }
            if (c.kind == kLit) {
                if (lastKind != kLit) f.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, litLayout_, 0, 1, &R.lightSet, 0, nullptr);
                if (c.segment != lastSeg) {
                    f.vkCmdPushConstants(cmd, litLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80, in.segs[size_t(c.segment)].data());
                    lastSeg = c.segment;
                }
            } else if (c.kind == kUi) {
                if (lastKind != kUi) f.vkCmdPushConstants(cmd, uiLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, 12, uiPc);
            } else {
                f.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, customLayout_, 0, 1, &R.dynSet, 1, &c.uboOffset);
                if (lastKind != kCustom) f.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, customLayout_, 2, 1, &R.lightSet, 0, nullptr);
                if (c.texture != lastTex) {
                    const Texture* t = tex(c.texture);
                    if (!t) t = tex(1);
                    f.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, customLayout_, 1, 1, &t->set, 0, nullptr);
                    lastTex = c.texture;
                }
            }
            lastKind = c.kind;
            VkBuffer wantVb = R.verts.buffer;
            if (c.mesh) {
                if (size_t(c.mesh) > meshes_.size() || !meshes_[size_t(c.mesh - 1)].used) continue;
                const GpuMesh& gm = meshes_[size_t(c.mesh - 1)];
                wantVb = gm.dynamic ? gm.buf[slot_].buffer : gm.buf[0].buffer;
            }
            if (wantVb != curVb) { f.vkCmdBindVertexBuffers(cmd, 0, 1, &wantVb, &zero); curVb = wantVb; }
            f.vkCmdDraw(cmd, c.count, 1, c.first, 0);
        }
    };

    for (size_t pi = 1; pi < in.passes.size(); ++pi) {
        const PassInfo& pass = in.passes[pi];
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
    col.clearValue.color = {{in.passes[0].clear[0], in.passes[0].clear[1], in.passes[0].clear[2], in.passes[0].clear[3]}};
    VkRenderingAttachmentInfo dep{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    dep.imageView = frame_.depthView; dep.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    dep.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; dep.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE; dep.clearValue.depthStencil = {1.0f, 0};
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, frame_.extent}; ri.layerCount = 1;
    ri.colorAttachmentCount = 1; ri.pColorAttachments = &col; ri.pDepthAttachment = &dep;
    f.vkCmdBeginRendering(cmd, &ri);
    drawPass(0, frame_.extent.width, frame_.extent.height);
    f.vkCmdEndRendering(cmd);

    if (in.capture) ctx_.requestCapture();
    ctx_.endFrame(frame_);
}

} // namespace

std::unique_ptr<Backend> makeVulkanBackend() { return std::make_unique<VkBackend>(); }

} // namespace foundry::render
