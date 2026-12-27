#include <stdint.h>
#include <sys/types.h>
#include "main-fn.h"
#include "qtfm_dialog.h"

int main(int argc, char *argv[])
{
    static char path[QTFM_PATH_MAX];
    static char *args[3];
    qtfm_dialog_t dialog;

    if (argc > 1)
        return mpv_main(argc, argv);
    if (qtfm_dialog_start(&dialog, "--open", "Open media", "/", NULL, NULL, NULL))
        return mpv_main(argc, argv);
    if (!qtfm_dialog_wait(&dialog, path, sizeof(path)))
        return 0;
    path[strcspn(path, "\r\n")] = '\0';
    args[0] = argv[0];
    args[1] = path;
    return mpv_main(2, args);
}
