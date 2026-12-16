/* SPDX-License-Identifier: GPL-3.0-or-later
 * Minimal test of importing the exact Android dma-buf into Turnip Vulkan.
 * No command buffer is submitted and the imported image is never written.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vulkan/vulkan.h>

enum { CTRL_MSG_PRODUCER_HELLO = 2, CTRL_MSG_SCREEN_INFO = 7, CTRL_MSG_PICKUP_FDS = 9,
       CTRL_MSG_FDS_READY = 10, DATA_MSG_BUFS_READY = 200, MAX_BUFS = 8, HELLO_FDS = 5 };
struct ctrl_msg { uint32_t type, size; } __attribute__((packed));
struct screen_info { uint32_t width, height, format, refresh; } __attribute__((packed));
struct data_msg { uint32_t type, size; } __attribute__((packed));
struct buf_info { uint32_t stride, width, height, format; uint64_t modifier; uint32_t offset; } __attribute__((packed));

static int read_all(int fd, void *p, size_t n) { for (unsigned char *b = p; n;) { ssize_t r = read(fd, b, n); if (r <= 0) return -1; b += r; n -= (size_t)r; } return 0; }
static int send_plain(int fd, const void *p, size_t n) { return send(fd, p, n, MSG_NOSIGNAL) == (ssize_t)n ? 0 : -1; }
static int recv_fds(int fd, void *p, size_t n, int *fds, size_t cap, size_t *count)
{
    struct iovec iov = { .iov_base = p, .iov_len = n };
    char control[CMSG_SPACE(sizeof(int) * MAX_BUFS)] = {0};
    struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = control, .msg_controllen = sizeof(control) };
    if (recvmsg(fd, &msg, MSG_CMSG_CLOEXEC) != (ssize_t)n || (msg.msg_flags & (MSG_CTRUNC | MSG_TRUNC))) return -1;
    *count = 0;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
            *count = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            if (*count > cap) return -1;
            memcpy(fds, CMSG_DATA(c), *count * sizeof(int));
            return 0;
        }
    }
    return 0;
}
static int connect_socket(const char *path)
{
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    if (strlen(path) >= sizeof(a.sun_path)) return -1;
    memcpy(a.sun_path, path, strlen(path) + 1);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0 || connect(fd, (struct sockaddr *)&a, sizeof(a))) { if (fd >= 0) close(fd); return -1; }
    return fd;
}
static void close_many(int *fds, size_t n) { while (n) close(fds[--n]); }
static int has_extension(VkPhysicalDevice physical, const char *name)
{
    uint32_t count = 0; vkEnumerateDeviceExtensionProperties(physical, NULL, &count, NULL);
    VkExtensionProperties *props = calloc(count, sizeof(*props));
    if (!props) return 0;
    vkEnumerateDeviceExtensionProperties(physical, NULL, &count, props);
    int found = 0; for (uint32_t i = 0; i < count; i++) if (!strcmp(props[i].extensionName, name)) { found = 1; break; }
    free(props); return found;
}
static void report_result(const char *what, VkResult result) { printf("%s=%d (%s)\n", what, result, result == VK_SUCCESS ? "VK_SUCCESS" : "VK_ERROR"); }

static int import_one(int dmafd, const struct buf_info *info)
{
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "anland-vulkan-import-probe", .apiVersion = VK_API_VERSION_1_1 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    VkInstance instance;
    VkResult r = vkCreateInstance(&ici, NULL, &instance);
    report_result("VK_CREATE_INSTANCE", r); if (r != VK_SUCCESS) return 1;
    uint32_t physical_count = 0; vkEnumeratePhysicalDevices(instance, &physical_count, NULL);
    if (!physical_count) { puts("VK_PHYSICAL_DEVICE=none"); vkDestroyInstance(instance, NULL); return 1; }
    VkPhysicalDevice physicals[8]; if (physical_count > 8) physical_count = 8;
    vkEnumeratePhysicalDevices(instance, &physical_count, physicals);
    VkPhysicalDevice physical = physicals[0];
    VkPhysicalDeviceProperties props; vkGetPhysicalDeviceProperties(physical, &props);
    printf("VK_DEVICE=%s api=%u.%u.%u\n", props.deviceName, VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion), VK_VERSION_PATCH(props.apiVersion));
    const char *required[] = { VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME, VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME, VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME };
    for (size_t i = 0; i < sizeof(required) / sizeof(required[0]); i++) {
        printf("VK_EXTENSION %s=%s\n", required[i], has_extension(physical, required[i]) ? "yes" : "no");
        if (!has_extension(physical, required[i])) { vkDestroyInstance(instance, NULL); return 1; }
    }
    uint32_t queue_count = 0; vkGetPhysicalDeviceQueueFamilyProperties(physical, &queue_count, NULL);
    VkQueueFamilyProperties queues[32]; if (queue_count > 32) queue_count = 32;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &queue_count, queues);
    uint32_t queue_family = UINT32_MAX;
    for (uint32_t i = 0; i < queue_count; i++) if (queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { queue_family = i; break; }
    if (queue_family == UINT32_MAX) { puts("VK_QUEUE=none"); vkDestroyInstance(instance, NULL); return 1; }
    float priority = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = queue_family, .queueCount = 1, .pQueuePriorities = &priority };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
                               .enabledExtensionCount = (uint32_t)(sizeof(required) / sizeof(required[0])), .ppEnabledExtensionNames = required };
    VkDevice device; r = vkCreateDevice(physical, &dci, NULL, &device); report_result("VK_CREATE_DEVICE", r);
    if (r != VK_SUCCESS) { vkDestroyInstance(instance, NULL); return 1; }

    VkExternalMemoryImageCreateInfo external = { .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT };
    VkSubresourceLayout plane = { .offset = info->offset, .size = (VkDeviceSize)info->stride * info->height, .rowPitch = info->stride };
    VkImageDrmFormatModifierExplicitCreateInfoEXT modifier = { .sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT,
        .drmFormatModifier = info->modifier, .drmFormatModifierPlaneCount = 1, .pPlaneLayouts = &plane, .pNext = &external };
    VkImageCreateInfo image_info = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = &modifier,
        .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = { info->width, info->height, 1 }, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
    VkImage image; r = vkCreateImage(device, &image_info, NULL, &image); report_result("VK_CREATE_DRM_IMAGE", r);
    if (r != VK_SUCCESS) { vkDestroyDevice(device, NULL); vkDestroyInstance(instance, NULL); return 1; }
    VkMemoryRequirements req; vkGetImageMemoryRequirements(device, image, &req);
    printf("VK_MEMORY_REQUIREMENTS size=%" PRIu64 " align=%" PRIu64 " types=0x%x\n", (uint64_t)req.size, (uint64_t)req.alignment, req.memoryTypeBits);
    uint32_t type_index = UINT32_MAX; VkPhysicalDeviceMemoryProperties memories; vkGetPhysicalDeviceMemoryProperties(physical, &memories);
    for (uint32_t i = 0; i < memories.memoryTypeCount; i++) if (req.memoryTypeBits & (1u << i)) { type_index = i; break; }
    if (type_index == UINT32_MAX) { puts("VK_MEMORY_TYPE=none"); vkDestroyImage(device, image, NULL); vkDestroyDevice(device, NULL); vkDestroyInstance(instance, NULL); return 1; }
    int import_fd = dup(dmafd);
    VkImportMemoryFdInfoKHR import = { .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR, .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, .fd = import_fd };
    VkMemoryDedicatedAllocateInfo dedicated = { .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .image = image, .pNext = &import };
    VkMemoryAllocateInfo allocation = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &dedicated, .allocationSize = req.size, .memoryTypeIndex = type_index };
    VkDeviceMemory memory; r = vkAllocateMemory(device, &allocation, NULL, &memory); report_result("VK_IMPORT_DMA_BUF_MEMORY", r);
    if (r == VK_SUCCESS) {
        r = vkBindImageMemory(device, image, memory, 0); report_result("VK_BIND_IMPORTED_IMAGE", r);
        vkFreeMemory(device, memory, NULL);
    } else if (import_fd >= 0) close(import_fd); /* Vulkan owns fd only after a successful import. */
    vkDestroyImage(device, image, NULL); vkDestroyDevice(device, NULL); vkDestroyInstance(instance, NULL);
    return r == VK_SUCCESS ? 0 : 1;
}

int main(int argc, char **argv)
{
    const char *path = argc == 2 ? argv[1] : getenv("ANLAND_SOCKET");
    if (!path) return 2;
    int ctrl = connect_socket(path); if (ctrl < 0) { perror("connect"); return 1; }
    struct ctrl_msg msg = { .type = CTRL_MSG_PRODUCER_HELLO }; struct screen_info screen;
    if (send_plain(ctrl, &msg, sizeof(msg)) || read_all(ctrl, &msg, sizeof(msg)) || msg.type != CTRL_MSG_SCREEN_INFO || msg.size != sizeof(screen) || read_all(ctrl, &screen, sizeof(screen))) goto protocol_fail;
    msg = (struct ctrl_msg){ .type = CTRL_MSG_PICKUP_FDS }; int hello[HELLO_FDS]; size_t count = 0;
    if (send_plain(ctrl, &msg, sizeof(msg)) || recv_fds(ctrl, &msg, sizeof(msg), hello, HELLO_FDS, &count) || msg.type != CTRL_MSG_FDS_READY || count != HELLO_FDS) goto protocol_fail;
    struct data_msg data; int buffers[MAX_BUFS]; count = 0;
    if (recv_fds(hello[2], &data, sizeof(data), buffers, MAX_BUFS, &count) || data.type != DATA_MSG_BUFS_READY || data.size != count * sizeof(struct buf_info) || !count) goto protocol_fail_hello;
    struct buf_info infos[MAX_BUFS];
    if (read_all(hello[2], infos, data.size)) goto protocol_fail_buffers;
    printf("ANDROID_BUFFER fd=%d width=%u height=%u format=%u stride=%u offset=%u modifier=%" PRIu64 " count=%zu\n", buffers[0], infos[0].width, infos[0].height, infos[0].format, infos[0].stride, infos[0].offset, infos[0].modifier, count);
    int result = import_one(buffers[0], &infos[0]);
    close_many(buffers, count); close_many(hello, HELLO_FDS); close(ctrl); return result;
protocol_fail_buffers: close_many(buffers, count);
protocol_fail_hello: close_many(hello, HELLO_FDS);
protocol_fail: fprintf(stderr, "protocol failed: %s\n", strerror(errno)); close(ctrl); return 1;
}
