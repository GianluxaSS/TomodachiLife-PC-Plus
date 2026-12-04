/* Shared mod load-order and enable/disable helper for nnfs.c (RomFS) and tomo.c (plugin.dll).
 * Config file: <mods_root>\..\config\mods.txt (written by TomodachiLauncher's Mod Manager).
 * Each line: "1|<folder>" (enabled) or "0|<folder>" (disabled), top = highest priority.
 * Folders in <mods_root> not listed in mods.txt are appended in alphabetical order (backwards-compatible). */
#ifndef MODS_ORDER_H
#define MODS_ORDER_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static int mo_name_cmp(const void *a, const void *b) {
    return _stricmp((const char *)a, (const char *)b);
}

static void mo_trim(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
    char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
}

static int mods_collect(const char *root, char out[][MAX_PATH], int max_n, int *out_disabled) {
    char pat[MAX_PATH + 4], disk[64][MAX_PATH], cfg_path[MAX_PATH];
    int disk_n = 0, used[64] = {0}, out_n = 0, dis_n = 0;
    WIN32_FIND_DATAA fd;
    if (out_disabled) *out_disabled = 0;

    snprintf(pat, sizeof pat, "%s\\*", root);
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != '.' && disk_n < 64)
            snprintf(disk[disk_n++], MAX_PATH, "%s", fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    if (!disk_n) return 0;

    qsort(disk, (size_t)disk_n, sizeof disk[0], mo_name_cmp);

    const char *env_cfg = getenv("SSBU_MODS_CONFIG");
    if (env_cfg && env_cfg[0]) snprintf(cfg_path, sizeof cfg_path, "%s", env_cfg);
    else snprintf(cfg_path, sizeof cfg_path, "%s\\..\\config\\mods.txt", root);

    FILE *f = fopen(cfg_path, "rb");
    if (f) {
        char line[MAX_PATH + 32];
        while (fgets(line, sizeof line, f)) {
            mo_trim(line);
            if (!line[0] || line[0] == '#' || line[0] == ';') continue;
            int enabled = 1;
            const char *name = line;
            if ((line[0] == '0' || line[0] == '1') && line[1] == '|') {
                enabled = (line[0] == '1');
                name = line + 2;
            }
            for (int i = 0; i < disk_n; i++) {
                if (used[i] || _stricmp(disk[i], name) != 0) continue;
                used[i] = 1;
                if (enabled) {
                    if (out_n < max_n) snprintf(out[out_n++], MAX_PATH, "%s", disk[i]);
                } else {
                    dis_n++;
                }
                break;
            }
        }
        fclose(f);
    }

    for (int i = 0; i < disk_n && out_n < max_n; i++) {
        if (!used[i]) snprintf(out[out_n++], MAX_PATH, "%s", disk[i]);
    }
    if (out_disabled) *out_disabled = dis_n;
    return out_n;
}

#endif
