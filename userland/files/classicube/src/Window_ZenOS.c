#include "Core.h"
#include "_WindowBase.h"
#include "Bitmap.h"
#include "Errors.h"
#include "Event.h"
#include "Input.h"
#include "InputHandler.h"
#include "Platform.h"
#include "String_.h"
#include "Utils.h"
#include <linux/input.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include "../../../include/harp_api.h"
#include "../../../include/shelf_dialog.h"

struct cc_window Window_Alt;

static harp_window_t* win;
static int mouseX, mouseY;
static cc_bool pendingClose;

static int ClampInt(int v, int min, int max) {
	if (v < min) return min;
	if (v > max) return max;
	return v;
}

static void Cursor_GetRawPos(int* x, int* y) {
	*x = mouseX;
	*y = mouseY;
}

static void Cursor_DoSetVisible(cc_bool visible) { }

static void ShowDialogCore(const char* title, const char* msg) {
	shelf_dialog_t box = { 0 };
	Platform_LogConst(title);
	Platform_LogConst(msg);
	if (!shelf_dialog_start(&box, "--message", title, NULL, NULL, NULL, msg))
		shelf_dialog_wait(&box, NULL, 0);
}

static shelf_dialog_t fileDialog;
static FileDialogCallback fileCallback;

static void PollFileDialog(void) {
	char result[SHELF_PATH_MAX];
	cc_string path; char pathBuffer[FILENAME_SIZE];
	int state;
	if (!fileDialog.pid) return;
	state = shelf_dialog_poll(&fileDialog, result, sizeof(result));
	if (state != 1) return;

	String_InitArray(path, pathBuffer);
	String_AppendUtf8(&path, result, strlen(result));
	fileCallback(&path);
}

static cc_result StartFileDialog(const char* mode, const char* title, const char* const* filters,
								const char* name, FileDialogCallback callback) {
	char list[128] = "", dir[SHELF_PATH_MAX] = "", maps[SHELF_PATH_MAX];
	const char* sub = "maps";
	size_t used = 0;
	int i;
	if (fileDialog.pid) return 0;

	for (i = 0; filters && filters[i] && used < sizeof(list); i++)
		used += snprintf(list + used, sizeof(list) - used, "%s%s", i ? ";" : "", filters[i]);
	if (filters && filters[0] && !strcmp(filters[0], ".zip")) sub = "texpacks";

	if (getcwd(dir, sizeof(dir))) {
		snprintf(maps, sizeof(maps), "%s/%s", strcmp(dir, "/") ? dir : "", sub);
	} else {
		snprintf(maps, sizeof(maps), "/ClassiCube/%s", sub);
	}

	fileCallback = callback;
	{
		struct stat st;
		if (stat(SHELF_BIN, &st)) {
			Platform_LogConst("Shelf is missing: install it to " SHELF_BIN);
			return ENOENT;
		}
	}
	errno = 0;
	if (shelf_dialog_start(&fileDialog, mode, title, maps, list, name, NULL)) {
		Platform_LogConst("Could not start " SHELF_BIN);
		return errno ? errno : EIO;
	}
	return 0;
}

void Window_PreInit(void) {
	DisplayInfo.CursorVisible = true;
}

void Window_Init(void) {
	Input.Sources = INPUT_SOURCE_NORMAL;
	DisplayInfo.Depth = 32;
	DisplayInfo.ScaleX = 1.0f;
	DisplayInfo.ScaleY = 1.0f;
	DisplayInfo.Width = 854;
	DisplayInfo.Height = 480;
	Window_Main.UIScaleX = DEFAULT_UI_SCALE_X;
	Window_Main.UIScaleY = DEFAULT_UI_SCALE_Y;
	Platform_Flags |= PLAT_FLAG_SINGLE_PROCESS | PLAT_FLAG_APP_EXIT;
}

void Window_Free(void) {
	if (win) {
		harp_close(win);
		win = NULL;
	}
}

static void DoCreateWindow(int width, int height, cc_bool is3d) {
	if (win) harp_close(win);
	sleep(1);
	win = harp_open("ClassiCube", 40, 30, width, height);
	if (!win) Process_Abort("Failed to open Harp window");
	Window_Main.Handle.ptr = win;
	harp_set_resizable(win, 320, 240);
	Window_Main.Width = width;
	Window_Main.Height = height;
	Window_Main.Exists = true;
	Window_Main.Focused = true;
	Window_Main.Is3D = is3d;
	Window_Main.UIScaleX = DEFAULT_UI_SCALE_X;
	Window_Main.UIScaleY = DEFAULT_UI_SCALE_Y;
	DisplayInfo.Width = width;
	DisplayInfo.Height = height;
	Window_Alt = Window_Main;
	mouseX = width / 2;
	mouseY = height / 2;
	Pointer_SetPosition(0, mouseX, mouseY);
}

void Window_Create2D(int width, int height) {
	DoCreateWindow(width, height, false);
}

void Window_Create3D(int width, int height) {
	DoCreateWindow(width, height, true);
}

void Window_Destroy(void) {
	if (win) {
		harp_close(win);
		win = NULL;
	}
	Window_Main.Exists = false;
}

void Window_SetTitle(const cc_string* title) {
	char raw[128];
	int len = title->length < (int)sizeof(raw) - 1 ? title->length : (int)sizeof(raw) - 1;
	Mem_Copy(raw, title->buffer, len);
	raw[len] = '\0';
	if (win) harp_retitle(win, raw);
}

void Clipboard_GetText(cc_string* value) { }
void Clipboard_SetText(const cc_string* value) { }

int Window_GetWindowState(void) {
	return WINDOW_STATE_NORMAL;
}

cc_result Window_EnterFullscreen(void) {
	return ERR_NOT_SUPPORTED;
}

cc_result Window_ExitFullscreen(void) {
	return 0;
}

int Window_IsObscured(void) {
	return !Window_Main.Focused;
}

void Window_Show(void) { }

void Window_SetSize(int width, int height) {
	if (!win || (win->w == width && win->h == height)) return;
}

void Window_RequestClose(void) {
	pendingClose = true;
}

static int MapKey(const harp_event_t* ev) {
	if (ev->code >= 0 && ev->code < 256 && Hotkeys_LWJGL[ev->code]) return Hotkeys_LWJGL[ev->code];
	switch (ev->key) {
	case '\n': return CCKEY_ENTER;
	case '\r': return CCKEY_ENTER;
	case '\b': return CCKEY_BACKSPACE;
	case '\t': return CCKEY_TAB;
	case 27: return CCKEY_ESCAPE;
	case KEY_ARROW_LEFT: return CCKEY_LEFT;
	case KEY_ARROW_RIGHT: return CCKEY_RIGHT;
	case KEY_ARROW_UP: return CCKEY_UP;
	case KEY_ARROW_DOWN: return CCKEY_DOWN;
	default: break;
	}
	if (ev->key >= 'a' && ev->key <= 'z') return ev->key - 32;
	if (ev->key >= 32 && ev->key < 127) return ev->key;
	return 0;
}

static void HandleKey(const harp_event_t* ev) {
	int key = MapKey(ev);
	int down = ev->value != 0;
	int ch = ev->key;
	if (key) Input_Set(key, down);
	if (!down) return;
	if (ch == '\r') ch = '\n';
	if ((ch >= 32 && ch < 127) || ch == '\n' || ch == '\t' || ch == '\b') {
		Event_RaiseInt(&InputEvents.Press, (cc_unichar)ch);
	}
}

static void HandleMouseMove(const harp_event_t* ev) {
	int x = ClampInt(ev->x, 0, Window_Main.Width - 1);
	int y = ClampInt(ev->y, 0, Window_Main.Height - 1);
	if (!Input.RawMode) {
		Pointer_SetPosition(0, x, y);
	}
	mouseX = x;
	mouseY = y;
}

static void HandleMouseRawMove(const harp_event_t* ev) {
	if (Input.RawMode) {
		Event_RaiseRawMove(&PointerEvents.RawMoved, (float)ev->x, (float)ev->y);
	}
}

static int MapMouseButton(int code) {
	switch (code) {
	case BTN_LEFT: return CCMOUSE_L;
	case BTN_RIGHT: return CCMOUSE_R;
	case BTN_MIDDLE: return CCMOUSE_M;
	default: return 0;
	}
}

static void HandleMouseButton(const harp_event_t* ev) {
	int btn = MapMouseButton(ev->code);
	if (btn) Input_SetNonRepeatable(btn, ev->value != 0);
}

void Window_ProcessEvents(float delta) {
	harp_event_t ev;
	PollFileDialog();
	while (win && harp_poll_event(win, &ev)) {
		switch (ev.type) {
		case HARP_EVENT_FOCUS:
			Window_Main.Focused = true;
			break;
		case HARP_EVENT_BLUR:
			Window_Main.Focused = false;
			Input_Clear();
			break;
		case HARP_EVENT_MOUSE_MOVE:
			HandleMouseMove(&ev);
			break;
		case HARP_EVENT_MOUSE_RAW_MOVE:
			HandleMouseRawMove(&ev);
			break;
		case HARP_EVENT_MOUSE_BUTTON:
			HandleMouseButton(&ev);
			break;
		case HARP_EVENT_MOUSE_WHEEL:
			Mouse_ScrollVWheel((float)ev.value);
			break;
		case HARP_EVENT_KEY:
			HandleKey(&ev);
			break;
		case HARP_EVENT_RESIZE:
			if (harp_resize(win, ev.w, ev.h) == 0) {
				Window_Main.Width  = win->w;
				Window_Main.Height = win->h;
				Window_Alt = Window_Main;
				mouseX = ClampInt(mouseX, 0, win->w - 1);
				mouseY = ClampInt(mouseY, 0, win->h - 1);
				Event_RaiseVoid(&WindowEvents.Resized);
			}
			break;
		case HARP_EVENT_CLOSE_REQ:
			pendingClose = true;
			break;
		default:
			break;
		}
	}
	if (pendingClose) {
		pendingClose = false;
		Event_RaiseVoid(&WindowEvents.Closing);
		Window_Main.Exists = false;
	}
}

void Gamepads_PreInit(void) { }
void Gamepads_Init(void) { }
void Gamepads_Process(float delta) { }

void Cursor_SetPosition(int x, int y) {
	mouseX = ClampInt(x, 0, Window_Main.Width - 1);
	mouseY = ClampInt(y, 0, Window_Main.Height - 1);
	Pointer_SetPosition(0, mouseX, mouseY);
}

cc_result Window_OpenFileDialog(const struct OpenFileDialogArgs* args) {
	return StartFileDialog("--open", args->description, args->filters, NULL, args->Callback);
}

cc_result Window_SaveFileDialog(const struct SaveFileDialogArgs* args) {
	char name[FILENAME_SIZE * 4 + 1];
	int len = String_EncodeUtf8(name, &args->defaultName);
	name[len] = '\0';
	return StartFileDialog("--save", "Save file", args->filters, name, args->Callback);
}

void Window_AllocFramebuffer(struct Bitmap* bmp, int width, int height) {
	bmp->scan0 = (BitmapCol*)Mem_Alloc(width * height, BITMAPCOLOR_SIZE, "window pixels");
	bmp->width = width;
	bmp->height = height;
}

void Window_DrawFramebuffer(Rect2D r, struct Bitmap* bmp) {
	int x0, y0, x1, y1, y;
	if (!win || !bmp || !bmp->scan0) return;
	x0 = ClampInt(r.x, 0, win->w);
	y0 = ClampInt(r.y, 0, win->h);
	x1 = ClampInt(r.x + r.width, 0, win->w);
	y1 = ClampInt(r.y + r.height, 0, win->h);
	for (y = y0; y < y1; y++) {
		Mem_Copy(win->buf + y * win->w + x0, bmp->scan0 + y * bmp->width + x0, (x1 - x0) * sizeof(BitmapCol));
	}
	harp_flush_rect(win, x0, y0, x1 - x0, y1 - y0);
}

void Window_FreeFramebuffer(struct Bitmap* bmp) {
	Mem_Free(bmp->scan0);
	bmp->scan0 = NULL;
}

void OnscreenKeyboard_Open(struct OpenKeyboardArgs* args) { }
void OnscreenKeyboard_SetText(const cc_string* text) { }
void OnscreenKeyboard_Close(void) { }
void Window_LockLandscapeOrientation(cc_bool lock) { }

void Window_EnableRawMouse(void) {
	Input.RawMode = true;
	Cursor_SetVisible(false);
	if (win) harp_set_mouse_capture(win, true);
}

void Window_UpdateRawMouse(void) { }

void Window_DisableRawMouse(void) {
	Input.RawMode = false;
	Cursor_SetVisible(true);
	if (win) harp_set_mouse_capture(win, false);
}