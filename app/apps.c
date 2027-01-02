/* SPDX-License-Identifier: GPL-2.0-only
 * See apps.h. */
#include <string.h>
#include "apps.h"
#include "share_h6.h"

/* key=value of app.txt into to; paths may come with a PC's backslashes */
static void take(const char *line, int n, const char *key, char *to, int most, int path)
{
    int k = (int)strlen(key), m = 0;

    if (n <= k || memcmp(line, key, (size_t)k) || line[k] != '=')
        return;
    for (int i = k + 1; i < n && m < most - 1; i++)
        to[m++] = path && line[i] == '\\' ? '/' : line[i];
    while (m && (to[m - 1] == ' ' || to[m - 1] == '\t'))
        m--;
    to[m] = 0;
}

/* a path of app.txt, from the app's folder, made one from the stick's top */
static void place(char *to, int most, const char *folder, const char *path)
{
    const char *parts[] = { "trapdoor/apps/", folder, "/", path };
    int m = 0;

    while (*path == '/')
        path++;
    parts[3] = path;
    for (int i = 0; i < 4 && *path; i++)
        for (const char *p = parts[i]; *p && m < most - 1; p++)
            to[m++] = *p;
    to[m] = 0;
}

static int read_one(const share_entry_t *root, const share_entry_t *dir, struct app *a)
{
    static char text[1025];
    share_entry_t file;

    if (share_lookup(dir, "app.txt", &file) != 1 || file.directory)
        return 0;
    int n = share_read(&file, 0, text, sizeof text - 1);
    if (n <= 0)
        return 0;
    text[n] = 0;
    static char kernel[128], initrd[128], dtb[128], network[16];

    network[0] = a->name[0] = a->args[0] = kernel[0] = initrd[0] = dtb[0] = 0;
    const char *line = text;
    if (!memcmp(line, "\xef\xbb\xbf", 3))           /* Notepad's mark */
        line += 3;
    while (*line) {
        int len = 0;
        while (line[len] && line[len] != '\r' && line[len] != '\n')
            len++;
        take(line, len, "name", a->name, sizeof a->name, 0);
        take(line, len, "kernel", kernel, sizeof kernel, 1);
        take(line, len, "initrd", initrd, sizeof initrd, 1);
        take(line, len, "dtb", dtb, sizeof dtb, 1);
        take(line, len, "args", a->args, sizeof a->args, 0);
        take(line, len, "network", network, sizeof network, 0);
        line += len;
        while (*line == '\r' || *line == '\n')
            line++;
    }
    a->wired = !strcmp(network, "wired");
    place(a->kernel, sizeof a->kernel, dir->name, kernel);
    place(a->initrd, sizeof a->initrd, dir->name, initrd);
    place(a->dtb, sizeof a->dtb, dir->name, dtb);
    /* a device tree that is named has to be there: the app would not start on ours */
    if (a->dtb[0] && (share_lookup(root, a->dtb, &file) != 1 || file.directory))
        return 0;
    return a->name[0] && a->kernel[0] && share_lookup(root, a->kernel, &file) == 1 && !file.directory;
}

static int before(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : (unsigned char)*a;
        int y = *b >= 'A' && *b <= 'Z' ? *b + 32 : (unsigned char)*b;
        if (x != y || !x)
            return x < y;
    }
}

int apps_read(struct app *apps, int most)
{
    static struct app one;
    share_entry_t root, top, entry;
    share_dir_t at;
    int count = 0;

    share_root(&root);
    if (share_lookup(&root, "trapdoor/apps", &top) != 1 || !top.directory || share_dir_open(&top, &at))
        return 0;
    while (share_dir_next(&at, &entry) == 1) {
        if (!entry.directory || entry.hidden || strlen(entry.name) >= sizeof one.folder || !read_one(&root, &entry, &one))
            continue;
        memcpy(one.folder, entry.name, strlen(entry.name) + 1);
        int i = 0;
        while (i < count && before(apps[i].folder, one.folder))
            i++;
        if (i >= most)
            continue;
        if (count < most)
            count++;
        for (int k = count - 1; k > i; k--)
            apps[k] = apps[k - 1];
        apps[i] = one;
    }
    return count;
}
