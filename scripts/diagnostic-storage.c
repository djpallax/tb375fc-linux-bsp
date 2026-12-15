/* SPDX-License-Identifier: GPL-2.0-only */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* Restrict this read-only probe to the kernel's GPT partition named archroot. */
static int find_archroot(char *device, size_t capacity)
{
    DIR *blocks = opendir("/sys/class/block");
    if (!blocks)
        return -1;
    struct dirent *entry;
    int found = -1;
    while ((entry = readdir(blocks))) {
        char path[512], line[512];
        snprintf(path, sizeof(path), "/sys/class/block/%s/uevent", entry->d_name);
        FILE *event = fopen(path, "r");
        if (!event)
            continue;
        while (fgets(line, sizeof(line), event)) {
            if (!strcmp(line, "PARTNAME=archroot\n")) {
                snprintf(device, capacity, "/dev/%s", entry->d_name);
                found = 0;
                break;
            }
        }
        fclose(event);
        if (!found)
            break;
    }
    closedir(blocks);
    return found;
}

int probe_arch_storage(void)
{
    char device[512] = "";
    dprintf(1, "TB375FC_STORAGE waiting for GPT partition archroot\n");
    for (unsigned n = 0; n < 35 && find_archroot(device, sizeof(device)); n++)
        sleep(1);
    if (!*device) {
        dprintf(1, "TB375FC_STORAGE no archroot in /sys/class/block\n");
        return 1;
    }
    if (mount(device, "/arch", "ext4", MS_RDONLY, "noload")) {
        dprintf(1, "TB375FC_STORAGE mount %s: %s\n", device, strerror(errno));
        return 1;
    }
    dprintf(1, "TB375FC_STORAGE mounted %s ext4 ro,noload\n", device);
    pid_t child = fork();
    if (child == 0) {
        if (chroot("/arch") || chdir("/"))
            _exit(126);
        execl("/usr/bin/bash", "bash", "--noprofile", "--norc", "-c",
              "set -e; . /usr/lib/os-release; test \"$ID\" = archarm; "
              "printf 'TB375FC_ARCH_UFS id=%s kernel=%s bash=%s\\n' "
              "\"$ID\" \"$(/usr/bin/uname -r)\" \"$BASH_VERSION\"", (char *)NULL);
        dprintf(2, "Arch bash: %s\n", strerror(errno));
        _exit(127);
    }
    int status;
    if (child < 0 || waitpid(child, &status, 0) != child)
        return 1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}
