#include <volk.h>

#include "shaders/triangle_spirv.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr auto required_api = VK_API_VERSION_1_3;
// Use the extension name without opting in to the Vulkan beta API declarations.
constexpr auto portability_subset = "VK_KHR_portability_subset";

using Rgba = std::array<unsigned char, 4>;
using ShaderColor = std::array<float, 4>;
static_assert(sizeof(ShaderColor) == 16);

constexpr VkExtent2D frame_size{4, 4};
constexpr std::size_t rgb_channels = 3;
using RgbFrame = std::array<unsigned char, frame_size.width * frame_size.height * rgb_channels>;

struct TestColors {
    Rgba background{255, 0, 255, 255};
    Rgba triangle{0, 255, 0, 255};
};

bool parse_color(std::string_view text, Rgba& color)
{
    if (text.size() != color.size() * 2) {
        return false;
    }
    for (std::size_t channel = 0; channel < color.size(); ++channel) {
        const char* first = text.data() + channel * 2;
        const char* last = first + 2;
        const auto [end, error] = std::from_chars(first, last, color[channel], 16);
        if (error != std::errc{} || end != last) {
            return false;
        }
    }
    return true;
}

ShaderColor normalize_color(const Rgba& color)
{
    ShaderColor normalized{};
    std::ranges::transform(color, normalized.begin(), [](unsigned char channel) {
        return static_cast<float>(channel) / 255.0F;
    });
    return normalized;
}

std::string api_version(std::uint32_t version)
{
    return std::to_string(VK_API_VERSION_MAJOR(version)) + "." +
           std::to_string(VK_API_VERSION_MINOR(version)) + "." +
           std::to_string(VK_API_VERSION_PATCH(version));
}

bool supports_required_api(std::uint32_t version)
{
    return VK_API_VERSION_VARIANT(version) == VK_API_VERSION_VARIANT(required_api) &&
           version >= required_api;
}

void check(VkResult result, std::string_view operation)
{
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::string(operation) +
                                 " returned VkResult " + std::to_string(result));
    }
}

template <typename Entry, typename Enumerate>
std::vector<Entry> enumerate(Enumerate list)
{
    std::uint32_t count = 0;
    std::vector<Entry> entries;
    VkResult result;
    do {
        check(list(&count, nullptr), "Vulkan enumeration count");
        entries.resize(count);
        if (count == 0) {
            return entries;
        }
        result = list(&count, entries.data());
    } while (result == VK_INCOMPLETE);
    check(result, "Vulkan enumeration");
    entries.resize(count);
    return entries;
}

bool has_extension(const std::vector<VkExtensionProperties>& extensions, std::string_view name)
{
    return std::ranges::any_of(extensions, [name](const VkExtensionProperties& extension) {
        return name == extension.extensionName;
    });
}

struct Instance {
    VkInstance handle = VK_NULL_HANDLE;

    ~Instance()
    {
        if (handle != VK_NULL_HANDLE) {
            vkDestroyInstance(handle, nullptr);
        }
    }
};

struct ProbeResources {
    VkDevice device = VK_NULL_HANDLE;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory image_memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkBuffer readback = VK_NULL_HANDLE;
    VkDeviceMemory readback_memory = VK_NULL_HANDLE;
    VkCommandPool commands = VK_NULL_HANDLE;
    VkShaderModule vertex_shader = VK_NULL_HANDLE;
    VkShaderModule fragment_shader = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    void* mapped = nullptr;

    ~ProbeResources()
    {
        if (device == VK_NULL_HANDLE) {
            return;
        }
        if (mapped != nullptr) {
            vkUnmapMemory(device, readback_memory);
        }
        vkDestroyCommandPool(device, commands, nullptr);
        vkDestroyPipeline(device, pipeline, nullptr);
        vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
        vkDestroyShaderModule(device, fragment_shader, nullptr);
        vkDestroyShaderModule(device, vertex_shader, nullptr);
        vkDestroyBuffer(device, readback, nullptr);
        vkFreeMemory(device, readback_memory, nullptr);
        vkDestroyImageView(device, view, nullptr);
        vkDestroyImage(device, image, nullptr);
        vkFreeMemory(device, image_memory, nullptr);
        vkDestroyDevice(device, nullptr);
    }
};

VkDeviceMemory allocate(VkPhysicalDevice physical, VkDevice device,
                        const VkMemoryRequirements& requirements, VkMemoryPropertyFlags required)
{
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(physical, &memory);
    for (std::uint32_t index = 0; index < memory.memoryTypeCount; ++index) {
        if ((requirements.memoryTypeBits & (1U << index)) == 0 ||
            (memory.memoryTypes[index].propertyFlags & required) != required) {
            continue;
        }
        VkMemoryAllocateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        info.allocationSize = requirements.size;
        info.memoryTypeIndex = index;
        VkDeviceMemory allocation = VK_NULL_HANDLE;
        check(vkAllocateMemory(device, &info, nullptr, &allocation), "vkAllocateMemory");
        return allocation;
    }
    throw std::runtime_error("No compatible Vulkan memory type");
}

void image_barrier(VkCommandBuffer commands, VkImage image, bool to_attachment)
{
    VkImageMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    if (to_attachment) {
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    } else {
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    }
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);
}

VkShaderModule create_shader(VkDevice device, std::span<const std::uint32_t> code)
{
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = code.size_bytes();
    info.pCode = code.data();
    VkShaderModule shader = VK_NULL_HANDLE;
    check(vkCreateShaderModule(device, &info, nullptr, &shader), "vkCreateShaderModule");
    return shader;
}

void create_triangle_pipeline(ProbeResources& resources, VkExtent2D extent, VkFormat format)
{
    const auto device = resources.device;
    resources.vertex_shader = create_shader(device, triangle_spirv::vertex);
    resources.fragment_shader = create_shader(device, triangle_spirv::fragment);

    std::array<VkPipelineShaderStageCreateInfo, 2> shaders{};
    shaders[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    shaders[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    shaders[0].module = resources.vertex_shader;
    shaders[0].pName = "main";
    shaders[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    shaders[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    shaders[1].module = resources.fragment_shader;
    shaders[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vertices{};
    vertices.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    const VkViewport viewport{
        0, 0, static_cast<float>(extent.width), static_cast<float>(extent.height), 0, 1
    };
    const VkRect2D scissor{{0, 0}, extent};
    VkPipelineViewportStateCreateInfo viewport_state{};
    viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport_state.viewportCount = 1;
    viewport_state.pViewports = &viewport;
    viewport_state.scissorCount = 1;
    viewport_state.pScissors = &scissor;

    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.lineWidth = 1.0F;

    VkPipelineMultisampleStateCreateInfo samples{};
    samples.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState blend_attachment{};
    blend_attachment.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo color{};
    color.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    color.attachmentCount = 1;
    color.pAttachments = &blend_attachment;

    const VkPushConstantRange shader_color{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ShaderColor)};
    VkPipelineLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &shader_color;
    check(vkCreatePipelineLayout(device, &layout, nullptr, &resources.pipeline_layout),
          "vkCreatePipelineLayout");

    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &format;

    VkGraphicsPipelineCreateInfo pipeline{};
    pipeline.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline.pNext = &rendering;
    pipeline.stageCount = static_cast<std::uint32_t>(shaders.size());
    pipeline.pStages = shaders.data();
    pipeline.pVertexInputState = &vertices;
    pipeline.pInputAssemblyState = &assembly;
    pipeline.pViewportState = &viewport_state;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &samples;
    pipeline.pColorBlendState = &color;
    pipeline.layout = resources.pipeline_layout;
    check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipeline, nullptr,
                                    &resources.pipeline), "vkCreateGraphicsPipelines");
}

void draw_and_read(ProbeResources& resources, VkPhysicalDevice physical, std::uint32_t family,
                   const TestColors& colors, RgbFrame& frame)
{
    const auto byte_count = frame_size.width * frame_size.height * colors.background.size();
    const auto device = resources.device;

    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    image_info.extent = {frame_size.width, frame_size.height, 1};
    image_info.mipLevels = 1;
    image_info.arrayLayers = 1;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    check(vkCreateImage(device, &image_info, nullptr, &resources.image), "vkCreateImage");

    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device, resources.image, &requirements);
    resources.image_memory = allocate(physical, device, requirements, 0);
    check(vkBindImageMemory(device, resources.image, resources.image_memory, 0), "vkBindImageMemory");

    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = resources.image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = image_info.format;
    view_info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    check(vkCreateImageView(device, &view_info, nullptr, &resources.view), "vkCreateImageView");
    create_triangle_pipeline(resources, frame_size, image_info.format);

    VkBufferCreateInfo buffer_info{};
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = byte_count;
    buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    check(vkCreateBuffer(device, &buffer_info, nullptr, &resources.readback), "vkCreateBuffer");
    vkGetBufferMemoryRequirements(device, resources.readback, &requirements);
    resources.readback_memory = allocate(physical, device, requirements, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    check(vkBindBufferMemory(device, resources.readback, resources.readback_memory, 0), "vkBindBufferMemory");

    VkCommandPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.queueFamilyIndex = family;
    check(vkCreateCommandPool(device, &pool_info, nullptr, &resources.commands), "vkCreateCommandPool");

    VkCommandBufferAllocateInfo command_info{};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    command_info.commandPool = resources.commands;
    command_info.commandBufferCount = 1;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    check(vkAllocateCommandBuffers(device, &command_info, &commands), "vkAllocateCommandBuffers");

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer");
    image_barrier(commands, resources.image, true);

    VkRenderingAttachmentInfo attachment{};
    attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    attachment.imageView = resources.view;
    attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    std::ranges::copy(normalize_color(colors.background), attachment.clearValue.color.float32);

    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea.extent = frame_size;
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &attachment;
    vkCmdBeginRendering(commands, &rendering);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, resources.pipeline);
    const auto triangle = normalize_color(colors.triangle);
    vkCmdPushConstants(commands, resources.pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(ShaderColor), triangle.data());
    vkCmdDraw(commands, 3, 1, 0, 0);
    vkCmdEndRendering(commands);
    image_barrier(commands, resources.image, false);

    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = image_info.extent;
    vkCmdCopyImageToBuffer(commands, resources.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           resources.readback, 1, &copy);

    VkMemoryBarrier2 host_barrier{};
    host_barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    host_barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    host_barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    host_barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    host_barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    VkDependencyInfo host_dependency{};
    host_dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    host_dependency.memoryBarrierCount = 1;
    host_dependency.pMemoryBarriers = &host_barrier;
    vkCmdPipelineBarrier2(commands, &host_dependency);
    check(vkEndCommandBuffer(commands), "vkEndCommandBuffer");

    VkQueue queue = VK_NULL_HANDLE;
    vkGetDeviceQueue(device, family, 0, &queue);
    VkCommandBufferSubmitInfo command_submit{};
    command_submit.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    command_submit.commandBuffer = commands;
    VkSubmitInfo2 submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &command_submit;
    check(vkQueueSubmit2(queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit2");
    check(vkQueueWaitIdle(queue), "vkQueueWaitIdle");

    check(vkMapMemory(device, resources.readback_memory, 0, VK_WHOLE_SIZE, 0, &resources.mapped),
          "vkMapMemory");
    VkMappedMemoryRange range{};
    range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    range.memory = resources.readback_memory;
    range.size = VK_WHOLE_SIZE;
    check(vkInvalidateMappedMemoryRanges(device, 1, &range), "vkInvalidateMappedMemoryRanges");
    const auto* bytes = static_cast<const unsigned char*>(resources.mapped);
    RgbFrame verified{};
    for (std::uint32_t y = 0; y < frame_size.height; ++y) {
        for (std::uint32_t x = 0; x < frame_size.width; ++x) {
            // The diagonal is at window-coordinate x+y=3.5. Pixel centers add 1.
            const auto& expected = x + y <= 2 ? colors.triangle : colors.background;
            const auto pixel_index = y * frame_size.width + x;
            const auto offset = pixel_index * expected.size();
            if (!std::equal(expected.begin(), expected.end(), bytes + offset)) {
                throw std::runtime_error("Unexpected offscreen RGBA pixel at x=" +
                                         std::to_string(x) + ", y=" + std::to_string(y));
            }
            std::copy_n(bytes + offset, rgb_channels, verified.data() + pixel_index * rgb_channels);
        }
    }
    frame = verified;
}

void write_ppm(const std::filesystem::path& output, const RgbFrame& frame)
{
    const auto header = "P6\n" + std::to_string(frame_size.width) + " " +
                        std::to_string(frame_size.height) + "\n255\n";
    std::ofstream stream(output, std::ios::binary | std::ios::noreplace);
    if (!stream) {
        throw std::runtime_error("Cannot create PPM output " + output.string() +
                                 ". The destination must be writable and must not exist.");
    }
    stream.write(header.data(), static_cast<std::streamsize>(header.size()));
    stream.write(reinterpret_cast<const char*>(frame.data()), static_cast<std::streamsize>(frame.size()));
    stream.close();
    if (!stream) {
        std::error_code cleanup_error;
        std::filesystem::remove(output, cleanup_error);
        const auto reason = cleanup_error ? ". Could not remove the incomplete file." : "";
        throw std::runtime_error("Cannot write PPM output " + output.string() + reason);
    }
}

struct Unavailable : std::runtime_error {
    using std::runtime_error::runtime_error;
};
void probe_device(VkPhysicalDevice physical_device, const TestColors* self_test, RgbFrame& frame)
{
    std::uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical_device, &family_count, nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(physical_device, &family_count, families.data());
    families.resize(family_count);

    const auto graphics = std::ranges::find_if(families, [](const VkQueueFamilyProperties& family) {
        return family.queueCount > 0 && (family.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
    });
    if (graphics == families.end()) {
        throw Unavailable("no graphics queue family");
    }

    const auto extensions = enumerate<VkExtensionProperties>([physical_device](auto count, auto entries) {
        return vkEnumerateDeviceExtensionProperties(physical_device, nullptr, count, entries);
    });
    const bool has_portability = has_extension(extensions, portability_subset);

    const float priority = 1.0F;
    VkDeviceQueueCreateInfo queue_info{};
    queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue_info.queueFamilyIndex = static_cast<std::uint32_t>(graphics - families.begin());
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &priority;

    VkDeviceCreateInfo device_info{};
    device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    device_info.queueCreateInfoCount = 1;
    device_info.pQueueCreateInfos = &queue_info;
    if (has_portability) {
        device_info.enabledExtensionCount = 1;
        device_info.ppEnabledExtensionNames = &portability_subset;
    }

    VkPhysicalDeviceVulkan13Features features{};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    if (self_test) {
        VkPhysicalDeviceFeatures2 available{};
        available.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        available.pNext = &features;
        vkGetPhysicalDeviceFeatures2(physical_device, &available);
        if (!features.dynamicRendering || !features.synchronization2) {
            throw Unavailable("dynamic rendering and synchronization2 are required for the offscreen test");
        }
        features = {};
        features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        features.dynamicRendering = VK_TRUE;
        features.synchronization2 = VK_TRUE;
        device_info.pNext = &features;
    }

    ProbeResources resources;
    check(vkCreateDevice(physical_device, &device_info, nullptr, &resources.device), "vkCreateDevice");
    volkLoadDevice(resources.device);
    if (self_test) {
        draw_and_read(resources, physical_device, queue_info.queueFamilyIndex, *self_test, frame);
    }
}

int run(const TestColors* self_test, const std::filesystem::path& output)
{
    if (volkInitialize() != VK_SUCCESS) {
        throw Unavailable("The Vulkan loader could not be opened");
    }
    const auto version = volkGetInstanceVersion();
    if (!supports_required_api(version)) {
        throw Unavailable("Vulkan 1.3 loader required. Found " + api_version(version));
    }
    std::cout << "Vulkan loader " << api_version(version) << '\n';

    const auto extensions = enumerate<VkExtensionProperties>([](auto count, auto entries) {
        return vkEnumerateInstanceExtensionProperties(nullptr, count, entries);
    });
    constexpr auto portability_enumeration = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;

    VkApplicationInfo application{};
    application.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    application.pApplicationName = "AV-Flipper Vulkan probe";
    application.apiVersion = required_api;

    VkInstanceCreateInfo instance_info{};
    instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instance_info.pApplicationInfo = &application;
    if (has_extension(extensions, portability_enumeration)) {
        instance_info.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
        instance_info.enabledExtensionCount = 1;
        instance_info.ppEnabledExtensionNames = &portability_enumeration;
    }

    Instance instance;
    const auto created = vkCreateInstance(&instance_info, nullptr, &instance.handle);
    if (created == VK_ERROR_INCOMPATIBLE_DRIVER) {
        throw Unavailable("The Vulkan loader could not connect to a compatible driver");
    }
    check(created, "vkCreateInstance");
    volkLoadInstance(instance.handle);

    const auto devices = enumerate<VkPhysicalDevice>([&instance](auto count, auto entries) {
        return vkEnumeratePhysicalDevices(instance.handle, count, entries);
    });
    bool found = false;
    bool failed = false;
    RgbFrame frame{};
    for (const auto device : devices) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(device, &properties);
        const auto label = std::string(properties.deviceName) + " (Vulkan " +
                           api_version(properties.apiVersion) + ")";
        if (!supports_required_api(properties.apiVersion)) {
            std::cout << label << " requires a newer Vulkan driver\n";
            continue;
        }

        try {
            probe_device(device, self_test, frame);
            std::cout << label << " opened a Vulkan 1.3 graphics device\n";
            if (self_test) {
                std::cout << "Verified 6 triangle pixels and 10 background pixels from an offscreen Vulkan 1.3 draw\n";
            }
            found = true;
        } catch (const Unavailable& error) {
            std::cout << label << " unavailable. " << error.what() << '\n';
        } catch (const std::runtime_error& error) {
            failed = true;
            std::cerr << label << " could not open a graphics device. " << error.what() << '\n';
        }
    }
    if (failed && !found) {
        throw std::runtime_error("No Vulkan 1.3 graphics device could be opened");
    }
    if (!found) {
        throw Unavailable("No Vulkan 1.3 graphics device meets the probe requirements");
    }
    if (!output.empty()) {
        write_ppm(output, frame);
    }
    return 0;
}

} // namespace

int main(int argc, char* argv[])
{
    TestColors colors;
    const TestColors* self_test = nullptr;
    std::filesystem::path output;
    if (argc == 2 && std::string_view(argv[1]) == "--self-test") {
        self_test = &colors;
    } else if ((argc == 4 || argc == 6) && std::string_view(argv[1]) == "--self-test-colors") {
        if (argc == 6) {
            if (std::string_view(argv[4]) != "--output" || std::string_view(argv[5]).empty()) {
                std::cerr << "Expected --output followed by a file path\n";
                return 2;
            }
            output = argv[5];
        }
        if (!parse_color(argv[2], colors.background) || !parse_color(argv[3], colors.triangle)) {
            std::cerr << "Expected two RRGGBBAA colors (eight hexadecimal digits each)\n";
            return 2;
        }
        self_test = &colors;
    } else if (argc != 1) {
        std::cerr << "Usage: av-flipper-vulkan [--self-test | --self-test-colors RRGGBBAA RRGGBBAA"
                     " [--output <path.ppm>]]\n";
        return 2;
    }

    try {
        return run(self_test, output);
    } catch (const Unavailable& error) {
        std::cerr << "Vulkan device unavailable. " << error.what() << '\n';
        return self_test ? 77 : 1;
    } catch (const std::exception& error) {
        std::cerr << "Vulkan probe failed. " << error.what() << '\n';
        return 1;
    }
}
