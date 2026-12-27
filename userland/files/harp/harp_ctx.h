#pragma once

enum
{
    CTX_NONE,
    CTX_OPEN,
    CTX_SHOW,
    CTX_DELETE,
    CTX_NEW_FOLDER,
    CTX_NEW_FILE,
    CTX_REFRESH,
    CTX_TERMINAL,
    CTX_FILES,
    CTX_SCREENSHOT,
    CTX_SETTINGS
};

void ctx_open(int x, int y, int on_item);
void ctx_close(void);
int ctx_is_open(void);
void ctx_hover(int x, int y);
int ctx_click(int x, int y);
void ctx_draw(void);
