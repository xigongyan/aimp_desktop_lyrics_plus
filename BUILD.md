# 构建 / Build

[中文](#本地构建) | [English](#local-build) | [Русский](#сборка)

## 本地构建

环境要求：以下组合经测试通过（更高版本未实测，一般也可直接使用）：

- Visual Studio 2019 16.11.23
- Windows 10 SDK 10.0.19041
- CMake 3.28.1
- Ninja 1.11.1
- AIMP SDK v5.40（[下载](https://aimp.ru/?do=download&os=desktop&cat=sdk)）

AIMP SDK 的 C++ 头文件默认预期位于本仓库的 `../Sources/Cpp`
（即与 AIMP SDK 目录相邻）；如需指定其他位置，可传入
`-DAIMP_SDK_DIR=...`。

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

产物：`build/aimp_desktop_lyrics_plus.dll`（插件）与
`build/test_lyrics_window.exe`（独立测试程序）。

分发时请将插件打包为 `.aimppack`（一个 zip：内含 `aimp_desktop_lyrics_plus`
文件夹，其中 64 位 DLL 位于 `x64/` 下，另含 `Langs/`）。

### 发布提交与标签

1. 提交本次发布的代码、版本号、发行说明、样式清单和字幕包，记录最终发布提交的 SHA。
2. 在该提交上重新构建并验证安装包，使用环境和版本号命名产物，例如 `aimp_desktop_lyrics_plus_windows_x86_64_v2.0.4.aimppack`。
3. 先推送发布提交，再为核对过的提交创建附注标签并推送。标签附注首行写发行标题，空一行后写 Markdown 发行说明。用 `git ls-remote origin 'refs/tags/v2.0.4' 'refs/tags/v2.0.4^{}'` 验证远端标签；如果使用附注标签，同时检查带 `^{}` 后缀的解引用结果。发布提交的 SHA 应与标签最终指向的提交一致。
4. 在 GitHub Release 中选择已经核对的标签。发布页自动生成的源码 ZIP 和 TAR.GZ 取自标签指向的提交。重新下载源码包，确认版本号、`Styles` 目录和样式清单与这次发布一致。

---

## Local Build

Requirements: the following combination has been tested (newer versions
are not verified, but generally work as well):

- Visual Studio 2019 16.11.23
- Windows 10 SDK 10.0.19041
- CMake 3.28.1
- Ninja 1.11.1
- AIMP SDK v5.40 ([Download](https://aimp.ru/?do=download&os=desktop&cat=sdk))

The AIMP SDK C++ headers are expected at `../Sources/Cpp` relative to this
repository (i.e. the repository sits next to the AIMP SDK directory). Use
`-DAIMP_SDK_DIR=...` to point at a different location.

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Outputs: `build/aimp_desktop_lyrics_plus.dll` (plugin) and
`build/test_lyrics_window.exe` (standalone test).

To distribute, package the plugin as an `.aimppack` (a zip containing the
`aimp_desktop_lyrics_plus` folder with the 64-bit DLL under `x64/` and `Langs/`).

---

## Сборка

Требования: проверена следующая комбинация (более новые версии не
проверялись, но обычно тоже подходят):

- Windows 11
- Visual Studio 2019 (16.11.23)
- Windows 10 SDK (10.0.19041)
- CMake (3.28.1)
- Ninja (1.11.1)
- AIMP SDK v5.40 ([Скачать](https://aimp.ru/?do=download&os=desktop&cat=sdk))

Заголовочные файлы C++ из AIMP SDK ожидаются в `../Sources/Cpp`
относительно этого репозитория (т.е. репозиторий расположен рядом с
каталогом AIMP SDK). Чтобы указать другое расположение, передайте
`-DAIMP_SDK_DIR=...`.

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Результат: `build/aimp_desktop_lyrics_plus.dll` (плагин) и
`build/test_lyrics_window.exe` (автономный тест).

Для распространения упакуйте плагин в `.aimppack` (zip, содержащий папку
`aimp_desktop_lyrics_plus` с 64-битной DLL в `x64/` и папкой `Langs/`).