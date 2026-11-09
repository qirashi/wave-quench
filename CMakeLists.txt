cmake_minimum_required(VERSION 3.25)

project(wwiser_tools
    VERSION 0.5.0
    DESCRIPTION "Editing Wwise sound banks"
    LANGUAGES C CXX)
# Shown after the number; empty for a release.
set(WWTOOLS_VERSION_STAGE "Alpha")

option(WWTOOLS_BUILD_GUI "Build the Qt application next to the command line tool" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

# `cmake --install` produces ./release by default: a portable folder with both
# programs and the Qt runtime.
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/release" CACHE PATH "" FORCE)
endif()
set(CMAKE_INSTALL_BINDIR ".")

# ---------------------------------------------------------------------------
# wwiserlib from the sources: a prebuilt GCC library can't be linked by MSVC.
# ---------------------------------------------------------------------------
set(WWISER_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(WWISER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(WWISER_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(external/wwiserlib EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# Version and icon of the executables. The resource compiler doesn't report the
# headers it reads, hence OBJECT_DEPENDS.
# ---------------------------------------------------------------------------
set(WWTOOLS_GENERATED "${CMAKE_BINARY_DIR}/generated")
configure_file(resources/version.h.in "${WWTOOLS_GENERATED}/version.h" @ONLY)

function(wwtools_add_version_info target description)
    target_include_directories(${target} PRIVATE "${WWTOOLS_GENERATED}")
    if(NOT WIN32)
        return()
    endif()
    set(WWTOOLS_ICON "${CMAKE_CURRENT_SOURCE_DIR}/resources/icon/wwiser_tools.ico")
    set(WWTOOLS_FILE_DESCRIPTION "${description}")
    set(WWTOOLS_FILE_NAME "${target}")
    set(rc "${WWTOOLS_GENERATED}/${target}.rc")
    configure_file(resources/version_info.rc.in "${rc}" @ONLY)
    set_source_files_properties("${rc}" PROPERTIES
        OBJECT_DEPENDS "${WWTOOLS_GENERATED}/version.h;${WWTOOLS_ICON}")
    target_sources(${target} PRIVATE "${rc}")
endfunction()

add_library(wwtools_warnings INTERFACE)
if(MSVC)
    # Only for C++: the resource compiler doesn't know these.
    target_compile_options(wwtools_warnings INTERFACE "$<$<COMPILE_LANGUAGE:CXX>:/W4;/permissive-;/utf-8>")
    target_compile_definitions(wwtools_warnings INTERFACE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
else()
    target_compile_options(wwtools_warnings INTERFACE -Wall -Wextra -Wpedantic)
endif()

# ---------------------------------------------------------------------------
# wwtools_core: loaded files, edits and saving. No Qt, so the command line
# tool builds without it.
# ---------------------------------------------------------------------------
add_library(wwtools_core STATIC
    src/core/bank_view.cpp
    src/core/bank_view.h
    src/core/blend.cpp
    src/core/blend.h
    src/core/changes.cpp
    src/core/changes.h
    src/core/ducking.cpp
    src/core/ducking.h
    src/core/plugin_layouts.cpp
    src/core/plugin_layouts.h
    src/core/effects.cpp
    src/core/effects.h
    src/core/event_pick.cpp
    src/core/event_pick.h
    src/core/event_tree.cpp
    src/core/event_tree.h
    src/core/loader.cpp
    src/core/loader.h
    src/core/media.cpp
    src/core/media.h
    src/core/media_names.cpp
    src/core/media_names.h
    src/core/name_bases.cpp
    src/core/name_bases.h
    src/core/modulators.cpp
    src/core/music.cpp
    src/core/music_length.cpp
    src/core/music_length.h
    src/core/references.cpp
    src/core/references.h
    src/core/variants.cpp
    src/core/variants.h
    src/core/decision_tree.cpp
    src/core/paths.cpp
    src/core/modulators.h
    src/core/node_text.cpp
    src/core/node_text.h
    src/core/parallel.cpp
    src/core/parallel.h
    src/core/replace_matching.cpp
    src/core/replace_matching.h
    src/core/rtpc.cpp
    src/core/rtpc.h
    src/core/states.cpp
    src/core/states.h
    src/core/wem_info.cpp
    src/core/wem_info.h
    src/core/workspace.cpp
    src/core/workspace.h
)
target_include_directories(wwtools_core PUBLIC src)
target_link_libraries(wwtools_core PUBLIC wwiser::wwiser PRIVATE wwtools_warnings)

# ---------------------------------------------------------------------------
# wwtools_i18n: every text the program shows, as keys, and their tables for
# each language (docs/localization.md). No Qt: the export uses it too.
# ---------------------------------------------------------------------------
add_library(wwtools_i18n STATIC
    src/i18n/language.cpp
    src/i18n/language.h
    src/i18n/text_table.h
    src/i18n/texts.cpp
    src/i18n/texts.h
    src/i18n/texts_en.cpp
    src/i18n/texts_ru.cpp
)
target_include_directories(wwtools_i18n PUBLIC src)
target_link_libraries(wwtools_i18n PRIVATE wwtools_warnings)

# ---------------------------------------------------------------------------
# wwtools_audio: decoding .wem (vgmstream), playing it (miniaudio), encoding
# Wwise Vorbis and the usual formats (WAV, FLAC, Ogg Vorbis).
# ---------------------------------------------------------------------------
include(cmake/audio.cmake)
add_library(wwtools_audio STATIC
    src/audio/batch_convert.cpp
    src/audio/batch_convert.h
    src/audio/batch_replace.cpp
    src/audio/batch_replace.h
    src/audio/bits.h
    src/audio/decoder.cpp
    src/audio/decoder.h
    src/audio/flac_encoder.cpp
    src/audio/flac_encoder.h
    src/audio/md5.cpp
    src/audio/mixdown.cpp
    src/audio/mixdown.h
    src/audio/md5.h
    src/audio/media_export.cpp
    src/audio/media_export.h
    src/audio/ogg_vorbis.cpp
    src/audio/ogg_vorbis.h
    src/audio/pcm.cpp
    src/audio/pcm.h
    src/audio/player.cpp
    src/audio/player.h
    src/audio/replacement.cpp
    src/audio/replacement.h
    src/audio/sound_format.cpp
    src/audio/sound_format.h
    src/audio/vorbis_encoder.cpp
    src/audio/vorbis_encoder.h
    src/audio/wav_file.cpp
    src/audio/wav_file.h
    src/audio/wem_encoder.cpp
    src/audio/wem_encoder.h
    src/audio/wem_vorbis.cpp
    src/audio/wem_vorbis.h
    src/audio/wwise_codebooks.h
    src/audio/wwise_setup.cpp
    src/audio/wwise_setup.h
)
target_include_directories(wwtools_audio PUBLIC src)
target_link_libraries(wwtools_audio
    PUBLIC wwtools_core
    PRIVATE wwtools_vgmstream wwtools_vorbis wwtools_wwise_codebooks wwtools_miniaudio wwtools_warnings)

# ---------------------------------------------------------------------------
# wwtool: the command line tool.
# ---------------------------------------------------------------------------
# Export of the open banks to a Wwise project (no Wwise needed).
add_library(wwtools_project STATIC
    src/project/builder.cpp
    src/project/builder_audio.cpp
    src/project/builder_effects.cpp
    src/project/builder_events.cpp
    src/project/builder_mixing.cpp
    src/project/builder_music.cpp
    src/project/builder_rtpc.cpp
    src/project/builder_states.cpp
    src/project/curves.cpp
    src/project/curves.h
    src/project/guid.cpp
    src/project/guid.h
    src/project/hash_name.cpp
    src/project/hash_name.h
    src/project/project_builder.h
    src/project/project_export.cpp
    src/project/project_export.h
    src/project/project_files.cpp
    src/project/project_files.h
    src/project/project_model.h
    src/project/property_rules.cpp
    src/project/property_rules.h
    src/project/wwise_object.cpp
    src/project/wwise_object.h
    src/project/xml.cpp
    src/project/xml.h
)
target_include_directories(wwtools_project PUBLIC src)
target_link_libraries(wwtools_project PUBLIC wwtools_core wwtools_i18n PRIVATE wwtools_audio wwtools_warnings)

add_executable(wwtool apps/cli/main.cpp)
target_link_libraries(wwtool PRIVATE wwtools_core wwtools_audio wwtools_project wwtools_warnings)
wwtools_add_version_info(wwtool "wwtool - Wwise banks from the command line")
wwtools_add_codec_dlls(wwtool)
install(TARGETS wwtool RUNTIME DESTINATION ".")

# Name bases that come with the program (docs/wwnames-format.md): next to the
# executables, in the build folder too.
set(WWTOOLS_NAME_BASES_DIR "${CMAKE_CURRENT_SOURCE_DIR}/data/WWNames")
function(wwtools_add_name_bases target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${WWTOOLS_NAME_BASES_DIR}" "$<TARGET_FILE_DIR:${target}>/WWNames"
        VERBATIM)
endfunction()
wwtools_add_name_bases(wwtool)
install(DIRECTORY "${WWTOOLS_NAME_BASES_DIR}/" DESTINATION "WWNames")

if(NOT WWTOOLS_BUILD_GUI)
    return()
endif()

# ---------------------------------------------------------------------------
# wwiser_tools: the Qt application.
# ---------------------------------------------------------------------------
# The look is Texture Core's (nvtt-converter). GuiPrivate: its title bar sets
# the frame margins of the native window (title_bar.cpp).
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui GuiPrivate Widgets Svg Concurrent)
qt_standard_project_setup(REQUIRES 6.10)

qt_add_executable(wwiser_tools WIN32
    apps/gui/add_sounds_dialog.cpp
    apps/gui/add_sounds_dialog.h
    apps/gui/application.cpp
    apps/gui/application.h
    apps/gui/blocks.h
    apps/gui/busy_bar.h
    apps/gui/buttons.cpp
    apps/gui/buttons.h
    apps/gui/card.cpp
    apps/gui/card.h
    apps/gui/changes_view.cpp
    apps/gui/changes_view.h
    apps/gui/contents_view.cpp
    apps/gui/contents_view.h
    apps/gui/encode_settings.cpp
    apps/gui/encode_settings.h
    apps/gui/events_list.cpp
    apps/gui/events_list.h
    apps/gui/explorer_model.cpp
    apps/gui/explorer_model.h
    apps/gui/explorer_view.cpp
    apps/gui/explorer_view.h
    apps/gui/extract_dialog.cpp
    apps/gui/extract_dialog.h
    apps/gui/field_edit.cpp
    apps/gui/field_edit.h
    apps/gui/fields_model.cpp
    apps/gui/fields_model.h
    apps/gui/fields_view.cpp
    apps/gui/fields_view.h
    apps/gui/gui_text.cpp
    apps/gui/gui_text.h
    apps/gui/icons.cpp
    apps/gui/icons.h
    apps/gui/inspector.cpp
    apps/gui/inspector.h
    apps/gui/layout_memory.cpp
    apps/gui/layout_memory.h
    apps/gui/log_view.cpp
    apps/gui/log_view.h
    apps/gui/main.cpp
    apps/gui/main_window.cpp
    apps/gui/main_window.h
    apps/gui/media_actions.cpp
    apps/gui/media_actions.h
    apps/gui/structure_actions.cpp
    apps/gui/structure_actions.h
    apps/gui/replace_folder_dialog.cpp
    apps/gui/replace_folder_dialog.h
    apps/gui/name_base_store.cpp
    apps/gui/name_base_store.h
    apps/gui/name_bases_dialog.cpp
    apps/gui/name_bases_dialog.h
    apps/gui/open_dialogs.cpp
    apps/gui/open_dialogs.h
    apps/gui/media_list_model.cpp
    apps/gui/media_list_model.h
    apps/gui/object_kinds.cpp
    apps/gui/object_kinds.h
    apps/gui/object_tree_model.cpp
    apps/gui/object_tree_model.h
    apps/gui/package_model.cpp
    apps/gui/package_model.h
    apps/gui/playback.cpp
    apps/gui/playback.h
    apps/gui/progress_window.cpp
    apps/gui/progress_window.h
    apps/gui/project_actions.cpp
    apps/gui/project_actions.h
    apps/gui/property_editor.cpp
    apps/gui/property_editor.h
    apps/gui/qt_text.h
    apps/gui/session.cpp
    apps/gui/session.h
    apps/gui/sound_converter.cpp
    apps/gui/sound_converter.h
    apps/gui/style.cpp
    apps/gui/style.h
    apps/gui/target.h
    apps/gui/title_bar.cpp
    apps/gui/title_bar.h
    apps/gui/transport.cpp
    apps/gui/transport.h
)
target_include_directories(wwiser_tools PRIVATE apps/gui)
target_link_libraries(wwiser_tools PRIVATE
    wwtools_core wwtools_audio wwtools_project wwtools_i18n wwtools_warnings Qt6::Widgets Qt6::Svg Qt6::Concurrent
    Qt6::GuiPrivate)
target_compile_definitions(wwiser_tools PRIVATE
    QT_NO_CAST_FROM_ASCII QT_NO_URL_CAST_FROM_STRING)
wwtools_add_version_info(wwiser_tools "Wwiser Tools")
wwtools_add_codec_dlls(wwiser_tools)
wwtools_add_name_bases(wwiser_tools)
if(WIN32)
    # open_dialogs.cpp: the system open window (IFileOpenDialog).
    target_link_libraries(wwiser_tools PRIVATE ole32 shell32 uuid)
endif()
qt_add_resources(wwiser_tools "app_assets"
    PREFIX "/app"
    BASE resources
    FILES resources/icon/wwiser_tools.ico
          resources/checkbox/checked.png resources/checkbox/checked@2x.png
          resources/checkbox/unchecked.png resources/checkbox/unchecked@2x.png)

# Qt's own texts in Russian (standard buttons, menus of text fields); ours
# are in src/i18n.
set(WWTOOLS_QT_RUSSIAN "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}/qtbase_ru.qm")
set_source_files_properties("${WWTOOLS_QT_RUSSIAN}" PROPERTIES QT_RESOURCE_ALIAS qtbase_ru.qm)
qt_add_resources(wwiser_tools "qt_translations"
    PREFIX "/i18n"
    FILES "${WWTOOLS_QT_RUSSIAN}")

install(TARGETS wwiser_tools RUNTIME DESTINATION ".")
qt_generate_deploy_app_script(
    TARGET wwiser_tools
    OUTPUT_SCRIPT deploy_script
    DEPLOY_TOOL_OPTIONS --no-opengl-sw --no-compiler-runtime --no-system-dxc-compiler
                        --no-system-d3d-compiler --no-translations)
install(SCRIPT ${deploy_script})
