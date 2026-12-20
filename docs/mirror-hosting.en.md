# Self-hosting a lyric bundle mirror

AIMP Desktop Lyrics Plus v2.1.2 can use any HTTP or HTTPS static file host that serves a `manifest.json` catalog and its referenced `.aimplbundle` files.

[简体中文](mirror-hosting.zh-CN.md) · [Русский](mirror-hosting.ru-RU.md)

## Hosting requirements

| Item | Requirement |
| --- | --- |
| Network | Anonymous mirrors support HTTP and HTTPS. For HTTPS, use a certificate trusted by Windows on the client. |
| Response | The final GET URL must return HTTP 200 and the original file bytes. Redirects are disabled. |
| Access | Public mirrors require no sign-in. Plugin builds with WebDAV support accept Basic or Digest authentication over HTTPS. Keep credentials and fragments out of URLs. |
| Catalog | UTF-8 JSON. Set `schemaVersion` to `1`. Maximum 512 KiB and 512 entries in `styles`. |
| Bundle | Use the `.aimplbundle` extension. The file must be between 1 byte and 256 KiB. Its exact length and SHA-256 must match the catalog. |

Use the same scheme, hostname, and port for the catalog and its self-hosted packages. URLs may be relative to the catalog, root-relative, or absolute and same-origin. The plugin also accepts the project's official GitHub Raw bundle URLs pinned to a 40-character lowercase commit SHA under `Styles/`. Prefer relative URLs for a portable mirror. Use ASCII path segments or percent-encode names in URLs.

You can copy the [official catalog](manifest.json) unchanged to mirror the catalog alone. With its original package URLs, clients still fetch the files from GitHub Raw. For a complete mirror, host the packages yourself and update their `download.url` fields.

## Directory and catalog

For example, publish `https://mirror.example.com/lyrics/manifest.json` and `https://mirror.example.com/lyrics/bundles/embers.aimplbundle`.

```json
{
  "schemaVersion": 1,
  "styles": [
    {
      "id": "embers",
      "name": "余烬",
      "minimumPluginVersion": "2.1.1",
      "download": {
        "file": "embers.aimplbundle",
        "url": "bundles/embers.aimplbundle",
        "sizeBytes": 3632,
        "sha256": "15d2101adee00b94e93be7c356985930be0adb44110272e8b3eeb80e36e4457f"
      }
    }
  ]
}
```

- `id` is the stable bundle identifier stored in song tags. It must be unique, at most 120 characters, and use ASCII letters, digits, periods, underscores, or hyphens. Keep the original ID when mirroring a bundle.
- `name` is the display name, up to 120 UTF-16 code units. For automatic installation from a song tag, match the package's `style.name` exactly.
- `minimumPluginVersion` uses three numeric components, such as `2.1.1`. Older clients skip the entry.
- `fonts`, `requirements`, and `description` are optional catalog metadata. Include required custom effects in the bundle. The plugin reports missing fonts, which are installed separately.

### Generating download metadata

| Field | Rule |
| --- | --- |
| `file` | Client-side filename ending in `.aimplbundle`, without directories and at most 120 UTF-16 code units. It may differ from the name in the URL. |
| `url` | Final HTTP or HTTPS download location, expressed in one of the supported URL forms above. |
| `sizeBytes` | Exact number of bytes in the published bundle, represented as a JSON integer. |
| `sha256` | The SHA-256 digest of those same bytes, represented as 64 lowercase hexadecimal characters. |

Read the ready-to-publish bundle as binary. Calculate its size and digest without converting text encodings or line endings. After uploading, fetch the file from its public URL and verify the same values. Recalculate both values whenever the contents change.

Upload updated packages before replacing the catalog. With a CDN, a new asset filename can avoid cached bytes colliding with a new checksum. Keep the same `id` when updating a bundle. Use a mirror you trust, since it serves both the catalog and its expected checksums.

## Checking the mirror in the plugin

1. Confirm the public catalog and package URLs return HTTP 200 directly. Check the downloaded package bytes against the catalog.
2. In **Bundles → Online Library → Add Address**, select **HTTP / HTTPS** or **WebDAV**, enter the catalog or directory URL, and supply credentials if needed. Run **Test Connection** before saving. Then select a bundle to verify preview and installation. Credentials are saved in Windows Credential Manager.
3. To test song-tag installation, use an AIMP profile without the package and enable automatic downloads. Play a song tagged with a matching `id`. After installation the song's style field should display the resolved style.

| Issue | What to check |
| --- | --- |
| Catalog fails to load | Check HTTPS, the response status, redirects, the schema, and every entry's limits and URL. One invalid entry can invalidate the catalog. |
| Entry is missing | Check the minimum plugin version. |
| Preview or installation fails | Confirm the package URL returns the file and verify its length, checksum, format, and effect dependencies. |
| A tagged song cannot find its bundle | Compare its exact ID with the catalog, check the automatic download switch, and try **Retry Download** in **Song Styles**. |

If the custom mirror is unavailable, the plugin keeps its address. Select another mirror or choose **Restore Default** to return to the official catalog.
