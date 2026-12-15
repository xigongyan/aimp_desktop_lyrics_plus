# AIMP Desktop Lyrics Plus

A synchronized desktop lyrics plugin for **AIMP 5.40 on Windows (x64)**. Follow a song word by word in a floating overlay, dock the lyrics to the player, or give individual tracks their own typography, colors, and animations.

[简体中文](README_zh-CN.md) · [Русский](README_ru-RU.md) · [Build from source](BUILD.md) · [Changelog](CHANGELOG.md)

## Install and get started

1. Get an `.aimppack` from the [fork's Releases](https://github.com/xigongyan/aimp_desktop_lyrics_plus/releases) if a build is available, or [build it locally](BUILD.md).
2. Double-click the package or install it in **AIMP Options → Plugins → Install**, then restart AIMP.
3. Press **Ctrl+D** to show or hide the floating overlay. Right-click the overlay for playback controls and a shortcut to plugin settings. If click-through is enabled, open the settings from AIMP instead.

## Synchronized lyrics and translations

The plugin reads embedded lyrics, local `.lrc` files, and the AIMP lyrics service. A usable local LRC takes priority over embedded lyrics. Local lookup checks the audio file's basename, then `Artist - Title.lrc`, which also helps with individual tracks in CUE albums.

- **Enhanced LRC** preserves inline word or character timing tags such as `<00:21.45>`. Enable **Played Highlight** in **Styles** to color the text as it is sung.
- **Standard LRC** uses the line timing to estimate highlighting progress. Long lines scroll horizontally when they exceed the available width.
- **Translations** are paired by matching line timestamps. Put the original first and the translation on the next line with the same timestamp, then enable **Show Translation**. For example:

```lrc
[00:21.17]愛憎<00:21.45>愛憎渦巻いて
[00:21.17]爱憎 爱憎 翻涌纠缠
```

The overlay also recognizes UTF-8, GBK, and Shift-JIS lyric files.

## Floating and docked display

In the **Window** tab you can set the background, keep the overlay on top, or lock its position for click-through. The free-floating position is remembered.

Enable **Dock to AIMP Main Window** to attach the overlay below the player and match its width. The overlay follows the player's position and visibility, and moves above the player when there is insufficient space below. Docking keeps lyrics enabled and the background visible. **Docked font size** sets the original line's size directly, from 12 to 72 with a default of 30. The translation uses 80% of that size.

Dock following targets 60 FPS. When the player's usable width drops below 280 logical pixels, the overlay temporarily returns to its floating position and automatically reattaches when there is enough room. Turning docking off restores the floating position, style settings, and visibility preference.

## Styles, song matching, and effects

- **Styles** controls the font, face, size, and colors. Base text and played text each have their own top and bottom gradient colors, midpoint, outline, and glow settings. Choose separate line-transition and glyph-reveal effects.
- **Save Current Style As** creates a named preset from the current settings. In **Song Styles**, search for a song and assign a preset. Unmatched songs use the selected default.
- **Import and export** in **Song Styles** supports standalone JSON styles (`.aimplstyle`) and JSON bundles (`.aimplbundle`) with their effect definitions. Select multiple files or drag them onto the drop area in **Song Styles** to import them in one batch. Effects in the selected files can satisfy dependencies across the batch. Existing styles with the same name are kept, and the import summary lists skipped files and missing fonts.
- **Custom effects** can be imported on the corresponding display or glyph-reveal row as an `.aimpleffects` file. Effects can define line transitions, per-character coloring, and Lua-drawn particles. Duplicate effect IDs within the same category are skipped on import.

## Maintained style bundles

The [`Styles/` directory](Styles/) contains the project’s maintained `.aimplbundle` presets. Each bundle contains one style and its effect dependencies. Download a bundle and import it from **Song Styles**, or drag it onto the drop area on that page.

[`Styles/manifest.json`](Styles/manifest.json) is the maintained catalog. Each entry records a stable ID, display name, file name relative to `Styles/`, and a short description. Update the catalog when adding, renaming, or removing a bundle.

See the [effect package reference](Effects/README.md) and the [Chinese effect authoring guide](aimp通用字幕特效生成规范.md) to create your own.

## Credits and license

Maintainer **xigongyan**. Original author **0x114514BB**. See [LICENSE](LICENSE) for the MIT license.
