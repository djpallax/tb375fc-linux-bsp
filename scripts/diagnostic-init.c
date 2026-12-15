#include <fcntl.h>
#include <stdio.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <unistd.h>
#include <linux/reboot.h>

int draw_linux_marker(void);
#ifdef TB375FC_STORAGE_PROBE
int probe_arch_storage(void);
#endif

int main(void)
{
    if (getpid() != 1)
        return 1;
    mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    struct utsname u;
    if (uname(&u))
        return 1;
    const char *paths[] = {"/dev/console", "/dev/kmsg", "/dev/pmsg0"};
    for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        int fd = open(paths[i], O_WRONLY | O_NOCTTY);
        if (fd >= 0) {
            dprintf(fd, "TB375FC_NATIVE_INIT pid=1 kernel=%s arch=%s\n",
                    u.release, u.machine);
            close(fd);
        }
    }
#ifdef TB375FC_STORAGE_PROBE
    int status = probe_arch_storage();
    dprintf(STDOUT_FILENO, "TB375FC_STORAGE_PROBE status=%d\n", status);
#else
    for (unsigned attempt = 0; attempt < 5; ++attempt) {
        if (draw_linux_marker() == 0) {
            int fd = open("/dev/kmsg", O_WRONLY);
            if (fd >= 0) {
                dprintf(fd, "TB375FC_NATIVE_FB linux-7 marker displayed\n");
                close(fd);
            }
            break;
        }
        sleep(1);
    }
#endif
    sleep(60);
    syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
            LINUX_REBOOT_CMD_RESTART2, "bootloader");
    reboot(RB_AUTOBOOT);
    for (;;)
        pause();
}
