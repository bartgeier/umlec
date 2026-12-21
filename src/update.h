/* update.h -- the update check and installation (see update.c). */
#ifndef UMLEC_UPDATE_H
#define UMLEC_UPDATE_H
#include "util.h"
#include <stddef.h>
#include <stdint.h>

#define UPDATE_PAGE "https://github.com/bartgeier/umlec/releases/latest"
#if defined(__linux__) && defined(__x86_64__)
#define UPD_ASSET "umlec-linux-x86_64"          /* the file of a release that this system can install */
#elif defined(_WIN32) && defined(__x86_64__)
#define UPD_ASSET "umlec-windows-x86_64.exe"
#endif

typedef intptr_t ProcH;                          /* a process id (POSIX) or a process HANDLE (Windows); 0 = none */
ProcH proc_spawn(char *const argv[]);           /* start a program (no shell); 0 if that failed */

/* ---- the check ---- */
typedef enum { UPD_UNKNOWN, UPD_CHECKING, UPD_CURRENT, UPD_AVAILABLE, UPD_OFFLINE, UPD_NO_RELEASE, UPD_UNSUPPORTED } UpdState;
extern UpdState upd_state;
extern char upd_latest[48], upd_why[120];       /* the newest release found; why the state is what it is */
int version_cmp(const char *a, const char *b);  /* "v1.2.3", "1.2", "1.2.3-rc1": negative when a is older than b */
bool json_tag(const char *body, char *out, size_t n);
UpdState upd_classify(const char *out, char *latest, size_t ln, char *why, size_t wn);
const char *upd_state_name(void);
void upd_start(bool user);                      /* start asking GitHub (a check that is already running is not started twice) */
void upd_poll(void);                            /* every frame: pick up the result of the check */
void upd_cleanup(void);                         /* the program ends: nothing may be left behind */

/* ---- the installation: download -> check -> install -> restart ---- */
typedef enum { DL_IDLE, DL_SUMS, DL_BIN, DL_READY, DL_INSTALLED, DL_FAILED } DlState;
extern DlState dl_state;
extern bool dl_ok;                              /* this release has a file for this system and the program's folder can be written */
extern char dl_target[1024], dl_msg[160], dl_note[120];
extern long dl_size, dl_got;                    /* size of the download, and how much of it is there */
void dl_start(void);
void dl_poll(void);
void dl_cancel(void);
void dl_install(void);
void dl_cleanup_old(void);                      /* at the start: delete the program file that an earlier update put aside */
void dl_exec_new(int argc, char **argv);        /* the new program takes over (only when an update was installed) */

/* ---- the pieces that need no network (unit-tested) ---- */
typedef struct { uint32_t h[8]; uint64_t len; unsigned char buf[64]; size_t n; } Sha256;
void sha_init(Sha256 *s);
void sha_update(Sha256 *s, const void *data, size_t n);
void sha_hex(Sha256 *s, char hex[65]);
bool sha256_file(const char *path, char hex[65]);
bool json_asset(const char *body, const char *name, char *url, size_t un, long *size);
bool sums_find(const char *sums, const char *name, char hex[65]);
bool win_cmdline(char *const argv[], char *out, size_t n);
bool path_dir_seps(const char *p, char *dir, size_t n, const char *seps);
int http_status(const char *head);

#endif
