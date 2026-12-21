/* install.h -- put umlec where a Linux desktop finds it: umlec --install / --uninstall (see install.c). No window code. */
#ifndef UMLEC_INSTALL_H
#define UMLEC_INSTALL_H
#include <stdbool.h>
#include <stdio.h>

/* Install (or remove again) for the user `home`: the program `exe` is copied to <home>/.local/bin/umlec (not when it is that file already) and a launcher
 * entry <data_home>/applications/umlec.desktop is written (data_home NULL: <home>/.local/share). A report goes to `out`. Returns 0 on success, 2 on an error. */
int install_run(const char *exe, const char *home, const char *data_home, bool remove_it, FILE *out);

/* umlec --install / --uninstall for the running program and the user in $HOME ($XDG_DATA_HOME); the exit status. Only on Linux: elsewhere it says so and returns 2. */
int install_main(bool remove_it);

#endif
