/* The stage-0 DT describes the bootloader's 32-bit XRGB/ARGB scanout. */
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

int draw_linux_marker(void)
{
    static const unsigned char glyphs[][7] = {
        {16,16,16,16,16,16,31}, {31,4,4,4,4,4,31},
        {17,25,25,21,19,19,17}, {17,17,17,17,17,17,14},
        {17,17,10,4,10,17,17}, {0,0,0,0,0,0,0}, {31,1,2,4,8,8,8}
    };
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    int fd = open("/dev/fb0", O_RDWR);
    if (fd < 0)
        return -1;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &v) < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &f) < 0 ||
        v.bits_per_pixel != 32 || v.red.offset != 16 || v.green.offset != 8 || v.blue.offset != 0 ||
        v.xres < 100 || v.yres < 32 || (uint64_t)(v.xres + (uint64_t)v.xoffset) * 4 > f.line_length ||
        (v.yres + (uint64_t)v.yoffset) * f.line_length > f.smem_len) {
        close(fd);
        return -1;
    }
    uint8_t *map = mmap(NULL, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        close(fd);
        return -1;
    }
    unsigned scale = v.xres / 56 < v.yres / 15 ? v.xres / 56 : v.yres / 15;
    unsigned left = (v.xres - 41 * scale) / 2, top = (v.yres - 7 * scale) / 2;
    for (unsigned y = 0; y < v.yres; ++y) {
        uint32_t *row = (uint32_t *)(map + ((size_t)v.yoffset + y) * f.line_length) + v.xoffset;
        for (unsigned x = 0; x < v.xres; ++x) {
            uint32_t color = 0xff103b47;
            if (x >= left && y >= top && x < left + 41 * scale && y < top + 7 * scale) {
                unsigned col = (x - left) / scale;
                if (col % 6 < 5 && (glyphs[col / 6][(y - top) / scale] & (16u >> (col % 6))))
                    color = 0xfff5faf8;
            }
            row[x] = color;
        }
    }
    ioctl(fd, FBIOBLANK, FB_BLANK_UNBLANK);
    munmap(map, f.smem_len);
    close(fd);
    return 0;
}
