cmake_minimum_required(VERSION 3.15)
project(aimp_desktop_lyrics_plus VERSION 2.1.2 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# AIMP SDK headers
set(AIMP_SDK_DIR "${CMAKE_SOURCE_DIR}/../Sources/Cpp"
    CACHE PATH "Path to AIMP SDK C++ headers")
include_directories(${AIMP_SDK_DIR} src)

# --- Lyrics Provider (static lib) ---
add_library(lyrics_provider STATIC
    src/lyrics_provider.cpp
    src/lyrics_provider.h
)

# Embed the same effect-pack format accepted by the import dialog.
set(AIMP_EFFECT_PACK "${CMAKE_CURRENT_SOURCE_DIR}/Effects/builtin.aimpleffects")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AIMP_EFFECT_PACK}")
file(READ "${AIMP_EFFECT_PACK}" AIMP_BUILTIN_EFFECTS)
set(AIMP_ONLINE_CATALOG_PATH "${CMAKE_CURRENT_SOURCE_DIR}/docs/manifest.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AIMP_ONLINE_CATALOG_PATH}")
file(READ "${AIMP_ONLINE_CATALOG_PATH}" AIMP_ONLINE_CATALOG)
string(REPLACE "\n" ")CATALOG\"\nu8R\"CATALOG(" AIMP_ONLINE_CATALOG "${AIMP_ONLINE_CATALOG}")
configure_file(src/online_catalog_snapshot.h.in generated/online_catalog_snapshot.h @ONLY)
configure_file(src/effect_builtin.h.in generated/effect_builtin.h @ONLY)

include(FetchContent)
FetchContent_Declare(lyrics_lua
    URL https://www.lua.org/ftp/lua-5.4.8.tar.gz
    URL_HASH SHA256=4f18ddae154e793e46eeab727c59ef1c0c0c2b744e7b94219710d76f530629ae
)
FetchContent_Declare(lyrics_json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
    URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
    SOURCE_SUBDIR single_include
)
FetchContent_MakeAvailable(lyrics_json)
FetchContent_MakeAvailable(lyrics_lua)
FetchContent_Declare(taglib
    URL https://taglib.org/releases/taglib-2.3.1.tar.gz
    URL_HASH SHA256=a19d90e6fd41d09a0281ec0fe762d51491d7a6ccffc923c4f7868c5e647ca230
)
function(add_audio_tag_library)
    set(BUILD_TESTING OFF)
    set(BUILD_BINDINGS OFF)
    set(BUILD_SHARED_LIBS OFF)
    FetchContent_MakeAvailable(taglib)
endfunction()
add_audio_tag_library()
FetchContent_GetProperties(taglib)
configure_file("${taglib_SOURCE_DIR}/COPYING.MPL" generated/TagLib-LICENSE.txt COPYONLY)
configure_file("${taglib_SOURCE_DIR}/3rdparty/utfcpp/LICENSE" generated/utf8cpp-LICENSE.txt COPYONLY)
file(GLOB AIMP_LUA_SOURCES "${lyrics_lua_SOURCE_DIR}/src/*.c")
list(FILTER AIMP_LUA_SOURCES EXCLUDE REGEX "/(lua|luac|ltests|lbaselib|lcorolib|ldblib|liolib|lmathlib|loadlib|loslib|lstrlib|ltablib|lutf8lib|linit)\\.c$")

# --- Lyrics Window (static lib) ---
add_library(lyrics_window STATIC
    src/lyrics_window.cpp
    src/lyrics_window_playback.cpp
    src/lyrics_window_playback.h
    src/lyrics_window_layout.cpp
    src/lyrics_window_layout.h
    src/lyrics_window_style.cpp
    src/lyrics_window_style.h
    src/lyrics_window_preview.cpp
    src/lyrics_window_render.cpp
    src/lyrics_window_render.h
    src/lyrics_window_graphics.cpp
    src/lyrics_window_graphics.h
    src/lyrics_glyph_render.cpp
    src/lyrics_glyph_outline_cache.cpp
    src/lyrics_glyph_outline_cache.h
    src/lyrics_text_layout_cache.cpp
    src/lyrics_text_layout_cache.h
    src/lyrics_glyph_render.h
    src/lyrics_effect_render.cpp
    src/lyrics_effect_render.h
    src/lyrics_render_internal.h
    src/lyrics_window.h
    src/effect_plugins.cpp
    src/style_package_json.cpp
    src/style_package_json.h
    src/effect_draw_script.cpp
    src/effect_draw_script.h
    ${AIMP_LUA_SOURCES}
    src/effect_plugins.h
    src/font_dialog.cpp
    src/font_dialog.h
)
target_include_directories(lyrics_window PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/generated" "${lyrics_lua_SOURCE_DIR}/src"
    "${lyrics_json_SOURCE_DIR}/single_include")
target_link_libraries(lyrics_window PUBLIC
    lyrics_provider
    d2d1
    d3d11
    dwrite
    dxguid
)

# --- AIMP Plugin DLL ---
add_library(aimp_desktop_lyrics_plus SHARED
    src/plugin.cpp
    src/plugin.h
    src/song_styles.cpp
    src/song_styles.h
    src/song_section_tag.cpp
    src/song_section_tag.h
    src/song_bundle_sync.cpp
    src/song_bundle_sync.h
    src/options_frame.cpp
    src/options_bundle_analysis.cpp
    src/online_bundle_browser.cpp
    src/online_bundle_browser.h
    src/mirror_connection_dialog.cpp
    src/mirror_connection_dialog.h
    src/online_bundle_catalog.cpp
    src/online_bundle_catalog.h
    src/options_bundle_preview.cpp
    src/options_frame.h
    src/section_dialog.cpp
    src/section_dialog.h
)
target_link_libraries(aimp_desktop_lyrics_plus
    lyrics_window
    lyrics_provider
    comctl32
    comdlg32
    ole32
    winhttp
    bcrypt
    advapi32
    tag
)
target_compile_definitions(aimp_desktop_lyrics_plus PRIVATE
    AIMP_LYRICS_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
    AIMP_LYRICS_VERSION_MINOR=${PROJECT_VERSION_MINOR}
    AIMP_LYRICS_VERSION_PATCH=${PROJECT_VERSION_PATCH})
if(MSVC)
    set_source_files_properties(src/online_bundle_catalog.cpp PROPERTIES COMPILE_OPTIONS /utf-8)
endif()
target_include_directories(aimp_desktop_lyrics_plus PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/generated" "${lyrics_json_SOURCE_DIR}/single_include"
    "${taglib_SOURCE_DIR}/taglib" "${taglib_SOURCE_DIR}/taglib/toolkit"
    "${taglib_SOURCE_DIR}/taglib/mpeg" "${taglib_SOURCE_DIR}/taglib/mpeg/id3v2"
    "${taglib_SOURCE_DIR}/taglib/mpeg/id3v2/frames"
    "${taglib_BINARY_DIR}" "${taglib_BINARY_DIR}/taglib")
# Install: install the packaged .aimppack via AIMP (Options... -> Plugins -> Install)

# --- Standalone test executable ---
add_executable(test_lyrics_window
    test/test_lyrics_window.cpp
    test/lyrics_window_settings.cpp
    test/lyrics_window_settings.h
    test/settings_dialog.cpp
    test/settings_dialog.h
)
target_include_directories(test_lyrics_window PRIVATE test)
target_link_libraries(test_lyrics_window
    lyrics_window
    lyrics_provider
    comctl32
)

# --- simple_chardet standalone test (header-only, no AIMP deps) ---
add_executable(test_simple_chardet
    test/test_simple_chardet.cpp
)

# --- ParseLRC encoding integration test ---
add_executable(test_parse_lrc
    test/test_parse_lrc.cpp
    src/lyrics_provider.cpp
    src/lyrics_provider.h
)
target_compile_options(test_parse_lrc PRIVATE /utf-8)

# --- Song style persistence and share format ---
add_executable(test_song_styles
    test/test_song_styles.cpp
    src/song_styles.cpp
)

target_link_libraries(test_song_styles PRIVATE lyrics_window)

add_executable(test_effect_plugins test/test_effect_plugins.cpp)
target_link_libraries(test_effect_plugins PRIVATE lyrics_window)

add_executable(test_lyrics_frames test/test_lyrics_frames.cpp)
target_link_libraries(test_lyrics_frames PRIVATE lyrics_window)
