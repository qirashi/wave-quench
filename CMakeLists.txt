cmake_minimum_required(VERSION 3.25)

project(wavequench
    VERSION 1.4.0
    DESCRIPTION "Editing game sound banks"
    LANGUAGES C CXX)
# Shown after the number; empty for a release.
set(WAVEQUENCH_VERSION_STAGE "")
set(WAVEQUENCH_VERSION_DISPLAY "${PROJECT_VERSION}")
if(WAVEQUENCH_VERSION_STAGE)
    string(APPEND WAVEQUENCH_VERSION_DISPLAY " ${WAVEQUENCH_VERSION_STAGE}")
endif()

option(WAVEQUENCH_BUILD_GUI "Build the Qt application next to the command line tool" ON)
option(WAVEQUENCH_BUILD_TESTS "Build and register regression tests" OFF)
option(WAVEQUENCH_PACKAGE_MSVC_RUNTIME "Enable the optional app-local MSVC runtime install component" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    string(TOLOWER "${CMAKE_SYSTEM_NAME}" package_os)
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" package_arch)
    if(package_arch MATCHES "^(amd64|x86_64|x64)$")
        set(package_arch "x64")
    elseif(package_arch MATCHES "^(arm64|aarch64)$")
        set(package_arch "arm64")
    endif()
    set(package_variant "gui")
    if(NOT WAVEQUENCH_BUILD_GUI)
        set(package_variant "cli")
    endif()
    set(package_config "release")
    if(CMAKE_BUILD_TYPE)
        string(TOLOWER "${CMAKE_BUILD_TYPE}" package_config)
    endif()
    set(package_name "${package_os}-${package_arch}-${package_variant}-${package_config}")
    if(WAVEQUENCH_PACKAGE_MSVC_RUNTIME)
        string(APPEND package_name "-portable")
    endif()
    set(CMAKE_INSTALL_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/dist/${package_name}" CACHE PATH "" FORCE)
endif()
set(CMAKE_INSTALL_BINDIR ".")

if(WAVEQUENCH_BUILD_GUI)
    set(WAVEQUENCH_MIN_QT_VERSION 6.10)
    set(qt_components Core Gui Widgets Concurrent Network)
    if(WIN32)
        # The Windows title bar uses GuiPrivate to set native window frame margins.
        list(APPEND qt_components GuiPrivate)
        set(QT_NO_PRIVATE_MODULE_WARNING ON)
    endif()
    find_package(Qt6 ${WAVEQUENCH_MIN_QT_VERSION} REQUIRED COMPONENTS ${qt_components})
    message(STATUS "Wave Quench GUI uses Qt ${Qt6_VERSION} (${Qt6_DIR})")
endif()

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" DESTINATION ".")

if(WAVEQUENCH_PACKAGE_MSVC_RUNTIME)
    if(NOT MSVC)
        message(FATAL_ERROR "The app-local MSVC runtime requires an MSVC build.")
    endif()
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
    include(InstallRequiredSystemLibraries)
    foreach(runtime_name IN ITEMS msvcp140.dll vcruntime140.dll vcruntime140_1.dll)
        if(NOT EXISTS "${MSVC_CRT_DIR}/${runtime_name}")
            message(FATAL_ERROR "Missing ${runtime_name} in the Visual Studio redistributable directory.")
        endif()
    endforeach()
    install(FILES ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS}
        DESTINATION "." CONFIGURATIONS Release
        COMPONENT MSVCRuntime EXCLUDE_FROM_ALL)
endif()

# ---------------------------------------------------------------------------
# wwiserlib from the sources: a prebuilt GCC library can't be linked by MSVC.
# ---------------------------------------------------------------------------
set(WWISER_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(WWISER_BUILD_TESTS ${WAVEQUENCH_BUILD_TESTS} CACHE BOOL "" FORCE)
set(WWISER_INSTALL OFF CACHE BOOL "" FORCE)
if(WAVEQUENCH_BUILD_TESTS)
    enable_testing()
    set(WWISER_TESTDATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/wwise2019"
        CACHE PATH "Banks and reference dumps for regression tests")
    add_subdirectory(external/wwiserlib)
else()
    add_subdirectory(external/wwiserlib EXCLUDE_FROM_ALL)
endif()
get_directory_property(WAVEQUENCH_WWISERLIB_VERSION DIRECTORY external/wwiserlib DEFINITION PROJECT_VERSION)
install(FILES external/wwiserlib/LICENSE DESTINATION "licenses" RENAME "wwiserlib.txt")
install(FILES resources/licenses/wwiser.txt DESTINATION "licenses")

# ---------------------------------------------------------------------------
# Version and icon of the executables. The resource compiler doesn't report the
# headers it reads, hence OBJECT_DEPENDS.
# ---------------------------------------------------------------------------
set(WAVEQUENCH_GENERATED "${CMAKE_BINARY_DIR}/generated")
configure_file(resources/version.h.in "${WAVEQUENCH_GENERATED}/version.h" @ONLY)

function(wavequench_add_version_info target description)
    target_include_directories(${target} PRIVATE "${WAVEQUENCH_GENERATED}")
    if(NOT WIN32)
        return()
    endif()
    set(WAVEQUENCH_ICON "${CMAKE_CURRENT_SOURCE_DIR}/resources/icon/WaveQuench.ico")
    set(WAVEQUENCH_FILE_DESCRIPTION "${description}")
    get_target_property(WAVEQUENCH_FILE_NAME ${target} OUTPUT_NAME)
    set(rc "${WAVEQUENCH_GENERATED}/${target}.rc")
    configure_file(resources/version_info.rc.in "${rc}" @ONLY)
    set_source_files_properties("${rc}" PROPERTIES
        OBJECT_DEPENDS "${WAVEQUENCH_GENERATED}/version.h;${WAVEQUENCH_ICON}")
    target_sources(${target} PRIVATE "${rc}")
endfunction()

add_library(wavequench_build_options INTERFACE)
if(MSVC)
    # Only for C++: the resource compiler doesn't know these.
    target_compile_options(wavequench_build_options INTERFACE
        "$<$<COMPILE_LANGUAGE:CXX>:/W4;/permissive-;/utf-8>"
        "$<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release>>:/Gy;/Gw;/diagnostics:caret>")
    target_compile_definitions(wavequench_build_options INTERFACE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_options(wavequench_build_options INTERFACE "$<$<CONFIG:Release>:/OPT:REF>")
else()
    target_compile_options(wavequench_build_options INTERFACE -Wall -Wextra -Wpedantic)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
        # Match per-function and per-data sections with linker garbage collection.
        target_compile_options(wavequench_build_options INTERFACE "$<$<CONFIG:Release>:-ffunction-sections;-fdata-sections>")
        target_link_options(wavequench_build_options INTERFACE "$<$<CONFIG:Release>:LINKER:--gc-sections>")
    endif()
endif()

# miniz 3.0.2: the zip of a mod project (.wqmod). Built from its four sources;
# its own CMake file installs the library. MINIZ_EXPORT is empty: static.
set(MINIZ_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/miniz")
if(NOT EXISTS "${MINIZ_DIR}/miniz_zip.c")
    message(FATAL_ERROR "external/miniz is empty: git submodule update --init")
endif()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/miniz/miniz_export.h"
    CONTENT "#pragma once\n#define MINIZ_EXPORT\n")
add_library(wavequench_miniz STATIC
    "${MINIZ_DIR}/miniz.c" "${MINIZ_DIR}/miniz_tdef.c" "${MINIZ_DIR}/miniz_tinfl.c" "${MINIZ_DIR}/miniz_zip.c")
target_include_directories(wavequench_miniz PUBLIC "${MINIZ_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/miniz")
target_compile_definitions(wavequench_miniz PUBLIC MINIZ_NO_ZLIB_COMPATIBLE_NAMES PRIVATE _CRT_SECURE_NO_WARNINGS)
if(MSVC)
    target_compile_options(wavequench_miniz PRIVATE /W0)
endif()
install(FILES "${MINIZ_DIR}/LICENSE" DESTINATION "licenses" RENAME "miniz.txt")

# ---------------------------------------------------------------------------
# wavequench_core: loaded files, edits and saving. No Qt, so the command line
# tool builds without it.
# ---------------------------------------------------------------------------
add_library(wavequench_core STATIC
    src/core/bank_view.cpp
    src/core/bank_view.h
    src/core/block_value.cpp
    src/core/block_value.h
    src/core/blend.cpp
    src/core/blend.h
    src/core/changes.cpp
    src/core/changes.h
    src/core/curve_edit.cpp
    src/core/reflect.cpp
    src/core/curve_edit.h
    src/core/decision_tree.cpp
    src/core/decision_tree.h
    src/core/ducking.cpp
    src/core/ducking.h
    src/core/edit_tools.h
    src/core/effects.cpp
    src/core/effects.h
    src/core/event_groups.cpp
    src/core/event_groups.h
    src/core/event_index.cpp
    src/core/event_pick.cpp
    src/core/event_pick.h
    src/core/event_pick_containers.cpp
    src/core/event_pick_music.cpp
    src/core/event_pick_playlist.cpp
    src/core/event_pick_transition.cpp
    src/core/event_picker.h
    src/core/event_reports.cpp
    src/core/event_reports.h
    src/core/event_tree.cpp
    src/core/event_tree.h
    src/core/field_path.cpp
    src/core/field_path.h
    src/core/files.cpp
    src/core/files.h
    src/core/history.cpp
    src/core/history.h
    src/core/json.cpp
    src/core/json.h
    src/core/linked_files.cpp
    src/core/linked_files.h
    src/core/loader.cpp
    src/core/loader.h
    src/core/media.cpp
    src/core/media.h
    src/core/media_checks.cpp
    src/core/media_checks.h
    src/core/media_names.cpp
    src/core/media_names.h
    src/core/media_reader.cpp
    src/core/media_reader.h
    src/core/mod_project.cpp
    src/core/mod_project.h
    src/core/mod_project_apply.cpp
    src/core/mod_project_json.cpp
    src/core/mod_project_json.h
    src/core/modulators.cpp
    src/core/modulators.h
    src/core/music.cpp
    src/core/music.h
    src/core/music_edit.cpp
    src/core/music_edit.h
    src/core/music_sync.cpp
    src/core/music_sync.h
    src/core/media_import.cpp
    src/core/name_bases.cpp
    src/core/name_bases.h
    src/core/node_text.cpp
    src/core/node_text.h
    src/core/object_params.cpp
    src/core/object_params.h
    src/core/object_search.cpp
    src/core/object_search.h
    src/core/parallel.cpp
    src/core/parallel.h
    src/core/paths.cpp
    src/core/paths.h
    src/core/plugin_layouts.cpp
    src/core/plugin_layouts.h
    src/core/prop_edit.cpp
    src/core/prop_edit.h
    src/core/property_table.cpp
    src/core/property_table.h
    src/core/replace_matching.cpp
    src/core/replace_matching.h
    src/core/rtpc.cpp
    src/core/rtpc.h
    src/core/soundseed_air.cpp
    src/core/soundseed_air.h
    src/core/states.cpp
    src/core/states.h
    src/core/strings.h
    src/core/value_spec.h
    src/core/variants.cpp
    src/core/variants.h
    src/core/workspace.cpp
    src/core/fnv_search.cpp
    src/core/version_compare.cpp
    src/core/workspace.h
    src/core/workspace_cancel.cpp
    src/core/workspace_changes.cpp
    src/core/workspace_references.cpp
    src/core/workspace_languages.cpp
    src/core/workspace_media.cpp
    src/core/workspace_save.cpp
    src/core/workspace_structure.cpp
    src/core/xorpad_apply.cpp
    src/core/xorpad_apply.h
    src/core/zip_archive.cpp
    src/core/zip_archive.h
)
target_include_directories(wavequench_core PUBLIC src)
target_link_libraries(wavequench_core
    PUBLIC wwiser::wwiser wavequench_i18n
    PRIVATE wavequench_miniz wavequench_build_options)

# ---------------------------------------------------------------------------
# wavequench_i18n: every text the program shows, as keys, and their tables for
# each language. No Qt: the export uses it too.
# ---------------------------------------------------------------------------
add_library(wavequench_i18n STATIC
    src/i18n/language.cpp
    src/i18n/language.h
    src/i18n/text_table.h
    src/i18n/texts.cpp
    src/i18n/texts.h
    src/i18n/texts_en.cpp
    src/i18n/texts_ru.cpp
)
target_include_directories(wavequench_i18n PUBLIC src)
target_link_libraries(wavequench_i18n PRIVATE wavequench_build_options)

# ---------------------------------------------------------------------------
# wavequench_audio: decoding .wem (vgmstream), playing it (miniaudio), encoding
# .wem (Vorbis, Opus, ADPCM, PCM) and the usual formats (WAV, FLAC, Ogg Vorbis, MP3 with LAME).
# ---------------------------------------------------------------------------
include(cmake/audio.cmake)
add_library(wavequench_audio STATIC
    src/audio/adpcm_encoder.cpp
    src/audio/adpcm_encoder.h
    src/audio/batch_convert.cpp
    src/audio/batch_convert.h
    src/audio/batch_replace.cpp
    src/audio/batch_replace.h
    src/audio/bits.h
    src/audio/decoder.cpp
    src/audio/decoder.h
    src/audio/flac_encoder.cpp
    src/audio/flac_encoder.h
    src/audio/live_mix.cpp
    src/audio/live_mix.h
    src/audio/md5.cpp
    src/audio/md5.h
    src/audio/media_export.cpp
    src/audio/media_export.h
    src/audio/mp3_encoder.cpp
    src/audio/mp3_encoder.h
    src/audio/ogg_stream.cpp
    src/audio/ogg_stream.h
    src/audio/ogg_vorbis.cpp
    src/audio/ogg_vorbis.h
    src/audio/pcm.cpp
    src/audio/pcm.h
    src/audio/player.cpp
    src/audio/player.h
    src/audio/replacement.cpp
    src/audio/replacement.h
    src/audio/riff.cpp
    src/audio/riff.h
    src/audio/riff_loop.cpp
    src/audio/riff_loop.h
    src/audio/riff_markers.cpp
    src/audio/riff_markers.h
    src/audio/sound_source.h
    src/audio/sound_format.cpp
    src/audio/sound_format.h
    src/audio/spectrum.cpp
    src/audio/spectrum.h
    src/audio/vorbis_encoder.cpp
    src/audio/vorbis_encoder.h
    src/audio/wav_file.cpp
    src/audio/convolution_ir.cpp
    src/audio/wav_file.h
    src/audio/wem_analysis.cpp
    src/audio/wem_analysis.h
    src/audio/wem_chunks.cpp
    src/audio/wem_chunks.h
    src/audio/wem_codebooks.h
    src/audio/wem_decoder_memory.cpp
    src/audio/wem_decoder_memory.h
    src/audio/wem_encoder.cpp
    src/audio/wem_encoder.h
    src/audio/wem_format.cpp
    src/audio/wem_format.h
    src/audio/wem_opus.cpp
    src/audio/wem_opus.h
    src/audio/wem_pcm.cpp
    src/audio/wem_pcm.h
    src/audio/wem_setup.cpp
    src/audio/wem_setup.h
    src/audio/wem_vorbis.cpp
    src/audio/wem_vorbis.h
)
target_include_directories(wavequench_audio PUBLIC src)
target_link_libraries(wavequench_audio
    PUBLIC wavequench_core
    PRIVATE wavequench_vgmstream wavequench_vorbis wavequench_wem_codebooks wavequench_miniaudio wavequench_lame
            wavequench_opus wavequench_build_options)

# ---------------------------------------------------------------------------
# wavequench_cli: the command-line tool.
# ---------------------------------------------------------------------------
# Export of the open banks to a 2019.2 project of the authoring tool (which isn't needed).
add_library(wavequench_project STATIC
    src/project/builder.cpp
    src/project/builder_audio.cpp
    src/project/builder_audio_settings.cpp
    src/project/builder_containers.cpp
    src/project/builder_effects.cpp
    src/project/builder_events.cpp
    src/project/builder_mixing.cpp
    src/project/builder_music.cpp
    src/project/builder_rtpc.cpp
    src/project/builder_sounds.cpp
    src/project/builder_states.cpp
    src/project/curves.cpp
    src/project/curves.h
    src/project/guid.cpp
    src/project/guid.h
    src/project/project_builder.h
    src/project/project_export.cpp
    src/project/project_2023.cpp
    src/project/project_2023.h
    src/project/project_export.h
    src/project/project_files.cpp
    src/project/project_files.h
    src/project/project_model.h
    src/project/project_object.cpp
    src/project/project_object.h
    src/project/property_rules.cpp
    src/project/property_rules.h
    src/project/xml.cpp
    src/project/xml.h
)
target_include_directories(wavequench_project PUBLIC src)
target_link_libraries(wavequench_project
    PUBLIC wavequench_core wavequench_i18n
    PRIVATE wavequench_audio wavequench_build_options)

add_executable(wavequench_cli
    apps/cli/commands.h
    apps/cli/apply.cpp
    apps/cli/check.cpp
    apps/cli/common.cpp
    apps/cli/common.h
    apps/cli/convert.cpp
    apps/cli/dump.cpp
    apps/cli/encode.cpp
    apps/cli/events.cpp
    apps/cli/check_streamed.cpp
    apps/cli/merge_report_names.cpp
    apps/cli/extract.cpp
    apps/cli/find.cpp
    apps/cli/fnv.cpp
    apps/cli/info.cpp
    apps/cli/main.cpp
    apps/cli/options.cpp
    apps/cli/options.h
    apps/cli/properties.cpp
    apps/cli/project.cpp
    apps/cli/refs.cpp
    apps/cli/replace.cpp
    apps/cli/search.cpp
    apps/cli/variant.cpp
    apps/cli/wav.cpp
    apps/cli/xorpad.cpp
)
set_target_properties(wavequench_cli PROPERTIES OUTPUT_NAME wave-quench-cli)
set_source_files_properties(apps/cli/options.cpp PROPERTIES
    COMPILE_DEFINITIONS "WAVEQUENCH_CLI_NAME=\"$<TARGET_FILE_BASE_NAME:wavequench_cli>\"")
target_link_libraries(wavequench_cli PRIVATE wavequench_core wavequench_audio wavequench_project wavequench_build_options)
wavequench_add_version_info(wavequench_cli "Wave Quench - sound banks from the command line")
wavequench_add_codec_dlls(wavequench_cli)
install(TARGETS wavequench_cli RUNTIME DESTINATION ".")

# Ship the bundled name bases and xorpads next to the executables, in the build folder too.
set(WAVEQUENCH_NAMES_DIR "${CMAKE_CURRENT_SOURCE_DIR}/data/names")
set(WAVEQUENCH_XORPADS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/data/xorpads")
set(WAVEQUENCH_RETIRED_NAME_BASES tb_events.wqn wotb_events.wqn wot_languages.wqn)
function(wavequench_add_data target)
    set(names_dir "$<TARGET_FILE_DIR:${target}>/WaveQuench/names")
    set(xorpads_dir "$<TARGET_FILE_DIR:${target}>/WaveQuench/xorpads")
    set(retired_bases ${WAVEQUENCH_RETIRED_NAME_BASES})
    list(TRANSFORM retired_bases PREPEND "${names_dir}/")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${WAVEQUENCH_NAMES_DIR}" "${names_dir}"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${WAVEQUENCH_XORPADS_DIR}" "${xorpads_dir}"
        COMMAND "${CMAKE_COMMAND}" -E rm -f ${retired_bases}
        VERBATIM)
endfunction()
wavequench_add_data(wavequench_cli)
if(WAVEQUENCH_BUILD_TESTS)
    add_subdirectory(tests)
endif()
install(DIRECTORY "${WAVEQUENCH_NAMES_DIR}/" DESTINATION "WaveQuench/names" FILES_MATCHING PATTERN "*.wqn")
install(DIRECTORY "${WAVEQUENCH_XORPADS_DIR}/" DESTINATION "WaveQuench/xorpads"
    FILES_MATCHING PATTERN "xorpad.bin")
foreach(retired_base IN LISTS WAVEQUENCH_RETIRED_NAME_BASES)
    install(CODE "file(REMOVE \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/WaveQuench/names/${retired_base}\")")
endforeach()

if(NOT WAVEQUENCH_BUILD_GUI)
    return()
endif()

# ---------------------------------------------------------------------------
# wavequench: the Qt application, wave-quench.
# ---------------------------------------------------------------------------
qt_standard_project_setup(REQUIRES ${WAVEQUENCH_MIN_QT_VERSION})

# ---------------------------------------------------------------------------
# wavequench_icons: ready-made PNG icons, a folder for each pixel size
# (resources/icons/<px>/<name>.png, white, tinted at paint time).
# Codicons among them are CC BY 4.0, see resources/icons/SOURCE.md.
# ---------------------------------------------------------------------------
add_library(wavequench_icons STATIC
    src/icons/icons.cpp
    src/icons/icons.h
)
target_include_directories(wavequench_icons PUBLIC src)
target_link_libraries(wavequench_icons PUBLIC Qt6::Gui PRIVATE wavequench_build_options)
target_compile_definitions(wavequench_icons PRIVATE QT_NO_CAST_FROM_ASCII QT_NO_URL_CAST_FROM_STRING)
file(GLOB_RECURSE WAVEQUENCH_ICON_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/*.png")
qt_add_resources(wavequench_icons "icons"
    PREFIX "/icons"
    BASE resources/icons
    FILES ${WAVEQUENCH_ICON_FILES})
install(FILES resources/icons/codicons-LICENSE DESTINATION "licenses" RENAME "codicons.txt")

add_library(wavequench_gui STATIC
    apps/gui/add_sounds_dialog.cpp
    apps/gui/add_sounds_dialog.h
    apps/gui/application.cpp
    apps/gui/application.h
    apps/gui/application_style.cpp
    apps/gui/application_style.h
    apps/gui/application_style_draw.cpp
    apps/gui/blocks.h
    apps/gui/bank_reparse.h
    apps/gui/bus_picker.cpp
    apps/gui/bus_picker.h
    apps/gui/busy_bar.h
    apps/gui/buttons.cpp
    apps/gui/buttons.h
    apps/gui/card.cpp
    apps/gui/card.h
    apps/gui/changes_view.cpp
    apps/gui/changes_view.h
    apps/gui/curve_graph.cpp
    apps/gui/curve_graph.h
    apps/gui/contents_graph.cpp
    apps/gui/contents_graph.h
    apps/gui/contents_view.cpp
    apps/gui/fnv_dialog.cpp
    apps/gui/version_compare_dialog.cpp
    apps/gui/contents_view.h
    apps/gui/encode_settings.cpp
    apps/gui/encode_settings.h
    apps/gui/event_search_dialog.cpp
    apps/gui/event_search_dialog.h
    apps/gui/events_list.cpp
    apps/gui/events_list.h
    apps/gui/explorer_filter.cpp
    apps/gui/explorer_filter.h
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
    apps/gui/focus.h
    apps/gui/gui_text.cpp
    apps/gui/gui_text.h
    apps/gui/input_place.h
    apps/gui/inspector.cpp
    apps/gui/inspector.h
    apps/gui/item_view.h
    apps/gui/layout_memory.cpp
    apps/gui/layout_memory.h
    apps/gui/log_view.cpp
    apps/gui/log_view.h
    apps/gui/main_window.cpp
    apps/gui/main_window.h
    apps/gui/media_actions.cpp
    apps/gui/media_actions.h
    apps/gui/media_list_model.cpp
    apps/gui/media_list_model.h
    apps/gui/name_base_store.cpp
    apps/gui/name_base_store.h
    apps/gui/name_base_updater.cpp
    apps/gui/name_base_updater.h
    apps/gui/name_bases_dialog.cpp
    apps/gui/name_bases_dialog.h
    apps/gui/object_kinds.cpp
    apps/gui/object_kinds.h
    apps/gui/object_tree_model.cpp
    apps/gui/object_tree_model.h
    apps/gui/open_dialogs.cpp
    apps/gui/open_dialogs.h
    apps/gui/package_model.cpp
    apps/gui/package_model.h
    apps/gui/page_stack.cpp
    apps/gui/page_stack.h
    apps/gui/page_tabs.cpp
    apps/gui/page_tabs.h
    apps/gui/param_names.cpp
    apps/gui/param_names.h
    apps/gui/playback.cpp
    apps/gui/playback.h
    apps/gui/problems_view.cpp
    apps/gui/problems_view.h
    apps/gui/progress_window.cpp
    apps/gui/progress_window.h
    apps/gui/project_actions.cpp
    apps/gui/project_actions.h
    apps/gui/property_editor.cpp
    apps/gui/property_editor.h
    apps/gui/property_editor_blend.cpp
    apps/gui/property_editor_files.cpp
    apps/gui/property_editor_music.cpp
    apps/gui/property_editor_object.cpp
    apps/gui/property_editor_params.cpp
    apps/gui/property_editor_switches.cpp
    apps/gui/qt_text.h
    apps/gui/replace_folder_dialog.cpp
    apps/gui/replace_folder_dialog.h
    apps/gui/scroll_bars.cpp
    apps/gui/scroll_bars.h
    apps/gui/search_view.cpp
    apps/gui/search_view.h
    apps/gui/session.cpp
    apps/gui/session.h
    apps/gui/sound_converter.cpp
    apps/gui/sound_converter.h
    apps/gui/structure_actions.cpp
    apps/gui/structure_actions.h
    apps/gui/style.cpp
    apps/gui/style.h
    apps/gui/style_filter.cpp
    apps/gui/style_filter.h
    apps/gui/style_parts.h
    apps/gui/style_sheets.cpp
    apps/gui/style_sheets.h
    apps/gui/switch_assign_list.cpp
    apps/gui/switch_assign_list.h
    apps/gui/target.h
    apps/gui/title_bar.cpp
    apps/gui/title_bar.h
    apps/gui/transport.cpp
    apps/gui/transport.h
    apps/gui/transport_choice.cpp
    apps/gui/transport_parts.cpp
    apps/gui/transport_parts.h
    apps/gui/transport_plan.cpp
    apps/gui/value_table.cpp
    apps/gui/value_table.h
    apps/gui/welcome_page.cpp
    apps/gui/welcome_page.h
    apps/gui/xorpad_bases_dialog.cpp
    apps/gui/xorpad_bases_dialog.h
    apps/gui/xorpad_store.cpp
    apps/gui/xorpad_store.h
    apps/gui/xorpad_tool_dialog.cpp
    apps/gui/xorpad_tool_dialog.h
    apps/gui/xorpad_updater.cpp
    apps/gui/xorpad_updater.h
)
qt_add_executable(wavequench WIN32 apps/gui/main.cpp)
target_link_libraries(wavequench PRIVATE wavequench_gui)
set_target_properties(wavequench PROPERTIES OUTPUT_NAME wave-quench)

qt_add_executable(wavequench_player WIN32
    apps/player/audio_playback.cpp
    apps/player/audio_playback.h
    apps/player/file_associations.cpp
    apps/player/file_associations.h
    apps/player/format_icons.h
    apps/player/main.cpp
    apps/player/player_window.cpp
    apps/player/player_window.h
    apps/player/single_instance.cpp
    apps/player/single_instance.h
)
target_link_libraries(wavequench_player PRIVATE wavequench_gui)
set_target_properties(wavequench_player PROPERTIES OUTPUT_NAME wave-quench-player)
target_include_directories(wavequench_player PRIVATE "${WAVEQUENCH_GENERATED}")
set(WAVEQUENCH_PLAYER_ICON "${CMAKE_CURRENT_SOURCE_DIR}/resources/icon/WaveQuenchPlayer.ico")
set(WAVEQUENCH_FORMAT_ICONS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/resources/icon/formats")
set(WAVEQUENCH_FORMAT_ICON_FILES
    "${WAVEQUENCH_FORMAT_ICONS_DIR}/wem.ico"
    "${WAVEQUENCH_FORMAT_ICONS_DIR}/wav.ico"
    "${WAVEQUENCH_FORMAT_ICONS_DIR}/flac.ico"
    "${WAVEQUENCH_FORMAT_ICONS_DIR}/ogg.ico"
    "${WAVEQUENCH_FORMAT_ICONS_DIR}/mp3.ico"
    "${WAVEQUENCH_FORMAT_ICONS_DIR}/opus.ico"
    "${WAVEQUENCH_FORMAT_ICONS_DIR}/m4a.ico"
    "${WAVEQUENCH_FORMAT_ICONS_DIR}/aac.ico"
    "${WAVEQUENCH_FORMAT_ICONS_DIR}/wma.ico"
    "${WAVEQUENCH_FORMAT_ICONS_DIR}/aiff.ico"
    "${WAVEQUENCH_FORMAT_ICONS_DIR}/aif.ico"
)
if(WIN32)
    set(WAVEQUENCH_FILE_DESCRIPTION "Wave Quench Player")
    set(WAVEQUENCH_FILE_NAME "wave-quench-player")
    set(player_rc "${WAVEQUENCH_GENERATED}/wavequench_player.rc")
    configure_file(resources/player_version_info.rc.in "${player_rc}" @ONLY)
    set_source_files_properties("${player_rc}" PROPERTIES
        OBJECT_DEPENDS "${WAVEQUENCH_GENERATED}/version.h;${WAVEQUENCH_PLAYER_ICON};${WAVEQUENCH_FORMAT_ICON_FILES}")
    target_sources(wavequench_player PRIVATE "${player_rc}")
    target_link_libraries(wavequench_player PRIVATE advapi32 shell32 user32 ole32 uuid)
endif()
qt_add_resources(wavequench_player "player_assets"
    PREFIX "/player"
    BASE resources/icon
    FILES "${WAVEQUENCH_PLAYER_ICON}" ${WAVEQUENCH_FORMAT_ICON_FILES})
wavequench_add_codec_dlls(wavequench_player)
target_include_directories(wavequench_gui PUBLIC apps/gui PRIVATE "${WAVEQUENCH_GENERATED}")
target_link_libraries(wavequench_gui PUBLIC
    wavequench_core wavequench_audio wavequench_project wavequench_i18n wavequench_icons wavequench_build_options
    Qt6::Widgets Qt6::Concurrent Qt6::Network)
target_compile_definitions(wavequench_gui PUBLIC
    QT_NO_CAST_FROM_ASCII QT_NO_URL_CAST_FROM_STRING)
wavequench_add_version_info(wavequench "Wave Quench")
wavequench_add_codec_dlls(wavequench)
wavequench_add_data(wavequench)
if(WIN32)
    # open_dialogs.cpp: the system open window (IFileOpenDialog).
    target_link_libraries(wavequench_gui PRIVATE ole32 shell32 uuid Qt6::GuiPrivate)
endif()
qt_add_resources(wavequench_gui "app_assets"
    PREFIX "/app"
    BASE resources
    FILES resources/icon/WaveQuench.ico resources/icon/WaveQuench-watermark.png)

# Qt's own texts in Russian (standard buttons, menus of text fields); ours
# are in src/i18n.
if(IS_ABSOLUTE "${QT6_INSTALL_TRANSLATIONS}")
    set(WAVEQUENCH_QT_TRANSLATIONS_DIR "${QT6_INSTALL_TRANSLATIONS}")
else()
    set(WAVEQUENCH_QT_TRANSLATIONS_DIR "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}")
endif()
set(WAVEQUENCH_QT_RUSSIAN "${WAVEQUENCH_QT_TRANSLATIONS_DIR}/qtbase_ru.qm")
set_source_files_properties("${WAVEQUENCH_QT_RUSSIAN}" PROPERTIES QT_RESOURCE_ALIAS qtbase_ru.qm)
qt_add_resources(wavequench_gui "qt_translations"
    PREFIX "/i18n"
    FILES "${WAVEQUENCH_QT_RUSSIAN}")

if(WAVEQUENCH_BUILD_TESTS)
    add_executable(wavequench_gui_tests tests/gui_property_tests.cpp)
    target_link_libraries(wavequench_gui_tests PRIVATE wavequench_gui)
    wavequench_add_codec_dlls(wavequench_gui_tests)
    add_test(NAME gui.properties COMMAND wavequench_gui_tests
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/wwise2019/game/TestBank.bnk")
    add_test(NAME gui.reflect COMMAND wavequench_gui_tests --reflect
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/wwise2019/reflect/ReflectTest.bnk")
    add_test(NAME gui.language COMMAND wavequench_gui_tests --language
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/wwise2019/game/TestBank.bnk")
    add_test(NAME gui.plugins COMMAND wavequench_gui_tests --plugins)
    add_test(NAME gui.name_bases COMMAND wavequench_gui_tests --name-bases)
    add_test(NAME gui.xorpads COMMAND wavequench_gui_tests --xorpads)
    add_test(NAME gui.layout COMMAND wavequench_gui_tests --layout)
    set_tests_properties(gui.properties gui.reflect gui.language gui.plugins gui.name_bases gui.xorpads gui.layout PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 30)
    if(WIN32)
        set_tests_properties(gui.properties gui.reflect gui.language gui.plugins gui.name_bases gui.xorpads gui.layout PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    endif()
endif()

install(TARGETS wavequench wavequench_player RUNTIME DESTINATION ".")
if(WIN32)
    # The SVG plugins would bring Qt6Svg.dll along; the icons are PNG.
    set(qt_deploy_options DEPLOY_TOOL_OPTIONS --no-opengl-sw --no-compiler-runtime --no-system-dxc-compiler
        --no-system-d3d-compiler --no-translations --exclude-plugins qsvg,qsvgicon,qopensslbackend)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # The GUI already embeds the Qt translation it loads.
    if(QT6_INSTALL_PLUGINS)
        if(IS_ABSOLUTE "${QT6_INSTALL_PLUGINS}")
            set(WAVEQUENCH_QT_PLUGINS_DIR "${QT6_INSTALL_PLUGINS}")
        else()
            set(WAVEQUENCH_QT_PLUGINS_DIR "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}")
        endif()
    else()
        set(WAVEQUENCH_QT_PLUGINS_DIR "${QT6_INSTALL_PREFIX}/plugins")
    endif()
    set(qt_deploy_options NO_TRANSLATIONS)
    if(EXISTS "${WAVEQUENCH_QT_PLUGINS_DIR}/platforms/libqwayland.so")
        list(APPEND qt_deploy_options INCLUDE_PLUGINS qwayland)
    endif()
endif()
qt_generate_deploy_app_script(
    TARGET wavequench
    OUTPUT_SCRIPT deploy_script
    ${qt_deploy_options})
install(SCRIPT ${deploy_script})

set(QT_PLATFORM_LIBRARIES "Qt libraries beside wave-quench.exe")
set(QT_PLATFORM_NOTICE "")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(QT_PLATFORM_LIBRARIES "Qt shared libraries under lib/")
    set(qt_linux_modules)
    if(EXISTS "${WAVEQUENCH_QT_PLUGINS_DIR}/platforms/libqwayland.so")
        list(APPEND qt_linux_modules qtwayland)
    endif()
    if(EXISTS "${WAVEQUENCH_QT_PLUGINS_DIR}/imageformats/libqsvg.so")
        list(APPEND qt_linux_modules qtsvg)
    endif()
    foreach(module IN LISTS qt_linux_modules)
        string(APPEND QT_PLATFORM_NOTICE
            "\nhttps://download.qt.io/official_releases/qt/${Qt6_VERSION_MAJOR}.${Qt6_VERSION_MINOR}/${Qt6_VERSION}/submodules/${module}-everywhere-src-${Qt6_VERSION}.tar.xz")
        install(FILES "${QT6_INSTALL_PREFIX}/sbom/${module}-${Qt6_VERSION}.spdx"
            DESTINATION "licenses" OPTIONAL)
    endforeach()
endif()
configure_file(resources/licenses/Qt.txt.in "${WAVEQUENCH_GENERATED}/Qt.txt" @ONLY)
install(FILES
    "${WAVEQUENCH_GENERATED}/Qt.txt"
    resources/licenses/GPL-3.0-only.txt
    resources/licenses/LGPL-3.0-only.txt
    resources/licenses/Qt-BSD-3-Clause.txt
    DESTINATION "licenses")
install(FILES
    "${QT6_INSTALL_PREFIX}/sbom/qtbase-${Qt6_VERSION}.spdx"
    "${QT6_INSTALL_PREFIX}/sbom/qttranslations-${Qt6_VERSION}.spdx"
    DESTINATION "licenses" OPTIONAL)
