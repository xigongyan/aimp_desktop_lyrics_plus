# AIMP Desktop Lyrics Plus cross-platform bundle rendering specification

**Draft 1.0.** The reference is Windows plugin v2.1.1 and its existing `.aimplbundle` JSON v1 format. **Must** defines a portability requirement. **Should** leaves an implementation choice. This specification covers logical frames and drawing semantics and allows rasterization and antialiasing differences.

[简体中文](subtitle-rendering-spec.zh-CN.md) · [Русский](subtitle-rendering-spec.ru-RU.md)

## 1. Implementation boundary

Separate the host adapter, logical renderer, and graphics backend. The host supplies playback time and seek/pause events, lyrics, viewport, fonts, and the selected style. The logical renderer resolves styles, positions lyric blocks, computes transitions and reveal masks, and emits drawing commands. The backend shapes text, rasterizes paths, composites layers, and presents the result.

Window controls, docking, playback control, audio tags, and mirror downloads belong to the host. An offscreen frame may clear to transparent alpha instead of drawing the Windows window's nearly transparent drag hit area.

| Input | Contract |
| --- | --- |
| `bundle` | UTF-8 style package and effects. Supply the same built-in effect registry as the reference version. |
| `lyrics` | Parsed lines sorted by time, with original text, optional translation, timestamps, and optional timed spans. |
| `sections` | Overrides keyed by effective lyric-clock milliseconds. |
| `frame` | Media time, animation media time, logical viewport, pixel scale, translation visibility, and explicit transition state with outgoing line and elapsed time. |
| `fonts` | Mapping from family names to font files and a host-defined fallback order. |

Expose a logical frame containing ordered line blocks, selected effect IDs, reversal flags, rectangles, transforms, opacity, and script commands. Identical inputs must yield repeatable logical frames whether or not a cache is used. Accept explicit clocks for offscreen tests.

## 2. Package and effect resolution

- A new `.aimplbundle` uses UTF-8 JSON. Its root has `format: "AIMP-LYRIC-BUNDLE"`, integer `version: 1`, `style`, and `effects`. Use an empty `effects` array when only built-in effects are required. The baseline limits packages to 256 KiB and JSON parser depth to 16.
- Resolve `display_effect` and `reveal_effect` in separate namespaces. Import fills missing IDs and preserves existing definitions, including built-ins. The reference registry looks up imported definitions first, then built-ins. Normal imports avoid collisions between the two.
- Validate fields and dependencies before importing. Report missing fonts and use the host's fallback. Reject an import with missing required custom effects. For an unknown effect in old settings, use the category's built-in fallback. An invalid section override falls back to the style. Default IDs are `crossfade` and `left-to-right`.
- Legacy input support is optional for a port. JSON v1 is the interchange baseline. A distribution catalog and its `schemaVersion` are independent of the bundle format. [Authoring guide (Chinese)](../aimp通用字幕特效生成规范.md) · [Built-in effects](../Effects/builtin.aimpleffects) · [JSON parser](../src/style_package_json.cpp) · [Mirror setup](mirror-hosting.en.md)

## 3. Time, lyrics, and section overrides

- Use milliseconds throughout. Select the last line whose timestamp is at or before `media_ms + lyrics_offset_ms`. Before the first timestamp there is no current line. Merge the original and its translation with the same timestamp into one display unit.
- Elapsed line time is `anim_media_ms + lyrics_offset_ms - line_start_ms`. Use the later timestamp of the next line to obtain duration, or use 4000 ms when none exists.
- Timed spans use `start_utf16` and `length_utf16` in UTF-16 code units, with start and optional end time relative to the line. The next inline timestamp closes the preceding span. An unspecified final end uses the end of the line. Convert UTF-8 byte indices before passing ranges to the shaper.
- A span advances by `clamp((elapsed - start) / max(1, end - start), 0, 1)`. A timed line without spans uses `clamp(elapsed / line_duration, 0, 1)`. With highlight disabled or no timestamp track, draw the unsung palette. Normalize invalid spans without accessing text or paths out of bounds.
- A normal forward transition to the adjacent line can start a line transition. An explicit seek must cancel any active transition and particles and rebuild the frame from the destination time. Pause freezes animation time and transition progress. Frame rate and polling frequency may vary, but identical explicit inputs must yield the same logical frame.
- A line-transition override searches backward from effective lyric time. The most recent applicable record supplies the transition. A record with no transition, no reveal, and no reversal resets the transition to the style. Reveal-only and reversal-only records leave the active transition override intact.
- Reveal and reversal overrides match the drawn line's exact timestamp only. Pick a valid explicit reveal before the style's reveal. With highlighting available, reversal exchanges the sung and unsung fills, outlines, and glows. It preserves progress, mask direction, and script commands. A Lua effect may read `style_reversed` to implement its own reversed appearance. [Playback and section resolution](../src/lyrics_window_playback.cpp) · [Line layout](../src/lyrics_window_layout.cpp)

## 4. Layout and line transitions

Use a top-left origin, with positive X right and positive Y down, and 96 DPI logical units. Convert to device pixels once. Scale around the viewport center, then translate. Measure shaped text and map spans to glyphs or clusters. UTF-16 length is neither a glyph count nor a width.

Draw the original above the translation when enabled and present. Measure and pan each row independently, clipping to the viewport. Pan for at least 800 ms. For duration above 3000 ms, hold 500 ms at both ends.

Let `u = clamp(fade_elapsed_ms / duration_ms, 0, 1)`. Linear easing gives `u`; smooth easing gives `u² × (3 - 2u)`. A transition expression takes raw `u` with the eased value as fallback. Let its effective progress be `p`, and `r = 1 - p`. Without a transition, `p = 1`.

| Single layout | Outgoing | Incoming |
| --- | --- | --- |
| Opacity | `r` | `p` |
| Translation | `(out_x, out_y) × p` | `(in_x, in_y) × r` |
| Scale | `1 + (out_scale - 1) × p` | `1 + (in_scale - 1) × r` |
| Added glow | `out_bloom × 4pr` | `in_bloom × 4pr` |

For relay layout, `slot = height × slot_ratio` and `main_y = -slot / 2`. Let `s` be the fit-to-slot scale capped at 1, `A` preview opacity, and `S` preview scale.

| Relay draw order | Opacity | Y offset | Scale |
| --- | --- | --- | --- |
| Outgoing, during transition | `r` | `main_y - slot × p` | `s` |
| Current | `A + (1 - A) × p` | `main_y + slot × r` | `s × [S + (1 - S) × p]` |
| Next preview, if present | `A × p` | `main_y + slot × (1 + r)` | `s × S` |

The preview line has no word progress. Omit nonexistent rows and fully transparent blocks without an exit effect. Draw the outgoing, current, and preview blocks in that order. [Layout reference](../src/lyrics_window_layout.cpp)

## 5. Layers, palettes, and masks

Clear to transparent, then draw the configured background if enabled. In each block draw original text, exit effect if present, then translation. Draw each glyph's glow, outline, and fill in that order. Draw per-glyph effects over the corresponding glyph. Use source-over compositing, track whether alpha is premultiplied, and retain alpha in transparent output.

- With timed highlighting enabled in a live block, multiply unsung fill opacity and outline alpha by 0.65. Reversal swaps the two appearances while preserving each palette's opacity rules.
- Anchor the vertical gradient to the drawn outline or outline group. Put the average RGBA of the endpoint colors at `midpoint / 100`. The glow uses its configured color or the fill when no color is specified. Reference glow draws layers 4, 3, 2, 1 from outside in. Opacity weights are 0.045, 0.105, 0.22, 0.46 and widths are `outline_width + glow_radius × (layer + 1) × 0.4`. Add temporary transition bloom to the effective radius.
- Map sung spans from shaped text hit-testing to glyph cells. The sung width divided by cell width supplies the per-glyph progress. `clip` follows played intervals. `step` switches the entire glyph on positive coverage.
- For `fade`, draw the unsung layer at `1 - p` and then the sung layer at `p`, with (p) the evaluated glyph progress. Use layered alpha compositing.
- For `linear`, use `(glyph_width × dx, glyph_height × dy)` from the entry edges given by the signs. Center the feather at `p × (1 + 2 × feather) - feather` with bounds at ±`feather`. Apply `accent` in the supported horizontal mode.
- For `radial`, use the glyph ink center and axis radius `[ink_size + (layer_size - ink_size) × p] × radius × p`. The sung mask is solid up to normalized ellipse radius `solid`, fades to zero at radius 1, and has a complementary unsung mask.
- With a configured `preview.script`, an unsung glyph in `fade` or `radial` can prelight. For distance `d` from the previous played edge to the cell and cell width `w`, evaluate `t = 1 - (d / w) / preview.distance` only when `0 < d / w < preview.distance`. Prelighting does not advance song progress or emit glyph particles. [Draw order](../src/lyrics_window_render.cpp) · [Gradients](../src/lyrics_window_style.cpp) · [Masks and glow](../src/lyrics_glyph_render.cpp)

## 6. Expressions, Lua, and particles

Progress scripts use the bounded postfix expressions in the authoring guide. They take `t` and clamp the result to 0–1. Particle expressions also receive normalized index `i` and stable variation `r`. Keep the reference limits and use the configured fallback when evaluation fails. [Expression evaluator](../src/effect_plugins.cpp)

Run Lua 5.4-compatible UTF-8 source with fresh host globals. Expose only `t`, `width`, `height`, `seed`, `style_reversed`, `sin`, `cos`, `ellipse`, `ring`, `line`, and `polygon`. Do not load standard libraries or expose system resources. Transition `t` is raw transition progress. Glyph `t` is real coverage before expression mapping, strictly between 0 and 1 for an invocation. Coordinates are relative to the outgoing original-text rectangle or the current glyph outline center, in 96 DPI units. The seed is the zero-based outgoing line index or geometric glyph ordinal.

Emit ordered commands. RGB is integer `0xRRGGBB`, alpha 0–1, coordinates −2048 to 2048, radii 0–2048, stroke width 0.1–64, and polygons 3–12 vertices. Reject nonfinite numeric inputs. Limit source to 16384 UTF-16 code units, VM memory to 512 KiB, instructions to 20000, commands to 256 per call, and attempts to 12 calls per frame in draw order. On error or limit violation, discard the entire invocation's commands and continue rendering other content. [Lua host](../src/effect_draw_script.cpp)

Declarative particles are stateless. Start with the stable seed XOR `0x9e3779b9`. Each random draw applies `seed = seed × 1664525 + 1013904223` with unsigned 32-bit wrap and returns `(seed >> 8) / 16777216`. Per particle sample birth delay, X, Y, two reserved draws, then size, even if no particle is emitted. Centered particles begin at time zero at the rectangle center. Other particles use a delay up to 24% of animation duration, the full text width, and 30–70% of the block height. Lifetime is capped by the remaining animation duration. Draw only for normalized age strictly between 0 and 1. Clamp offsets to ±512, scale to 0–3, opacity and color interpolation to 0–1. Draw a 2.2× outer halo at 0.22× alpha, then the inner ellipse with vertical radius 0.8× its horizontal radius. Use elapsed transition time or true glyph progress as appropriate. [Command and particle implementation](../src/lyrics_effect_render.cpp)

## 7. Port acceptance

- Full rendering compatibility covers JSON v1, single and relay layouts, bilingual rows, all five masks, section overrides, reversal, expressions, declarative particles, and bounded Lua. Document missing features explicitly.
- Verify line indices, time, transforms, opacity, masks, reversal, and command order against the shared vectors. Discrete results must match; suggested logical floating-point tolerance is `1e-4`.
- Repeat fixed frames and exercise pause, seek, missing fonts, missing effect IDs, Lua budget failures, and Unicode clusters. For visual tests fix the exact font file, viewport, DPI, timestamps, and background. Export transparent PNGs and check geometry, gradients, masking, glow, and particles. Allow small backend rasterization and antialiasing differences.
- Exercise 月寄相思 for reveal and glow, 人间华灯 for exit effects, and 余光未尽 for bilingual layout and reversed style. Existing preview images are illustrative. Regenerate fixed-time captures with fixed inputs for direct comparisons. [Test vectors](fixtures/render-v1.json) · [Windows fixed-frame test](../test/test_lyrics_frames.cpp) · [Preview assets](../assets/previews/)
