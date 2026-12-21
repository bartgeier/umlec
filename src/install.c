/* install.c -- umlec --install and --uninstall: the program into ~/.local/bin and an entry in the launcher menu (a freedesktop .desktop file; it works
 * on every Linux desktop that follows the standard: GNOME, KDE, Xfce, Hyprland launchers). The folders are the standard ones: ~/.local/bin for the
 * program, $XDG_DATA_HOME (default ~/.local/share) for the entry. The self-update of the program works there because the folder is the user's own. */
#include "install.h"
#include "icon.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__)
/* POSIX, declared by hand like in update.c (the strict C99 build does not see them) */
extern long readlink(const char *, char *, size_t);
extern int mkdir(const char *, unsigned int);
extern int chmod(const char *, unsigned int);

static bool inst_exists(const char *path) { FILE *f = fopen(path, "rb"); if (f) fclose(f); return f != NULL; }

static bool inst_mkdir_p(const char *path)
{
    char t[1024];
    size_t i, n = strlen(path);
    if (n == 0 || n >= sizeof t) return false;
    memcpy(t, path, n + 1);
    for (i = 1; i <= n; i++) {
        if (t[i] != '/' && t[i] != 0) continue;
        t[i] = 0;
        if (mkdir(t, 0755) != 0 && errno != EEXIST) return false;
        t[i] = i < n ? '/' : 0;
    }
    return true;
}

/* copy src to dst through dst.new and a rename, so a program that is running from dst is never half written */
static bool inst_copy(const char *src, const char *dst)
{
    char tmp[1100], buf[65536];
    size_t n;
    FILE *in = fopen(src, "rb"), *o;
    bool ok = true;
    if (!in) return false;
    snprintf(tmp, sizeof tmp, "%s.new", dst);
    o = fopen(tmp, "wb");
    if (!o) { fclose(in); return false; }
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) if (fwrite(buf, 1, n, o) != n) { ok = false; break; }
    if (ferror(in)) ok = false;
    fclose(in);
    if (fclose(o) != 0) ok = false;
    if (ok && chmod(tmp, 0755) != 0) ok = false;
    if (ok && rename(tmp, dst) != 0) ok = false;
    if (!ok) remove(tmp);
    return ok;
}

static bool inst_on_path(const char *dir)
{
    const char *p = getenv("PATH");
    size_t n = strlen(dir);
    while (p && *p) {
        const char *e = strchr(p, ':');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == n && !strncmp(p, dir, n)) return true;
        p = e ? e + 1 : NULL;
    }
    return false;
}

int install_run(const char *exe, const char *home, const char *data_home, bool remove_it, FILE *out)
{
    char bin_dir[900], target[950], data[900], app_dir[950], desktop[1000], icon_dir[1000], icon[1100];
    if (!home || !home[0]) { fprintf(out, "umlec: no home folder ($HOME is not set)\n"); return 2; }
    snprintf(bin_dir, sizeof bin_dir, "%s/.local/bin", home);
    snprintf(target, sizeof target, "%s/umlec", bin_dir);
    snprintf(data, sizeof data, "%s", data_home && data_home[0] == '/' ? data_home : "");
    if (!data[0]) snprintf(data, sizeof data, "%s/.local/share", home);
    snprintf(app_dir, sizeof app_dir, "%s/applications", data);
    snprintf(desktop, sizeof desktop, "%s/umlec.desktop", app_dir);
    snprintf(icon_dir, sizeof icon_dir, "%s/icons/hicolor/256x256/apps", data);              /* where a launcher looks for Icon=umlec */
    snprintf(icon, sizeof icon, "%s/umlec.png", icon_dir);

    if (remove_it) {
        int removed = 0;
        if (inst_exists(target)) { if (remove(target) == 0) { fprintf(out, "removed %s\n", target); removed++; } else { fprintf(out, "umlec: cannot remove %s\n", target); return 2; } }
        if (inst_exists(desktop)) { if (remove(desktop) == 0) { fprintf(out, "removed %s\n", desktop); removed++; } else { fprintf(out, "umlec: cannot remove %s\n", desktop); return 2; } }
        if (inst_exists(icon)) { if (remove(icon) == 0) { fprintf(out, "removed %s\n", icon); removed++; } else { fprintf(out, "umlec: cannot remove %s\n", icon); return 2; } }
        if (!removed) fprintf(out, "nothing to remove: umlec is not installed in %s\n", home);
        return 0;
    }

    if (strpbrk(target, "\"\\$`\n")) { fprintf(out, "umlec: the path %s has a character the launcher entry cannot hold (one of \" \\ $ ` or a line break)\n", target); return 2; }
    if (!exe || !inst_exists(exe)) { fprintf(out, "umlec: cannot read the program file%s%s\n", exe ? " " : "", exe ? exe : ""); return 2; }
    if (!inst_mkdir_p(bin_dir)) { fprintf(out, "umlec: cannot create %s\n", bin_dir); return 2; }
    if (!strcmp(exe, target)) fprintf(out, "umlec is already at %s\n", target);
    else if (inst_copy(exe, target)) fprintf(out, "copied the program to %s\n", target);
    else { fprintf(out, "umlec: cannot write %s\n", target); return 2; }

    if (!inst_mkdir_p(icon_dir)) { fprintf(out, "umlec: cannot create %s\n", icon_dir); return 2; }
    {
        FILE *f = fopen(icon, "wb");
        if (!f || fwrite(ICON_PNG, 1, ICON_PNG_LEN, f) != ICON_PNG_LEN) { if (f) fclose(f); fprintf(out, "umlec: cannot write %s\n", icon); return 2; }
        if (fclose(f) != 0) { fprintf(out, "umlec: cannot write %s\n", icon); return 2; }
    }
    fprintf(out, "wrote the icon %s\n", icon);
    if (!inst_mkdir_p(app_dir)) { fprintf(out, "umlec: cannot create %s\n", app_dir); return 2; }
    {
        FILE *f = fopen(desktop, "wb");
        if (!f) { fprintf(out, "umlec: cannot write %s\n", desktop); return 2; }
        fprintf(f, "[Desktop Entry]\nType=Application\nName=umlec\nGenericName=UML editor\nComment=Editor for UMLet diagrams (.uxf)\nIcon=umlec\n");
        if (strchr(target, ' ')) fprintf(f, "Exec=\"%s\" %%f\n", target); else fprintf(f, "Exec=%s %%f\n", target);
        fprintf(f, "Terminal=false\nCategories=Development;\nStartupWMClass=umlec\n");
        if (fclose(f) != 0) { fprintf(out, "umlec: cannot write %s\n", desktop); return 2; }
    }
    fprintf(out, "wrote the launcher entry %s\n", desktop);
    if (!inst_on_path(bin_dir)) fprintf(out, "note: %s is not on your PATH (the launcher entry works anyway; in a terminal use the full path)\n", bin_dir);
    return 0;
}

int install_main(bool remove_it)
{
    char exe[900];
    long n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    const char *xdg = getenv("XDG_DATA_HOME");
    if (n <= 0) { fprintf(stdout, "umlec: cannot find the program file\n"); return 2; }
    exe[n] = 0;
    return install_run(exe, getenv("HOME"), xdg, remove_it, stdout);
}
#else
int install_run(const char *exe, const char *home, const char *data_home, bool remove_it, FILE *out)
{
    (void)exe; (void)home; (void)data_home; (void)remove_it;
    fprintf(out, "umlec --install is only for Linux\n");
    return 2;
}
int install_main(bool remove_it) { return install_run(NULL, NULL, NULL, remove_it, stdout); }
#endif
