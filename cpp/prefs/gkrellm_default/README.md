# GKrellM default art (embedded)

Source: GKrellM 2.5.1 `pixmaps/` from the GKrellM source tree (GPL-3.0-or-later,
see top-level COPYING in the GKrellM source). The original files were XPMs;
they were converted to PNG for Qt resource embedding:

    python3 - <<'PY'
    from PIL import Image
    from pathlib import Path
    for p in Path('cpp/prefs/gkrellm_default').rglob('*.xpm'):
        Image.open(p).save(p.with_suffix('.png'))
        p.unlink()
    PY

`gkrellmrc` and `gkrellmrc_1.._5` are copied verbatim. The pack is the source
for the built-in "GKrellM Default" theme and for GKrellM fallbacks. Only the
images with a compiled-in XPM in GKrellM itself are inherited by an imported
custom theme: the four frames, `bg_chart`, `bg_grid`, `bg_panel`, `bg_meter`,
`krell_panel`, `krell_meter`, `krell_slider`, `mail/krell_mail`, the net LED
decal and the compiled-in decals (see `src/config.c` `base_theme_piximages[]`
and the inline XPM loads in `src/net.c`, `src/mail.c` and `src/mem.c`).
The other files here are default-theme-only artwork (`data_in*`, `data_out*`,
`bg_separator`, buttons, spacers, caps, per-monitor `bg_panel*`, `bg_volt`,
`nice*`, plugin directories and the `gkrellmrc*` files). They are copied only
when the source theme actually ships them; a sparse custom theme does not
inherit them. Missing per-monitor images resolve to the root `*` list head
(`src/plugins.c` `get_piximage_from_list()`), then to the compiled-in base.
Inherited images are copied into the imported pack so it stays self-contained,
and a theme's own image always wins.

Upstream: https://billw2.github.io/gkrellm/gkrellm.html
