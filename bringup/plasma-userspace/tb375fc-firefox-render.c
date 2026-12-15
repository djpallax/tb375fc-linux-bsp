// SPDX-License-Identifier: MIT
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#include <xf86drm.h>

static int (*get_device)(dev_t, uint32_t, drmDevicePtr *);
static void (*free_device)(drmDevicePtr *);
static pthread_once_t load_once = PTHREAD_ONCE_INIT;

static void load_libdrm(void)
{
	void *lib = dlopen("libdrm.so.2", RTLD_NOW | RTLD_LOCAL);

	if (lib) {
		get_device = dlsym(lib, "drmGetDeviceFromDevId");
		free_device = dlsym(lib, "drmFreeDevice");
	}
}

static int is_mediatek_display(dev_t device)
{
	char path[128], driver[512];
	ssize_t len;

	snprintf(path, sizeof(path), "/sys/dev/char/%u:%u/device/driver",
		 major(device), minor(device));
	len = readlink(path, driver, sizeof(driver) - 1);
	if (len < 0)
		return 0;
	driver[len] = '\0';
	const char *name = strrchr(driver, '/');

	return name && strcmp(name + 1, "mediatek-drm") == 0;
}

int drmGetDeviceFromDevId(dev_t device, uint32_t flags, drmDevicePtr *output)
{
	struct stat gpu;
	drmDevicePtr render;
	int ret;

	pthread_once(&load_once, load_libdrm);
	if (!get_device)
		return -ENOSYS;
	ret = get_device(device, flags, output);
	if (ret || !free_device || ((*output)->available_nodes & (1 << DRM_NODE_RENDER)) ||
	    !is_mediatek_display(device))
		return ret;

	/* The panel and renderer are separate DRM devices on this board. */
	if (!stat("/dev/dri/by-path/platform-13000000.gpu-render", &gpu) &&
	    !get_device(gpu.st_rdev, flags, &render)) {
		free_device(output);
		*output = render;
	}
	return ret;
}
