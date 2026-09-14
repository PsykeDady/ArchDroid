/* Read-only KGSL capability probe for Android/PRoot experiments.
 * It opens the node and asks only for KGSL_PROP_DEVICE_INFO. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define KGSL_IOC_TYPE 0x09
#define KGSL_PROP_DEVICE_INFO 0x1
struct kgsl_device_getproperty {
    uint32_t type;
    uint64_t value;
    uint64_t sizebytes;
};
#define IOCTL_KGSL_DEVICE_GETPROPERTY \
    _IOWR(KGSL_IOC_TYPE, 0x02, struct kgsl_device_getproperty)

int main(void) {
    unsigned char info[256] = {0};
    struct kgsl_device_getproperty property = {
        .type = KGSL_PROP_DEVICE_INFO,
        .value = (uintptr_t)info,
        .sizebytes = sizeof(info),
    };
    int fd = open("/dev/kgsl-3d0", O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        printf("KGSL open: FAILED errno=%d (%s)\n", errno, strerror(errno));
        return 10;
    }
    printf("KGSL open: OK fd=%d\n", fd);
    if (ioctl(fd, IOCTL_KGSL_DEVICE_GETPROPERTY, &property) < 0) {
        printf("KGSL DEVICE_GETPROPERTY: FAILED errno=%d (%s)\n", errno, strerror(errno));
        close(fd);
        return 11;
    }
    printf("KGSL DEVICE_GETPROPERTY: OK bytes=%" PRIu64 "\n", property.sizebytes);
    if (property.sizebytes >= 20) {
        const uint32_t *fields = (const uint32_t *)info;
        printf("KGSL device-info: device_id=%" PRIu32 " chip_id=0x%08" PRIx32
               " mmu=%" PRIu32 " gmem_base=0x%08" PRIx32 " gpu_id=%" PRIu32 "\n",
               fields[0], fields[1], fields[2], fields[3], fields[4]);
    }
    close(fd);
    return 0;
}
