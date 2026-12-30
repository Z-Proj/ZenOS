# ZenOS icon system (zicon)

Icon set: Gentleface toolbar icons (MIT), styles `line-round` and `solid-round`, 16/32/48 px.
Source assets live in `https://github.com/Rishies2010/Harp` under `assets`.

## Pipeline

- `userland/files/05-zicon/zicon_pack.py` packs every PNG into one `icons.zpk` (sorted index plus raw PNG blobs).
- `userland/files/05-zicon` builds `libzicon.a`, installs `zicon.h` and `zicon_nk.h` into the sysroot,
  and imports the pack to `/usr/share/icons/zenicons/icons.zpk` on the disk image.
- Icons are decoded lazily on first use and cached per process. They are stored as white masks with alpha, so any tint colour can be applied at draw time.

## Naming

`zicon_resolve()` accepts the native icon name (`folder`, `settings`, `alert-triangle`), freedesktop style
names (`document-save`, `go-previous`, `dialog-warning`, `application-exit`) and ZenOS app ids
(`shelf`, `calculator`, `netsurf`). Case, `_` and a trailing `-symbolic` or `.png` are ignored.
Unknown names fall back to `help-circle`; use `zicon_exists()` to test first.

## Style

`/sys/icons.conf` holds `style=line` or `style=solid`. It is read on first use; without it the default is `solid`.
`zicon_save_style()` writes it, `zicon_set_style()` changes the current process only.

## Sizes

`zicon_get(name, size, style)` snaps to 16, 32 or 48 (smallest available that is at least `size`).
Drawing at another size scales with bilinear filtering. 16, 32 and 48 are pixel exact.

## Using it

Link `libzicon.a` and add `-I ../../include`.

Toolkit independent:

    const zicon_t *ic = zicon_get("folder", 16, ZICON_DEFAULT);
    zicon_blit(fb, fb_w, fb_h, fb_w, x, y, 16, 16, ic, 0xFFE6E8EB, 0, 0, fb_w, fb_h);

Nuklear (`nk_harp.h` renders `NK_COMMAND_IMAGE`; include `zicon_nk.h`):

    zicon_nk_button_label(ctx, "settings", 16, "Settings", NK_TEXT_RIGHT);
    zicon_nk_button_tip(ctx, "go-previous", 16, "Back");
    zicon_nk_selectable(ctx, "file-text", 16, name, NK_TEXT_LEFT, &sel);
    zicon_nk_label(ctx, "info", 16, "About", NK_TEXT_LEFT, nk_rgb(255, 255, 255));

The icon buttons, selectables and contextual items in `zicon_nk.h` do their own layout: the icon sits on the left with fixed padding, the label is measured against the widget width, shortened with `..` when it does not fit, and dropped when even that does not fit (the full label then shows as a tooltip). Icons take the style's text colour. Use `zicon_nk_button_tip()` and `zicon_nk_selectable_tip()` for icon-only controls, and `zicon_nk_icon()` for a custom tint.

Coloured PNGs (app icons) can be loaded with `zicon_load_png()` and drawn with the same `zicon_blit()`.
