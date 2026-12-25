#include <stdint.h>
#include <sys/types.h>
#include "main-fn.h"
#include "shelf_dialog.h"

int main(int argc, char *argv[])
{
    static char path[SHELF_PATH_MAX];
    static char *args[3];
    shelf_dialog_t dialog;

    if (argc > 1)
        return mpv_main(argc, argv);
    if (shelf_dialog_start(&dialog, "--open", "Open media", "/", NULL, NULL, NULL))
        return mpv_main(argc, argv);
    if (!shelf_dialog_wait(&dialog, path, sizeof(path)))
        return 0;
    path[strcspn(path, "\r\n")] = '\0';
    args[0] = argv[0];
    args[1] = path;
    return mpv_main(2, args);
}
