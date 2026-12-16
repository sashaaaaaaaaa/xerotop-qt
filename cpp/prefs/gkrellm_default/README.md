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

`gkrellmrc` and `gkrellmrc_1.._5` are copied verbatim. These assets are used
as fallbacks when an imported GKrellM theme omits an image, and as the source
for the built-in "GKrellM Default" theme pack.

Upstream: https://billw2.github.io/gkrellm/gkrellm.html
