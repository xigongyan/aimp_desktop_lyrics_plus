# Changelog

All notable changes to this project are documented here.

## [v2.1.3]

- Add horizontal split transitions with independently moving and fading glyph fragments.
- Give Lua line-transition effects access to the cut position and glyph ink bounds. Add a reusable split-and-reveal effect example.

## [v2.1.2]

- Add a mirror connection dialog with connection testing, HTTP and HTTPS support, and authentication for HTTPS WebDAV mirrors.
- Name, edit, and delete mirror addresses, confirm before restoring the default, and keep the dropdown readable on first open.
- Align the bundle page and keep preview dimensions fixed. Streamline Song Styles and the section editor, including unsaved-change prompts. Compact the font and mirror dialogs.
- Expand the catalog's descriptions to cover the design of each lyric bundle.

## [v2.1.1]

- Save a subtitle bundle ID in a song's audio tags, and resolve it after the locally assigned style.
- Download missing song bundles in the background and keep the configured default style while a bundle is unavailable.
- Preserve playback when changing lyric styles and restore position and playback state when an in-use audio file must be reloaded to write its bundle tag.

## [v2.1.0]

- Add an online library to the Bundles tab alongside local analysis, with five bundles per page, click-to-preview sample lyrics, and bundle installation.
- Load the default catalog from GitHub Pages. Save and switch between HTTPS catalog mirrors in the address dropdown.
- Verify online bundle size and SHA-256 before preview or installation. Use a bundled catalog snapshot if the default online catalog cannot be reached.
- Clear and redraw the entire online list when changing pages to prevent stale text from overlapping new entries.
- Consolidate local bundle and effect imports in the Bundles tab and standardize saved-style exports on complete lyric bundles.

## [v2.0.6]

- Preview lyric bundles directly on the Bundle Check page using looped sample lyrics. The preview uses an independent renderer and does not change playback or import the bundle.
- Place the font size control next to the font picker and remove the scrollbar from the Lyric Styles page.
- Show the number of saved styles in the Song Styles label.
- Add a bundle authoring explanation, a link to the authoring guide, and a disclaimer to the About page.

## [v2.0.5]

- Add a Bundle Check page for dropped or opened lyric bundles. It checks installed fonts and required effects, groups results by bundle, and shows missing requirements first.
- Reuse text layouts and glyph outlines on demand, separate playback from rendering responsibilities, and add fixed-time rendering tests to the build.
- Allow radial lyric reveals to use distance-based previews before the lyric is sung.
- Add six downloadable styles to the catalog: 凤舞流霞, 初见如昔, 晴空随想曲, 盈盈一水, 终抵群星, and 雁引归心.

## [v2.0.4]

- Export the Song Styles reference as a readable YAML-formatted text file. Each style lists its explicitly assigned songs and required font family.
- Show the number of saved styles beside the style picker and update it after saving, importing, or deleting styles.
- Refresh the downloadable style catalog with 六出飞花, 星河共引, 月明星汐, 百年好合, 花月成双, 山河行歌, 流光协奏, and 烛影问月, and update the default effects for 黑闪.

## [v2.0.3]

- Load the song picker on first opening the plugin settings, streamline the section editor, and show saved settings in a table with column headers.
- Set a custom word reveal or reverse the unplayed and played appearance on a single lyric line. Word reveal scripts can use the new style reversal flag.
- Save lyric sections in a namespaced custom audio tag and load them when the track plays. Older local marks remain available in the editor for migration.
- Preserve playback when saving to another track. After saving to an in-use track, reload it paused at the original position.
- Preserve existing metadata when writing MP3 tags that contain fields requiring ID3v2.4.
- Add the Quiet Return word reveal to Afterglow Unspent.

## [v2.0.2]

- Added per-song section markers for line transitions with timestamp editing, preview, and `.aimplsections` import and export.
- The section editor loads timed lyrics for the selected song and lets users pick a line. Saved markers are listed below the editor.
- Added the Radiant Mortal World style bundle, with red-and-gold palettes, petals, silk trails, and an optional fireworks transition.

## [v2.0.1]

- Added multi-file import and drag-and-drop on the Song Styles page.
- Resolve effect references across the selected files, retain existing styles on name conflicts, and show a single import summary.
- Removed the color preset selector from the Styles page. The color fields are directly editable.
- Put local installer output under `build/` and distribute user presets separately from the source tree.

## [v2.0.0]

- Renamed the plugin and package to AIMP Desktop Lyrics Plus.
- Added song-specific styles, importable animation effects, and style bundles.
- Listed xigongyan as the developer and retained credit to original author 0x114514BB.

## [v1.0.2] - 2026-08-11

### Fixed

- CUE tracks with empty embedded lyrics no longer block a local `.lrc`:
  when the lyrics service returns no usable lyrics, the plugin now falls
  back to the local `.lrc` before showing the placeholder.
- Local `.lrc` lookup now tries the audio file name first (e.g.
  `Disc 1.lrc` for `Disc 1.flac`), then the entry name formatted like the
  placeholder (`Artist - Title.lrc`), so CUE tracks whose LRC is named
  after the track title are found as well.
- Valid enhanced-LRC inline word timestamps (`<mm:ss[.fff]>`) are stripped
  from displayed text until word-level highlighting is implemented, while
  ordinary text such as `<3>` is preserved.
- Pausing an actively panning long line freezes its currently displayed
  interpolated position instead of snapping back to the last lower-rate AIMP
  position sample; resume re-anchors on the first advancing position report.
- The font-size label and quick-adjust SpinEdit now use symmetric vertical
  margins in their settings row instead of mismatched top-only offsets.
- Lyric outlines are generated from DirectWrite glyph geometry and stroked
  once instead of accumulating alpha through eight shifted text passes. This
  keeps outline opacity aligned with the gradient foreground during normal
  display and line crossfades.
- Simplified Chinese now consistently labels both lyric alpha sliders as
  "不透明度"; the existing background label was checked and already used
  "背景不透明度" correctly.
- Natural adjacent line changes no longer lose their crossfade when a delayed
  AIMP position report exceeds the panning clock's 500 ms re-anchor threshold
  or repeats the previous position. Explicit seeks, backwards moves and
  multi-line jumps still switch immediately; delayed timer frames are capped
  so one stall cannot consume the complete transition invisibly.

### Added

- Localized player controls in the lyric window's context menu: Play/Pause,
  Stop, Previous, Next and Open Main Window.
- Locked-mode click-through behavior and a restyled hover-to-unlock button:
  dark translucent rounded card, hover/press feedback, DPI-scaled icon with a
  vector fallback, and monitor-work-area-aware placement.
- A 10-frame unlock ICO generated from the vector source (16 through 256 px),
  with runtime frame reselection and button-metric updates when DPI changes.
- Explicit position-seek handling for immediate panning-clock re-anchoring.
- Optional window background settings in AIMP Preferences: enable/disable,
  RGB color and 0-100% opacity, persisted through AIMP's config service.
- AIMP Preferences are organized into Window, Styles and About tabs so all
  controls remain accessible within the fixed-size options dialog. Display,
  background and window behavior are grouped under Window; font and lyric
  colors are under Styles; About contains localized instructions for the
  context menu, default hotkey and locked-window unlock button, followed by
  project links.
- An optional 220 ms crossfade between complete lyric blocks, enabled by
  default in the Display group on the Window tab. Pausing freezes the
  transition, while explicit seeks and large position jumps finish it
  immediately so no half-faded line remains.
- Enhanced-LRC and bilingual regression fixtures/tests.
- GitHub Actions workflow: builds the plugin, uploads the `.aimppack`
  artifact with a tag-specific filename and publishes it to GitHub Releases
  on `v*` tags (Node 24 runtime actions).
- `BUILD.md` with English, Chinese and Russian build instructions and tested
  toolchain versions; a Russian README was added as well.
- Dynamic version badge in the README.
- Capability-probed rendering backends: Direct2D 1.3 is preferred where
  `ID2D1DeviceContext2` is available, Direct2D 1.1 is used otherwise when
  available, and the existing Direct2D 1.0 DCRenderTarget remains the final
  fallback. Windows 7 systems missing Direct2D 1.1 receive a localized
  KB2670838 guidance dialog with a persisted "do not show again" checkbox.

### Changed

- Usable local `.lrc` lyric files now take priority over embedded lyrics;
  plain embedded text remains available as a fallback.
- Long-line panning now uses a per-line anchored ~60 fps wall clock instead
  of re-anchoring on every ~10 fps AIMP position update. Line changes, seeks
  and deviations over 500 ms still trigger a re-anchor.
- The project was renamed and transferred to
  `cirtuslab/aimp_desktop_lyrics`; documentation and package links now use the
  organization repository.
- Local packaging now includes the hover-unlock icon asset.

## [v1.0.1] - 2026-08-06

Initial public release.

### Added

- Synchronized karaoke-style desktop lyrics overlay for AIMP 5.x with
  semi-transparent, always-on-top window.
- Embedded, local `.lrc` and AIMP lyrics service support; local `.lrc`
  files take priority over embedded lyrics.
- Bilingual lyrics with automatic `GBK`, `UTF-8` and `Shift-JIS` detection.
- Long-intro placeholder (artist - title until the first lyric).
- Local `.lrc` auto-reload (5 retries, 250 ms..5 s) for late-arriving
  files.
- ~60 fps panning for long lines with 0.5 s holds (gap > 3 s).
- Preset color schemes (Ringo Red / Meow-dad Orange / Mango Yellow /
  Vanilla Green / DeepSeek Blue / ZTMY Purple / Custom) with a backed-up
  custom palette.
- Font / color / opacity / gradient settings, pin / lock / drag and a
  `Ctrl+D` toggle.
