/* SPDX-License-Identifier: GPL-2.0-only */
#include <drm/panthor_drm.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: %s /dev/dri/renderD128\n", argv[0]);
        return 2;
    }
    int fd = open(argv[1], O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        perror("open render node");
        return 1;
    }
    struct drm_panthor_gpu_info gpu = {0};
    struct drm_panthor_dev_query query = {
        .type = DRM_PANTHOR_DEV_QUERY_GPU_INFO, .size = sizeof(gpu),
        .pointer = (uintptr_t)&gpu,
    };
    if (ioctl(fd, DRM_IOCTL_PANTHOR_DEV_QUERY, &query) < 0) {
        perror("Panthor GPU query");
        return 1;
    }
    struct drm_panthor_csif_info csif = {0};
    query = (struct drm_panthor_dev_query){
        .type = DRM_PANTHOR_DEV_QUERY_CSIF_INFO, .size = sizeof(csif),
        .pointer = (uintptr_t)&csif,
    };
    if (ioctl(fd, DRM_IOCTL_PANTHOR_DEV_QUERY, &query) < 0) {
        perror("Panthor firmware interface query");
        return 1;
    }
    struct drm_panthor_vm_create vm = {0};
    if (ioctl(fd, DRM_IOCTL_PANTHOR_VM_CREATE, &vm) < 0) {
        perror("Panthor VM create");
        return 1;
    }
    printf("gpu_id=%08x arch=%u.%u shaders=%016llx vm=%u\n",
           gpu.gpu_id, DRM_PANTHOR_ARCH_MAJOR(gpu.gpu_id),
           DRM_PANTHOR_ARCH_MINOR(gpu.gpu_id),
           (unsigned long long)gpu.shader_present, vm.id);
    close(fd);
    return 0;
}
