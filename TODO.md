# TODO / v1.0.2 Development Plan

This file is the working plan for AIMP Desktop Lyrics Plus v1.0.2. Keep the
checkboxes synchronized with the actual working tree. v1.0.2 is a stability
and existing-WIP release; large rendering features are explicitly deferred so
they do not block the patch release.

## Release goal

Ship the CUE/LRC fixes and current overlay improvements with stable horizontal
panning, reliable pause/resume and lock behavior, two small visual options,
consistent v1.0.2 metadata, and a locally installable `.aimppack`.

## Completed since v1.0.1

These items are already implemented in `HEAD` or the current working tree.
They belong to the v1.0.2 release even though the remaining P0 runtime checks
and release-readiness work below are not complete yet.

### Lyrics and playback

- [x] Fall back to a local `.lrc` when a CUE entry has no usable embedded
  lyrics, before showing the no-lyrics message.
- [x] Search local lyrics by both the audio filename and the sanitized
  `Artist - Title.lrc` entry name.
- [x] Give a usable local timed `.lrc` priority over embedded lyrics while
  retaining plain embedded text as a fallback and the late-LRC retry path.
- [x] Strip valid enhanced-LRC `<mm:ss[.fff]>` word timestamps from displayed
  text until word-level highlighting exists. Preserve ordinary angle-bracket
  text such as `<3>` and cover enhanced bilingual input with automated tests.
- [x] Add localized right-click player commands: Play/Pause, Stop, Previous,
  Next and Open Main Window.

### Overlay behavior

- [x] Rework long-line panning around a per-line wall-clock anchor instead of
  re-anchoring on every ~10 fps AIMP position event; add explicit seek
  re-anchoring and a 500 ms sanity threshold for discontinuities.
- [x] Prevent the horizontal pan from springing backwards on pause. Freeze the
  currently displayed 60 fps interpolated clock rather than the last ~10 fps
  AIMP position report; preserve that frozen value during repeated paused
  reports and re-anchor on the first advancing report after resume
  (implemented 2026-08-09).
- [x] Add the locked-mode click-through foundation and a separate topmost,
  hover-to-unlock button with a packaged icon, since removed in development.
- [x] Restyle the unlock button as a 44dp dark translucent rounded card with
  borderless neutral/hover/pressed states, background/opacity feedback, crisp
  DPI-scaled icon loading and a vector fallback. Clamp placement to the active
  monitor work area and fix packaged/development icon lookup (2026-08-09).
- [x] Generate a transparent multi-resolution `unlock.ico` from the 512x512
  SVG with 16/20/24/32/40/48/64/96/128/256 px frames. On DPI changes, reload
  the closest frame and update button/icon size, corner region and gap while
  retaining compatibility with systems without `GetDpiForWindow`.

### Project and release engineering

- [x] Rename and transfer the repository to
  `cirtuslab/aimp_desktop_lyrics`; update project links and the release badge.
- [x] Add Russian README/build documentation alongside English and Chinese.
- [x] Update CI to build and upload `.aimppack` artifacts and publish
  tag-specific packages to GitHub Releases using current Node 24 actions.
- [x] Include `assets/unlock.ico` in local packages; complete a successful
  Release build and automated test run; overwrite the local install-test
  `.aimppack` on 2026-08-09.

## Phase 1 - Stability blockers (P0)

- [x] Validate pause/resume in AIMP with a long line that is actively panning:
  pause at the start, middle and end; leave it paused for both less and more
  than 500 ms; resume; seek in both directions; repeat with translated lyrics.
  Acceptance: the offset is monotonic while playing, motionless while paused,
  and does not jump backward or forward on pause/resume. Passed on real AIMP
  hardware/software by the user on 2026-08-09.
- [x] Confirm the previously reported in-motion panning stutter/offset glitch
  ("卡顿偏移") no longer reproduces with the anchored-clock implementation.
  Real-AIMP scrolling validation passed on 2026-08-09; reopen and instrument
  reported/anchor/interpolated time only if the symptom returns.
- [ ] Verify the click-through lock in AIMP. Change Lock Position in
  Preferences, apply it, and confirm the window remains locked after plugin
  reload. Clear the same setting to restore mouse interaction.

## Phase 2 - Small v1.0.2 visual features (P1)

- [x] Add configurable window background: `show background`, RGB color and
  opacity in the AIMP Preferences page, persisted through the existing config
  service. Acceptance: disabling it is fully transparent; enabling it paints
  consistently both while idle and dragging; settings survive restart.
- [x] Add an enabled-by-default Boolean option to the Display group on the
  Window tab for a short fade transition on lyric-line changes without
  changing lyric selection or panning time. Acceptance: disabling it switches
  lines immediately; transitions finish deterministically, seeking does not
  leave a half-faded line, and pause freezes all animation.
- [x] Replace the eight overlapping shifted-text outline passes with
  `GetGlyphRunOutline` geometry rendered by one `DrawGeometry` stroke and one
  `FillGeometry` fill. Foreground and outline transition opacity are now each
  applied once without suppressing the existing line-change animation. A
  follow-up keeps natural adjacent changes fading across delayed/repeated AIMP
  position reports and clamps a delayed animation step so one stall cannot
  skip the entire visual transition.
- [x] Prefer a capability-probed Direct2D 1.3 device context on Windows 10/11,
  use the shared Direct2D 1.1 path on Windows 8/8.1 and Windows 7 with the
  Platform Update, and retain the Direct2D 1.0 DCRenderTarget fallback. The
  DLL has no static `d2d1_3.dll` import. On Windows 7 without Direct2D 1.1,
  show a localized KB2670838 guidance dialog with a persisted "do not show
  again" checkbox.
- [x] Split the fixed-size AIMP Preferences page into localized Window, Styles
  and About tabs. Window contains display/background/window behavior; Styles
  contains font/lyric colors; About contains a localized Instructions group
  covering the context menu, default hotkey and Lock Position setting,
  followed by project links. Every setting remains reachable without changing
  persistence or behavior.

## Phase 3 - Release readiness

- [x] At feature freeze, change user-visible version strings in
  `src/plugin.cpp` and `packaging/ReadMe.txt` from v1.0.1 to v1.0.2; align the
  final README summaries and replace the changelog's `Unreleased` marker with
  the actual release date.
- [x] Review all current uncommitted WIP together: repository rename links,
  CUE/local-LRC fallback, right-click player controls, enhanced-LRC tag
  stripping, animation changes, localization and unlock assets.
- [x] Run `build.ps1 -SkipSdk`, require all automated tests to pass, and
  overwrite the local `aimp_desktop_lyrics_plus.aimppack` after every successful
  final build so it is ready for installation testing.
- [ ] Install the package in AIMP and manually smoke-test: first run, plugin
  reload, embedded/local/CUE lyrics, bilingual display, long intro, late LRC
  reload, transport menu, pin/lock, pause/resume, seek and multiple DPI values.
  Also verify background enable/color/0-100% opacity persistence while idle
  and dragging, plus natural line crossfade, pause/resume during a transition
  and seek in both directions while a transition is active; repeat line changes
  with the smooth-transition option disabled. Open each Window, Styles and
  About tab at multiple DPI values; verify every control
  is visible, verify the font-size label and SpinEdit are vertically centered,
  and confirm Apply, Reset, tab switching and dialog reopen preserve state.
  Also validate the geometry outline and line-crossfade alpha on the 1.3/1.1
  path, force the 1.0 fallback once, and verify the Windows 7 Platform Update
  prompt plus its persisted "do not show again" checkbox on an actual or VM
  Windows 7 installation.
- [x] Confirm the release diff contains every required asset and no generated
  `build/`, local `.aimppack` or `codex-context/` content.

## Development beyond v1.0.2

- [x] **v1.1.0:** Word-level lyrics. Preserve and parse enhanced-LRC
  `<mm:ss[.fff]>` timestamps, map timestamps to text ranges, highlight played
  words and add played/unplayed style configuration. Verify that highlighting
  freezes on pause, follows seeks in both directions and that ordinary
  line-timed LRC files still display correctly. Tags are intentionally stripped
  for display in v1.0.2.
- [x] **v1.1.0:** Add seven glyph reveal styles for played text. Use word
  timing when available and estimate progress from line duration for basic LRC.
  Support separate gradient midpoints for base and played text.
- [x] **v1.1.0:** Add separate DPI-scaled glow ranges and optional RGB
  overrides for base and played text. When a glow color is blank, use that
  text's fill. Round the glow and outline joins to prevent spikes.
- [ ] **v1.1.0:** Configurable lyric shadow and outline width. The current outline is a fixed 1 px vector-geometry stroke;
  Direct2D 1.1/1.3 effect capability probing is already available for soft
  shadow/glow, with the 1.0 backend reserved for hard-shadow fallback.
- [x] Add Gentle Rise, Crossfade, Two-Line Relay, Soft Zoom, Instant Switch
  and Dreamy Glow. Let the display mode determine the line count and target
  60 fps for animation. Migrate Standard to Crossfade and Vertical Scroll to
  Gentle Rise. The Styles tab contains the lyric display and color settings.
- [x] Fix font face selection in AIMP Preferences. Verify that selecting a
  different face within the same family (such as Regular, Bold or Italic when
  available) updates the rendered lyrics after Apply and persists after reopening
  Preferences and restarting AIMP. Keep the picker label and resolve GDI font
  aliases to the DirectWrite family, weight, style and stretch. Adjust size
  from the Styles page.

- [ ] Verify the Styles tab and font face picker in AIMP. Apply and reset
  the new options, reopen Preferences, and restart AIMP to confirm persistence.
  Check timed bilingual lyrics, seeking and pausing with played text highlighting,
  and switch between all display modes while a long line is playing.

- [x] Make Lock Position a Preferences-only setting. Remove the hover-to-unlock
  window, context-menu lock toggle and packaged unlock icon. Keep the locked
  overlay click-through.

- [x] Save the overlay coordinates after dragging and restore them on startup.
  Fall back to the default position when the saved window is off-screen.
- [ ] Verify overlay position restoration after a complete AIMP restart.

## Song lyric styles

- [x] Add a preferences page for named lyric styles and a searchable song selector and a separate style selector.
- [x] Apply the assigned style when playback changes songs, with a selectable default for unassigned songs.
- [x] Add Save Current Style As to the Styles page and persist the named styles and assignments.
- [x] Import and export shareable style files without exposing song assignments or playback history.

- [ ] Validate song catalogue enumeration and preset switching in an installed
  AIMP instance, including restarting with saved assignments.

- [x] Keep existing named styles and the default when migrating from album
  assignments. Resolve styles at song level using each AIMP file URI.
- [x] Load the song catalogue on demand and limit dropdown results to 60 matches.

## Importable lyric effects

- [x] Load the built-in display and glyph effects from the same declarative
  format accepted by the effect import dialog.
- [x] Store imported effects in the AIMP profile and use stable IDs in styles.
- [x] Migrate legacy display and glyph indices from settings and style files.
- [ ] Verify importing and selecting effects in the running AIMP interface.

- [x] Export a style and its custom effects as one shareable bundle. Validate
  dependencies before saving a standalone import and retain installed effects
  when the same ID is imported again.

## 粒子效果

- [x] 为显示模式效果包增加可选的余烬粒子参数。
- [x] 让旧句退场时生成火星，随转场时钟飘散、缩小并淡出。
- [x] 验证旧效果包兼容、参数序列化、暂停和跳播行为。
- [x] 为《世末歌者 · 余烬》导出含粒子的样式一体包。
- [ ] 在运行中的 AIMP 中复核余烬粒子的观感与显示位置。

## Lua 图片绘制

- [ ] 支持效果包携带 PNG 图片，并通过资源 ID 在 Lua 中引用。
- [ ] 提供图片绘制接口，支持位置、尺寸、透明度和旋转，可用于换句及单字染色。
- [ ] 通过 Direct2D 解码并缓存贴图，限制图片尺寸和资源总量，处理缺失或损坏的图片。
- [ ] 导出样式一体包时一并携带所引用的图片，验证导入、导出及旧效果包兼容性。

## 贴靠 AIMP 主窗口

- [x] 在窗口设置中提供贴靠开关，歌词默认贴在主窗口下方并跟随宽度。
- [x] 主窗口移到屏幕边缘时保持字幕可见，最小化或隐藏时随之隐藏。
- [x] 持久化贴靠开关，保存自由悬浮位置，关闭贴靠时恢复该位置。
- [x] 贴靠时强制启用歌词，跟随播放器显隐，退出后恢复悬浮模式的显示偏好。
- [x] 贴靠时缩小原文和译文字号，根据主窗口宽度调整，并压缩歌词窗口高度。
- [x] 调大贴靠字号，强制显示背景，低于最小宽度时自动解除贴靠并能自动贴回。
- [x] 使用 60 FPS 目标刷新跟随窗口移动，并在中文使用说明中记录贴靠行为。
- [ ] 在 AIMP 中验证拖动、缩放、托盘恢复及跨屏移动。
