// Standalone PowerVR GE8320 Vulkan fault reproducer:
// Test 1: RenderPass + Graphics Pipeline (vkCmdDraw triangle) -> OPTIMAL image -> copy to host buffer
// Test 2: RenderPass + Graphics Pipeline -> AHardwareBuffer-backed VkImage -> copy + lock
// Test 3: Multiple frames in flight + Compute dispatch (simple buffer fill)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_android.h>
#include <android/hardware_buffer.h>

#define CHK(x) do { VkResult _r = (x); if (_r != VK_SUCCESS) { \
    fprintf(stderr, "FAIL %s -> %d at line %d\n", #x, _r, __LINE__); return 1; } } while (0)

#include "tri_spv.h"

static uint32_t find_mem(const VkPhysicalDeviceMemoryProperties *mp, uint32_t bits, VkMemoryPropertyFlags req) {
    for (uint32_t i = 0; i < mp->memoryTypeCount; i++) {
        if ((bits & (1u << i)) && (mp->memoryTypes[i].propertyFlags & req) == req)
            return i;
    }
    return UINT32_MAX;
}

int main(void) {
    void *lib = dlopen("libvulkan.so", RTLD_NOW);
    if (!lib) { fprintf(stderr, "dlopen libvulkan.so failed: %s\n", dlerror()); return 1; }
    PFN_vkGetInstanceProcAddr get_ipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
    PFN_vkCreateInstance p_vkCreateInstance = (PFN_vkCreateInstance)get_ipa(NULL, "vkCreateInstance");

    const char *exts[] = { "VK_KHR_external_memory_capabilities" };
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_2 };
    VkInstanceCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
        .enabledExtensionCount = 1,
        .ppEnabledExtensionNames = exts,
    };
    VkInstance inst;
    CHK(p_vkCreateInstance(&ici, NULL, &inst));

#define L(fn) PFN_##fn p_##fn = (PFN_##fn)get_ipa(inst, #fn)
    L(vkEnumeratePhysicalDevices);
    L(vkGetPhysicalDeviceProperties);
    L(vkGetPhysicalDeviceMemoryProperties);
    L(vkGetPhysicalDeviceQueueFamilyProperties);
    L(vkCreateDevice);
    L(vkGetDeviceQueue);
    L(vkCreateCommandPool);
    L(vkAllocateCommandBuffers);
    L(vkCreateFence);
    L(vkWaitForFences);
    L(vkResetFences);
    L(vkCreateShaderModule);
    L(vkCreateRenderPass);
    L(vkCreatePipelineLayout);
    L(vkCreateGraphicsPipelines);
    L(vkCreateComputePipelines);
    L(vkCreateDescriptorSetLayout);
    L(vkCreateDescriptorPool);
    L(vkAllocateDescriptorSets);
    L(vkUpdateDescriptorSets);
    L(vkCreateImage);
    L(vkGetImageMemoryRequirements);
    L(vkAllocateMemory);
    L(vkBindImageMemory);
    L(vkCreateImageView);
    L(vkCreateFramebuffer);
    L(vkCreateBuffer);
    L(vkGetBufferMemoryRequirements);
    L(vkBindBufferMemory);
    L(vkMapMemory);
    L(vkUnmapMemory);
    L(vkBeginCommandBuffer);
    L(vkEndCommandBuffer);
    L(vkCmdBeginRenderPass);
    L(vkCmdEndRenderPass);
    L(vkCmdBindPipeline);
    L(vkCmdBindDescriptorSets);
    L(vkCmdDraw);
    L(vkCmdDispatch);
    L(vkCmdPipelineBarrier);
    L(vkCmdCopyImageToBuffer);
    L(vkQueueSubmit);
    L(vkQueueWaitIdle);
    L(vkDeviceWaitIdle);

    uint32_t ndev = 4; VkPhysicalDevice pdevs[4];
    CHK(p_vkEnumeratePhysicalDevices(inst, &ndev, pdevs));
    VkPhysicalDevice pd = pdevs[0];
    VkPhysicalDeviceProperties props; p_vkGetPhysicalDeviceProperties(pd, &props);
    printf("GPU: %s\n", props.deviceName);
    VkPhysicalDeviceMemoryProperties mp; p_vkGetPhysicalDeviceMemoryProperties(pd, &mp);

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = 0, .queueCount = 1, .pQueuePriorities = &prio };
    const char *dexts[] = { "VK_ANDROID_external_memory_android_hardware_buffer", "VK_KHR_external_memory", "VK_KHR_dedicated_allocation", "VK_KHR_get_memory_requirements2", "VK_KHR_sampler_ycbcr_conversion" };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .enabledExtensionCount = 5, .ppEnabledExtensionNames = dexts };
    VkDevice dev; CHK(p_vkCreateDevice(pd, &dci, NULL, &dev));
    PFN_vkGetAndroidHardwareBufferPropertiesANDROID p_vkGetAHBProps =
        (PFN_vkGetAndroidHardwareBufferPropertiesANDROID)get_ipa(inst, "vkGetAndroidHardwareBufferPropertiesANDROID");

    VkQueue q; p_vkGetDeviceQueue(dev, 0, 0, &q);
    VkCommandPool pool;
    VkCommandPoolCreateInfo cpci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT };
    CHK(p_vkCreateCommandPool(dev, &cpci, NULL, &pool));
    VkCommandBuffer cmd;
    VkCommandBufferAllocateInfo cbai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
    CHK(p_vkAllocateCommandBuffers(dev, &cbai, &cmd));

    // Shaders
    VkShaderModule vs, fs, cs;
    VkShaderModuleCreateInfo sm_v = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(tri_vert_spv), .pCode = tri_vert_spv };
    VkShaderModuleCreateInfo sm_f = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(tri_frag_spv), .pCode = tri_frag_spv };
    VkShaderModuleCreateInfo sm_c = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(fill_comp_spv), .pCode = fill_comp_spv };
    CHK(p_vkCreateShaderModule(dev, &sm_v, NULL, &vs));
    CHK(p_vkCreateShaderModule(dev, &sm_f, NULL, &fs));
    CHK(p_vkCreateShaderModule(dev, &sm_c, NULL, &cs));

    // RenderPass: CLEAR -> COLOR_ATTACHMENT_OPTIMAL -> TRANSFER_SRC_OPTIMAL
    VkAttachmentDescription att = {
        .format = VK_FORMAT_R8G8B8A8_UNORM, .samples = VK_SAMPLE_COUNT_1_BIT,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
    };
    VkAttachmentReference ref = { .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sp = { .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1, .pColorAttachments = &ref };
    VkRenderPass rp;
    VkRenderPassCreateInfo rpci = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &att, .subpassCount = 1, .pSubpasses = &sp };
    CHK(p_vkCreateRenderPass(dev, &rpci, NULL, &rp));

    VkPipelineLayout pl;
    VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    CHK(p_vkCreatePipelineLayout(dev, &plci, NULL, &pl));

    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vs, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fs, .pName = "main" }
    };
    VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkViewport vp = { 0, 0, 128, 128, 0.0f, 1.0f };
    VkRect2D sc = { {0, 0}, {128, 128} };
    VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &vp, .scissorCount = 1, .pScissors = &sc };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState cba = { .colorWriteMask = 0xf };
    VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba };
    VkGraphicsPipelineCreateInfo gpci = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stages,
        .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vps,
        .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cb,
        .layout = pl, .renderPass = rp, .subpass = 0
    };
    VkPipeline gpipe; CHK(p_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpci, NULL, &gpipe));

    // Readback buffer
    VkBuffer buf;
    VkBufferCreateInfo bci = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 128*128*4, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT };
    CHK(p_vkCreateBuffer(dev, &bci, NULL, &buf));
    VkMemoryRequirements br; p_vkGetBufferMemoryRequirements(dev, buf, &br);
    VkMemoryAllocateInfo bmai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = br.size, .memoryTypeIndex = find_mem(&mp, br.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) };
    VkDeviceMemory bmem; CHK(p_vkAllocateMemory(dev, &bmai, NULL, &bmem));
    CHK(p_vkBindBufferMemory(dev, buf, bmem, 0));

    // Test 1: OPTIMAL Image Graphics Draw
    {
        VkImage img;
        VkImageCreateInfo ici2 = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
            .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = {128, 128, 1}, .mipLevels = 1, .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
        };
        CHK(p_vkCreateImage(dev, &ici2, NULL, &img));
        VkMemoryRequirements ir; p_vkGetImageMemoryRequirements(dev, img, &ir);
        VkMemoryAllocateInfo imai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = ir.size, .memoryTypeIndex = find_mem(&mp, ir.memoryTypeBits, 0) };
        VkDeviceMemory imem; CHK(p_vkAllocateMemory(dev, &imai, NULL, &imem));
        CHK(p_vkBindImageMemory(dev, img, imem, 0));
        VkImageView iv;
        VkImageViewCreateInfo ivci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        CHK(p_vkCreateImageView(dev, &ivci, NULL, &iv));
        VkFramebuffer fb;
        VkFramebufferCreateInfo fbci = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp, .attachmentCount = 1, .pAttachments = &iv, .width = 128, .height = 128, .layers = 1 };
        CHK(p_vkCreateFramebuffer(dev, &fbci, NULL, &fb));

        VkCommandBufferBeginInfo cbi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        CHK(p_vkBeginCommandBuffer(cmd, &cbi));
        VkClearValue cv = { .color = { .float32 = {0.1f, 0.2f, 0.3f, 1.0f} } };
        VkRenderPassBeginInfo rpbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp, .framebuffer = fb, .renderArea = {{0,0},{128,128}}, .clearValueCount = 1, .pClearValues = &cv };
        p_vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
        p_vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gpipe);
        p_vkCmdDraw(cmd, 3, 1, 0, 0);
        p_vkCmdEndRenderPass(cmd);
        VkBufferImageCopy bic = { .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {128, 128, 1} };
        p_vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &bic);
        CHK(p_vkEndCommandBuffer(cmd));
        VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd };
        CHK(p_vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE));
        CHK(p_vkQueueWaitIdle(q));
        uint32_t *px; CHK(p_vkMapMemory(dev, bmem, 0, 128*128*4, 0, (void**)&px));
        printf("Test1 OPTIMAL Draw: corner=0x%08x center=0x%08x\n", px[0], px[64*128+64]);
        p_vkUnmapMemory(dev, bmem);
    }

    // Test 2: AHB RenderPass Draw
    {
        AHardwareBuffer_Desc adesc = { 128, 128, 1, AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM, AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, 0, 0, 0 };
        AHardwareBuffer *ahb = NULL;
        if (AHardwareBuffer_allocate(&adesc, &ahb) != 0) { fprintf(stderr, "AHB alloc failed\n"); return 1; }
        AHardwareBuffer_describe(ahb, &adesc);
        printf("AHB stride=%u\n", adesc.stride);

        VkAndroidHardwareBufferPropertiesANDROID ahbp = { .sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID };
        CHK(p_vkGetAHBProps(dev, ahb, &ahbp));
        VkExternalMemoryImageCreateInfo emici = { .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID };
        VkImage img;
        VkImageCreateInfo ici2 = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = &emici, .imageType = VK_IMAGE_TYPE_2D,
            .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = {128, 128, 1}, .mipLevels = 1, .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
        };
        CHK(p_vkCreateImage(dev, &ici2, NULL, &img));
        VkImportAndroidHardwareBufferInfoANDROID iahbi = { .sType = VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID, .buffer = ahb };
        VkMemoryDedicatedAllocateInfo mdai = { .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .pNext = &iahbi, .image = img };
        VkMemoryAllocateInfo imai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &mdai, .allocationSize = ahbp.allocationSize, .memoryTypeIndex = find_mem(&mp, ahbp.memoryTypeBits, 0) };
        VkDeviceMemory imem; CHK(p_vkAllocateMemory(dev, &imai, NULL, &imem));
        CHK(p_vkBindImageMemory(dev, img, imem, 0));
        VkImageView iv;
        VkImageViewCreateInfo ivci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        CHK(p_vkCreateImageView(dev, &ivci, NULL, &iv));
        VkFramebuffer fb;
        VkFramebufferCreateInfo fbci = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp, .attachmentCount = 1, .pAttachments = &iv, .width = 128, .height = 128, .layers = 1 };
        CHK(p_vkCreateFramebuffer(dev, &fbci, NULL, &fb));

        VkCommandBufferBeginInfo cbi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        CHK(p_vkBeginCommandBuffer(cmd, &cbi));
        VkClearValue cv = { .color = { .float32 = {0.1f, 0.2f, 0.3f, 1.0f} } };
        VkRenderPassBeginInfo rpbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp, .framebuffer = fb, .renderArea = {{0,0},{128,128}}, .clearValueCount = 1, .pClearValues = &cv };
        p_vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
        p_vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gpipe);
        p_vkCmdDraw(cmd, 3, 1, 0, 0);
        p_vkCmdEndRenderPass(cmd);
        VkBufferImageCopy bic = { .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {128, 128, 1} };
        p_vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &bic);
        CHK(p_vkEndCommandBuffer(cmd));
        VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd };
        CHK(p_vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE));
        CHK(p_vkQueueWaitIdle(q));
        uint32_t *px; CHK(p_vkMapMemory(dev, bmem, 0, 128*128*4, 0, (void**)&px));
        uint32_t *apx = NULL;
        AHardwareBuffer_lock(ahb, AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, -1, NULL, (void**)&apx);
        printf("Test2 AHB Draw: copy(corner=0x%08x center=0x%08x) lock(corner=0x%08x center=0x%08x)\n",
               px[0], px[64*128+64], apx ? apx[0] : 0, apx ? apx[64*adesc.stride+64] : 0);
        if (apx) AHardwareBuffer_unlock(ahb, NULL);
        p_vkUnmapMemory(dev, bmem);
    }

    // Test 3: Compute dispatch
    {
        VkDescriptorSetLayoutBinding b = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
        VkDescriptorSetLayout dsl;
        VkDescriptorSetLayoutCreateInfo dslci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &b };
        CHK(p_vkCreateDescriptorSetLayout(dev, &dslci, NULL, &dsl));
        VkPipelineLayout cpl;
        VkPipelineLayoutCreateInfo cplci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
        CHK(p_vkCreatePipelineLayout(dev, &cplci, NULL, &cpl));
        VkComputePipelineCreateInfo cpci2 = {
            .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
            .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = cs, .pName = "main" },
            .layout = cpl
        };
        VkPipeline cpipe; CHK(p_vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpci2, NULL, &cpipe));
        VkDescriptorPoolSize dps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
        VkDescriptorPool dpool;
        VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &dps };
        CHK(p_vkCreateDescriptorPool(dev, &dpci, NULL, &dpool));
        VkDescriptorSet ds;
        VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dpool, .descriptorSetCount = 1, .pSetLayouts = &dsl };
        CHK(p_vkAllocateDescriptorSets(dev, &dsai, &ds));
        VkDescriptorBufferInfo dbi = { buf, 0, 128*128*4 };
        VkWriteDescriptorSet wds = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &dbi };
        p_vkUpdateDescriptorSets(dev, 1, &wds, 0, NULL);

        VkCommandBufferBeginInfo cbi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        CHK(p_vkBeginCommandBuffer(cmd, &cbi));
        p_vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, cpipe);
        p_vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, cpl, 0, 1, &ds, 0, NULL);
        p_vkCmdDispatch(cmd, 64, 1, 1);
        CHK(p_vkEndCommandBuffer(cmd));
        VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd };
        CHK(p_vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE));
        CHK(p_vkQueueWaitIdle(q));
        uint32_t *px; CHK(p_vkMapMemory(dev, bmem, 0, 128*128*4, 0, (void**)&px));
        printf("Test3 Compute: px[0]=0x%08x px[63]=0x%08x\n", px[0], px[63]);
        p_vkUnmapMemory(dev, bmem);
    }

    p_vkDeviceWaitIdle(dev);
    printf("ALL DONE\n");
    return 0;
}
