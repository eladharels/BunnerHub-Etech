/*
 * bh_vktest: a tiny "game" for testing bh_vklayer on desktop Linux without a window.
 *
 * It presents a fixed test picture (or a PPM given with -i) to a VK_EXT_headless_surface
 * swapchain, so the layer's larger upscaled swapchain is accepted (an X11 window would call it
 * out of date). Run with a software driver (lavapipe), the layer and the validation layer:
 *
 *   bh_vktest [-w W] [-h H] [-n frames] [-i picture.ppm]
 *
 * See tools/vklayer/test/run.sh, which builds everything in docker and compares FSR 1 and GSR.
 */
#include <vulkan/vulkan.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK(x)                                                              \
    do {                                                                      \
        VkResult r_ = (x);                                                    \
        if (r_ < 0) {                                                         \
            fprintf(stderr, "bh_vktest: %s failed (%d)\n", #x, (int)r_);      \
            exit(1);                                                          \
        }                                                                     \
    } while (0)

static uint32_t W = 640, H = 360;

/* Test picture: a gradient, thin lines at several angles, a checkerboard and small "text" blocks. */
static void make_picture(uint8_t *px) {
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t x = 0; x < W; x++) {
            uint8_t *p = px + 4 * (y * W + x);
            uint8_t r = (uint8_t)(x * 255 / W), g = (uint8_t)(y * 255 / H), b = 96;
            if (x < W / 3 && y < H / 2 && ((x / 4) + (y / 4)) % 2) r = g = b = 230;
            int dx = (int)x - (int)W / 2, dy = (int)y - (int)H / 2;
            if (dx > 0 && (abs(dy * 3 - dx) < 2 || abs(dy - dx) < 1 || abs(dy * 7 - dx * 2) < 4)) r = g = b = 255;
            if (y > H * 3 / 4 && x > W / 10 && x < W * 9 / 10 && (x / 3) % 3 && (y / 3) % 2 && (x * 7 + y) % 11 > 3)
                r = g = b = 20;
            p[0] = r, p[1] = g, p[2] = b, p[3] = 255;
        }
}

static int read_ppm(const char *path, uint8_t **out) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    unsigned w, h, maxv;
    if (fscanf(f, "P6 %u %u %u", &w, &h, &maxv) != 3 || maxv != 255) return fclose(f), 0;
    fgetc(f);
    W = w, H = h;
    uint8_t *rgb = malloc((size_t)w * h * 3), *px = malloc((size_t)w * h * 4);
    if (fread(rgb, 3, (size_t)w * h, f) != (size_t)w * h) return fclose(f), 0;
    fclose(f);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        px[4 * i] = rgb[3 * i], px[4 * i + 1] = rgb[3 * i + 1], px[4 * i + 2] = rgb[3 * i + 2], px[4 * i + 3] = 255;
    }
    free(rgb);
    *out = px;
    return 1;
}

int main(int argc, char **argv) {
    uint32_t frames = 300;
    const char *ppm = NULL;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "-w")) W = (uint32_t)atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "-h")) H = (uint32_t)atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "-n")) frames = (uint32_t)atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "-i")) ppm = argv[i + 1];
    }
    uint8_t *px = NULL;
    if (ppm) {
        if (!read_ppm(ppm, &px)) { fprintf(stderr, "bh_vktest: can't read %s (binary PPM)\n", ppm); return 1; }
    } else {
        px = malloc((size_t)W * H * 4);
        make_picture(px);
    }

    const char *iext[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME};
    VkApplicationInfo ai = {VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "bh_vktest", 1, "bh_vktest", 1, VK_API_VERSION_1_1};
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &ai;
    ici.enabledExtensionCount = 2;
    ici.ppEnabledExtensionNames = iext;
    VkInstance inst;
    CHECK(vkCreateInstance(&ici, NULL, &inst));
    PFN_vkCreateHeadlessSurfaceEXT mk = (PFN_vkCreateHeadlessSurfaceEXT)vkGetInstanceProcAddr(inst, "vkCreateHeadlessSurfaceEXT");
    VkHeadlessSurfaceCreateInfoEXT hci = {VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT};
    VkSurfaceKHR surf;
    CHECK(mk(inst, &hci, NULL, &surf));

    uint32_t n = 1;
    VkPhysicalDevice phys;
    vkEnumeratePhysicalDevices(inst, &n, &phys);
    float prio = 1;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio};
    const char *dext[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = dext;
    VkDevice dev;
    CHECK(vkCreateDevice(phys, &dci, NULL, &dev));
    VkQueue q;
    vkGetDeviceQueue(dev, 0, 0, &q);

    VkSwapchainKHR sc = VK_NULL_HANDLE;
    VkImage imgs[8];
    uint32_t count = 0;
    VkSwapchainCreateInfoKHR sci = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sci.surface = surf;
    sci.minImageCount = 4; /* lavapipe's headless surface asks for 4 */
    sci.imageFormat = VK_FORMAT_B8G8R8A8_UNORM; /* the usual Android/DXVK format; BGRA tests the channel order */
    sci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    sci.imageExtent.width = W;
    sci.imageExtent.height = H;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    sci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    sci.clipped = VK_TRUE;

    /* The picture in a host-visible buffer, BGRA like the swapchain. */
    VkBufferCreateInfo bci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = (VkDeviceSize)W * H * 4;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VkBuffer buf;
    CHECK(vkCreateBuffer(dev, &bci, NULL, &buf));
    VkMemoryRequirements mr;
    vkGetBufferMemoryRequirements(dev, buf, &mr);
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    uint32_t type = 0;
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((mr.memoryTypeBits >> i & 1) && (mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) &&
            (mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) { type = i; break; }
    VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, type};
    VkDeviceMemory mem;
    CHECK(vkAllocateMemory(dev, &mai, NULL, &mem));
    CHECK(vkBindBufferMemory(dev, buf, mem, 0));
    uint8_t *map;
    CHECK(vkMapMemory(dev, mem, 0, bci.size, 0, (void **)&map));
    for (size_t i = 0; i < (size_t)W * H; i++)
        map[4 * i] = px[4 * i + 2], map[4 * i + 1] = px[4 * i + 1], map[4 * i + 2] = px[4 * i], map[4 * i + 3] = 255;

    VkCommandPoolCreateInfo cpci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool pool;
    CHECK(vkCreateCommandPool(dev, &cpci, NULL, &pool));
    VkCommandBuffer cb;
    VkCommandBufferAllocateInfo cbai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, pool,
                                        VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    CHECK(vkAllocateCommandBuffers(dev, &cbai, &cb));
    VkSemaphoreCreateInfo semci = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkSemaphore acquired, rendered;
    CHECK(vkCreateSemaphore(dev, &semci, NULL, &acquired));
    CHECK(vkCreateSemaphore(dev, &semci, NULL, &rendered));
    VkFenceCreateInfo fci = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence;
    CHECK(vkCreateFence(dev, &fci, NULL, &fence));

    uint32_t created = 0, presented = 0;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (uint32_t f = 0; f < frames; f++) {
        if (!sc) {
            sci.oldSwapchain = VK_NULL_HANDLE;
            CHECK(vkCreateSwapchainKHR(dev, &sci, NULL, &sc));
            count = 8;
            CHECK(vkGetSwapchainImagesKHR(dev, sc, &count, imgs));
            created++;
        }
        uint32_t idx;
        VkResult r = vkAcquireNextImageKHR(dev, sc, UINT64_MAX, acquired, VK_NULL_HANDLE, &idx);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) {
            vkDeviceWaitIdle(dev);
            vkDestroySwapchainKHR(dev, sc, NULL);
            sc = VK_NULL_HANDLE;
            continue;
        }
        CHECK(r);
        vkResetCommandBuffer(cb, 0);
        VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cb, &bi);
        VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = imgs[idx];
        b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.levelCount = b.subresourceRange.layerCount = 1;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL,
                             1, &b);
        VkBufferImageCopy c;
        memset(&c, 0, sizeof c);
        c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        c.imageSubresource.layerCount = 1;
        c.imageExtent.width = W;
        c.imageExtent.height = H;
        c.imageExtent.depth = 1;
        vkCmdCopyBufferToImage(cb, buf, imgs[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = 0;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0,
                             NULL, 1, &b);
        vkEndCommandBuffer(cb);
        VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 1, &acquired, &stage, 1, &cb, 1, &rendered};
        CHECK(vkQueueSubmit(q, 1, &si, fence));
        VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, NULL, 1, &rendered, 1, &sc, &idx, NULL};
        r = vkQueuePresentKHR(q, &pi);
        vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX);
        vkResetFences(dev, 1, &fence);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) {
            vkDeviceWaitIdle(dev);
            vkDestroySwapchainKHR(dev, sc, NULL);
            sc = VK_NULL_HANDLE;
            continue;
        }
        CHECK(r);
        presented++;
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double s = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
    printf("bh_vktest: %ux%u, %u frames presented in %.2f s (%.1f fps), %u swapchain(s) created\n", W, H, presented,
           s, presented / s, created);
    vkDeviceWaitIdle(dev);
    if (sc) vkDestroySwapchainKHR(dev, sc, NULL);
    vkDestroyFence(dev, fence, NULL);
    vkDestroySemaphore(dev, acquired, NULL);
    vkDestroySemaphore(dev, rendered, NULL);
    vkDestroyCommandPool(dev, pool, NULL);
    vkUnmapMemory(dev, mem);
    vkDestroyBuffer(dev, buf, NULL);
    vkFreeMemory(dev, mem, NULL);
    vkDestroyDevice(dev, NULL);
    vkDestroySurfaceKHR(inst, surf, NULL);
    vkDestroyInstance(inst, NULL);
    free(px);
    return 0;
}
