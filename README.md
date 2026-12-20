# AIMP Desktop Lyrics Plus

Synchronized desktop lyrics for AIMP on Windows.

[简体中文](README_zh-CN.md) · [Русский](README_ru-RU.md)

## Lyrics and translations

- Read embedded lyrics, local LRC files, and lyrics from AIMP's lyrics service.
- Highlight sung text using word or character timings in enhanced LRC files. For standard LRC files, estimate highlighting from line timings.
- Show translations alongside the original lyrics using matching timestamps. Scroll long lines horizontally.

## Desktop display

- Show lyrics in a floating window or dock them to AIMP's main window.
- Set the background, keep the window on top, enable click-through, and adjust the docked font size separately.

## Styles and song sections

- Customize the font, size, gradients, outlines, and glow for sung and unsung text. Choose separate line transitions and per-character effects.
- Save named presets, assign a style to each song, and set the default for songs without an assignment. Export a readable list of song assignments and required fonts.
- Mark lyric sections to override line transitions or per-character effects and swap the appearance of sung and unsung text. Jump to a marker for preview, save markers in supported audio file tags, or share them as `.aimplsections` files.

## Song bundle tags

- Use **Write to Song** in **Song Styles** to save a bundle ID in a writable local MP3, FLAC, M4A, Ogg, or Opus file. The ID travels with the audio file.
- The plugin checks the current song when it loads and checks newly added playlist items in the background. When automatic downloads are enabled, it checks locally first and downloads each missing bundle once for all matching songs.
- **Song style** shows the assigned or resolved style name. A manual assignment takes priority, followed by the tagged bundle, the configured default, and the global style.
- If the download fails, playback continues and **Song Styles** shows the reason and a **Retry Download** button. Changing the lyric style preserves the song's playback position and play or pause state.

## Lyric bundles

- Select or drop local files to check fonts and effects before importing them as a batch. Results show missing items first. A fixed-size canvas previews the bundle using sample lyrics.
- Browse online bundles five per page, select a bundle to preview it, and install it from the same page. Online previews and installs verify the downloaded file's size and SHA-256.
- Use the project's GitHub Pages catalog or add a named HTTP, HTTPS, or HTTPS WebDAV mirror. Test the connection before saving new addresses or changed credentials. Switch, edit, or delete individual mirrors. Restoring the official mirror requires confirmation.
- Import local style and effect files in batches, and export a saved style with its effect dependencies as an `.aimplbundle` file.

[Self-hosted bundle mirrors](docs/mirror-hosting.en.md) · [Cross-platform rendering specification](docs/subtitle-rendering-spec.en.md)

## Effect previews

Rendered by the plugin with sample lyrics.

**Moonlit Longing — glow and sung-text highlighting**

![Moonlit Longing — glow and sung-text highlighting](assets/previews/moonlit.png)

**Radiant Mortal World — petals, particles, and trails during a line transition**

![Radiant Mortal World — petals, particles, and trails during a line transition](assets/previews/lanterns.png)

**Afterglow Unspent — bilingual display with a soft gold glow**

![Afterglow Unspent — bilingual display with a soft gold glow](assets/previews/afterglow.png)

## Credits and license

Thanks to **0x114514BB** for creating the original AIMP desktop lyrics plugin. **xigongyan** maintains this project under the [MIT License](LICENSE).

## Disclaimer

The plugin and sample lyric bundles are provided as is. See the [MIT License](LICENSE) for the warranty disclaimer and limitation of liability. The style library's bundles and animations were created primarily with AI assistance. Check the individual licenses of fonts and other assets before using or sharing them.
