#!/usr/bin/env python3
import curses
import locale
import os
import sys


def draw(win, title, hint, items, state, cur, top, cols, check):
    h, w = win.getmaxyx()
    win.erase()
    win.bkgd(" ", curses.color_pair(1))
    bw, bh = w - 4, h - 2
    box = win.derwin(bh, bw, 1, 2)
    box.bkgd(" ", curses.color_pair(2))
    box.box()
    box.addnstr(0, max(2, (bw - len(title) - 2) // 2), f" {title} ", bw - 4, curses.A_BOLD)
    rows = (len(items) + cols - 1) // cols
    view = bh - 4
    colw = (bw - 4) // cols
    for i, (tag, label) in enumerate(items):
        col, row = divmod(i, rows)
        if not top <= row < top + view:
            continue
        mark = ("[x] " if state[i] else "[ ] ") if check else ""
        text = f" {mark}{label or tag}"
        attr = curses.color_pair(3) if i == cur else curses.color_pair(2)
        box.addnstr(1 + row - top, 2 + col * colw, text.ljust(colw - 1), colw - 1, attr)
    if top > 0:
        box.addstr(1, bw - 2, "^")
    if top + view < rows:
        box.addstr(view, bw - 2, "v")
    box.addnstr(bh - 2, 2, hint, bw - 4)
    win.refresh()


def run(win, mode, title, items, state, ncols):
    curses.curs_set(0)
    curses.start_color()
    curses.init_pair(1, curses.COLOR_WHITE, curses.COLOR_BLUE)
    curses.init_pair(2, curses.COLOR_BLACK, curses.COLOR_WHITE)
    curses.init_pair(3, curses.COLOR_WHITE, curses.COLOR_RED)
    check = mode == "check"
    cur = top = 0
    while True:
        h, w = win.getmaxyx()
        if h < 8 or w < 30:
            win.erase()
            win.addnstr(0, 0, "Terminal too small", w - 1)
            if win.getch() == 27:
                return None
            continue
        cols = max(1, min(ncols, (w - 8) // 18))
        rows = (len(items) + cols - 1) // cols
        view = h - 6
        row = cur % rows
        top = max(0, min(top, row, rows - view))
        if row >= top + view:
            top = row - view + 1
        hint = "Enter confirm  Esc cancel"
        if check:
            picked = sum(state)
            hint = f"Space tick  Ctrl-A all/none  a-z jump  {hint}  ({picked} picked)"
        draw(win, title, hint, items, state, cur, top, cols, check)
        key = win.getch()
        last = len(items) - 1
        if key == 27:
            return None
        if key in (10, 13, curses.KEY_ENTER):
            return [t for t, s in zip((t for t, _ in items), state) if s] if check else [items[cur][0]]
        if key == curses.KEY_UP:
            cur = max(0, cur - 1)
        elif key == curses.KEY_DOWN:
            cur = min(last, cur + 1)
        elif key == curses.KEY_LEFT and cur >= rows:
            cur -= rows
        elif key == curses.KEY_RIGHT and cur // rows < last // rows:
            cur = min(last, cur + rows)
        elif key == curses.KEY_PPAGE:
            cur = max(0, cur - view)
        elif key == curses.KEY_NPAGE:
            cur = min(last, cur + view)
        elif key == curses.KEY_HOME:
            cur = 0
        elif key == curses.KEY_END:
            cur = last
        elif key == ord(" ") and check:
            state[cur] = not state[cur]
        elif key == 1 and check:
            state[:] = [not all(state)] * len(state)
        elif 0 < key < 128 and chr(key).isalnum():
            letter = chr(key).lower()
            for step in range(1, len(items) + 1):
                i = (cur + step) % len(items)
                if items[i][0].lower().startswith(letter):
                    cur = i
                    break


def main():
    mode, title, ncols, *args = sys.argv[1:]
    size = 3 if mode == "check" else 2
    items = [(args[i], args[i + 1]) for i in range(0, len(args), size)]
    state = [mode == "check" and args[i + 2] == "ON" for i in range(0, len(args), size)]
    out = os.dup(1)
    tty = os.open("/dev/tty", os.O_RDWR)
    os.dup2(tty, 0)
    os.dup2(tty, 1)
    os.environ.setdefault("ESCDELAY", "25")
    locale.setlocale(locale.LC_ALL, "")
    try:
        result = curses.wrapper(run, mode, title, items, state, int(ncols))
    except KeyboardInterrupt:
        result = None
    if result is None:
        return 1
    os.write(out, "".join(t + "\n" for t in result).encode())
    return 0


sys.exit(main())
