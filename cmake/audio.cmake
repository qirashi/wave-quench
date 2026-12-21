# Sound: vgmstream decodes .wem, miniaudio plays it, aoTuV encodes .wem
# Vorbis, libopus .wem Opus. All come from submodules.
#
# vgmstream is built as a static library from its sources. Of the codec
# libraries it can use, .wem needs only Vorbis and FFmpeg (Opus, XMA, AAC).
# Windows uses the FFmpeg DLLs from vgmstream; Linux uses system FFmpeg.
# Vorbis is aoTuV (libvorbis with the tuning .wem is encoded with: its
# codebooks are those of .wem), built here statically for both decoding and
# encoding. PCM, ADPCM, PTADPCM and ATRAC9 are built into vgmstream.

if(WIN32 AND NOT MSVC)
    message(FATAL_ERROR "The Windows audio dependencies require MSVC")
endif()

if(MSVC)
    set(audio_dependency_warnings /W0)
else()
    set(audio_dependency_warnings -w)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(WQ_FFMPEG REQUIRED IMPORTED_TARGET
        "libavformat>=59" "libavcodec>=59.24.100" "libswresample>=4" "libavutil>=57")
    find_package(Threads REQUIRED)
endif()

set(VGM_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/vgmstream")
set(VGM_BINARY_DIR "${CMAKE_BINARY_DIR}/vgmstream")
if(NOT EXISTS "${VGM_SOURCE_DIR}/src/libvgmstream.h")
    message(FATAL_ERROR "external/vgmstream is empty: git submodule update --init")
endif()

# The switches read by vgmstream's setup_target().
set(USE_VORBIS ON)
set(USE_FFMPEG ON)
set(USE_ATRAC9 ON)
set(USE_MPEG OFF)
set(USE_G7221 OFF)
set(USE_G719 OFF)
set(USE_CELT OFF)
set(USE_SPEEX OFF)
set(BUILD_SHARED_LIBS OFF)
include("${VGM_SOURCE_DIR}/cmake/vgmstream.cmake")
add_subdirectory("${VGM_SOURCE_DIR}/src" "${VGM_BINARY_DIR}" EXCLUDE_FROM_ALL)
# Not our code: its warnings would bury ours.
target_compile_options(libvgmstream PRIVATE ${audio_dependency_warnings})

# libogg and aoTuV: their own CMake files are older than CMake allows, and
# only the libraries are needed.
set(OGG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/ogg")
set(VORBIS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/vorbis_aotuv")
if(NOT EXISTS "${OGG_DIR}/src/framing.c" OR NOT EXISTS "${VORBIS_DIR}/lib/vorbisenc.c")
    message(FATAL_ERROR "external/ogg or external/vorbis_aotuv is empty: git submodule update --init")
endif()
set(INCLUDE_INTTYPES_H 1)
set(INCLUDE_STDINT_H 1)
set(INCLUDE_SYS_TYPES_H 1)
set(SIZE16 int16_t)
set(USIZE16 uint16_t)
set(SIZE32 int32_t)
set(USIZE32 uint32_t)
set(SIZE64 int64_t)
set(USIZE64 uint64_t)
configure_file("${OGG_DIR}/include/ogg/config_types.h.in" "${CMAKE_BINARY_DIR}/ogg/include/ogg/config_types.h" @ONLY)
add_library(wavequench_ogg STATIC "${OGG_DIR}/src/bitwise.c" "${OGG_DIR}/src/framing.c")
target_include_directories(wavequench_ogg PUBLIC "${OGG_DIR}/include" "${CMAKE_BINARY_DIR}/ogg/include")
target_compile_options(wavequench_ogg PRIVATE ${audio_dependency_warnings})

set(vorbis_sources analysis bitrate block codebook envelope floor0 floor1 info lookup lpc lsp mapping0 mdct psy
    registry res0 sharedbook smallft synthesis vorbisenc vorbisfile window)
list(TRANSFORM vorbis_sources PREPEND "${VORBIS_DIR}/lib/")
list(TRANSFORM vorbis_sources APPEND ".c")
add_library(wavequench_vorbis STATIC ${vorbis_sources})
target_include_directories(wavequench_vorbis PUBLIC "${VORBIS_DIR}/include" PRIVATE "${VORBIS_DIR}/lib")
target_compile_definitions(wavequench_vorbis PRIVATE _CRT_SECURE_NO_WARNINGS)
target_compile_options(wavequench_vorbis PRIVATE ${audio_dependency_warnings})
target_link_libraries(wavequench_vorbis PUBLIC wavequench_ogg)

# libopus 1.4: encoding Opus .wem. Its own CMake file installs the library and
# its headers, so it is built here from the source lists of its .mk files:
# float, plain C (no SIMD to detect at run time).
set(OPUS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/opus")
if(NOT EXISTS "${OPUS_DIR}/src/opus_encoder.c")
    message(FATAL_ERROR "external/opus is empty: git submodule update --init")
endif()
# The .c files of "GROUP = \", its lines continued with "\" joined first.
function(wavequench_opus_sources out mk_file group)
    file(READ "${OPUS_DIR}/${mk_file}" text)
    string(REGEX REPLACE "\\\\\r?\n" " " text "${text}")
    string(REGEX MATCH "(^|\n)${group} =[^\r\n]*" block "${text}")
    string(REGEX MATCHALL "[A-Za-z0-9_/]+\\.c" files "${block}")
    list(TRANSFORM files PREPEND "${OPUS_DIR}/")
    if(NOT files)
        message(FATAL_ERROR "${mk_file} has no ${group}")
    endif()
    set(${out} ${files} PARENT_SCOPE)
endfunction()
wavequench_opus_sources(opus_celt celt_sources.mk CELT_SOURCES)
wavequench_opus_sources(opus_silk silk_sources.mk SILK_SOURCES)
wavequench_opus_sources(opus_silk_float silk_sources.mk SILK_SOURCES_FLOAT)
wavequench_opus_sources(opus_main opus_sources.mk OPUS_SOURCES)
wavequench_opus_sources(opus_main_float opus_sources.mk OPUS_SOURCES_FLOAT)
add_library(wavequench_opus STATIC ${opus_celt} ${opus_silk} ${opus_silk_float} ${opus_main} ${opus_main_float})
target_include_directories(wavequench_opus
    PUBLIC "${OPUS_DIR}/include"
    PRIVATE "${OPUS_DIR}" "${OPUS_DIR}/celt" "${OPUS_DIR}/silk" "${OPUS_DIR}/silk/float")
target_compile_definitions(wavequench_opus PRIVATE OPUS_BUILD USE_ALLOCA _CRT_SECURE_NO_WARNINGS)
target_compile_options(wavequench_opus PRIVATE ${audio_dependency_warnings})

if(WIN32)
    # Import libraries of the FFmpeg DLLs, made from the .def files next to them.
    set(vgm_dlls "${VGM_SOURCE_DIR}/ext_libs/dll-x64")
    file(GLOB WAVEQUENCH_CODEC_DLLS
        "${vgm_dlls}/avcodec-vgmstream-*.dll"
        "${vgm_dlls}/avformat-vgmstream-*.dll"
        "${vgm_dlls}/avutil-vgmstream-*.dll"
        "${vgm_dlls}/swresample-vgmstream-*.dll")
    list(LENGTH WAVEQUENCH_CODEC_DLLS dll_count)
    if(NOT dll_count EQUAL 4)
        message(FATAL_ERROR "Expected 4 FFmpeg DLLs in ${vgm_dlls}, found: ${WAVEQUENCH_CODEC_DLLS}")
    endif()

    set(import_libs "")
    foreach(dll IN LISTS WAVEQUENCH_CODEC_DLLS)
        get_filename_component(name "${dll}" NAME_WE)
        set(def "${VGM_SOURCE_DIR}/ext_libs/${name}.def")
        set(lib "${VGM_BINARY_DIR}/${name}.lib")
        add_custom_command(OUTPUT "${lib}"
            COMMAND "${CMAKE_AR}" /nologo "/def:${def}" /machine:x64 "/out:${lib}"
            DEPENDS "${def}"
            VERBATIM)
        list(APPEND import_libs "${lib}")
    endforeach()
    add_custom_target(vgmstream_import_libs DEPENDS ${import_libs})
    add_dependencies(libvgmstream vgmstream_import_libs)
endif()

add_library(wavequench_vgmstream INTERFACE)
target_include_directories(wavequench_vgmstream INTERFACE "${VGM_SOURCE_DIR}/src")
target_link_libraries(wavequench_vgmstream INTERFACE libvgmstream wavequench_vorbis)
if(WIN32)
    target_link_libraries(wavequench_vgmstream INTERFACE ${import_libs})
else()
    target_link_libraries(libvgmstream PRIVATE PkgConfig::WQ_FFMPEG wavequench_vorbis m)
    target_link_libraries(wavequench_vorbis PRIVATE m)
    target_link_libraries(wavequench_opus PRIVATE m)
    # FFmpeg uses the system codecs. Keep the bundled codec symbols local.
    set_target_properties(wavequench_ogg wavequench_vorbis wavequench_opus PROPERTIES C_VISIBILITY_PRESET hidden)
    target_compile_definitions(wavequench_opus PRIVATE HAVE_ALLOCA_H OPUS_EXPORT=)
endif()

# The codebooks .wem Vorbis refers to by number, as vgmstream keeps them.
add_library(wavequench_wem_codebooks STATIC "${CMAKE_CURRENT_SOURCE_DIR}/src/audio/wem_codebooks.c")
target_include_directories(wavequench_wem_codebooks PRIVATE "${VGM_SOURCE_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(wavequench_wem_codebooks PRIVATE ${audio_dependency_warnings})

# miniaudio: only the playback devices, without its decoders and engine.
set(MINIAUDIO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/miniaudio")
if(NOT EXISTS "${MINIAUDIO_DIR}/miniaudio.c")
    message(FATAL_ERROR "external/miniaudio is empty: git submodule update --init")
endif()
add_library(wavequench_miniaudio STATIC "${MINIAUDIO_DIR}/miniaudio.c")
target_include_directories(wavequench_miniaudio PUBLIC "${MINIAUDIO_DIR}")
target_compile_definitions(wavequench_miniaudio PUBLIC
    MA_NO_DECODING MA_NO_ENCODING MA_NO_GENERATION MA_NO_RESOURCE_MANAGER MA_NO_NODE_GRAPH MA_NO_ENGINE)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Report unavailable audio instead of advancing playback on a silent virtual device.
    target_compile_definitions(wavequench_miniaudio PUBLIC MA_NO_NULL)
endif()
target_compile_options(wavequench_miniaudio PRIVATE ${audio_dependency_warnings})
if(NOT WIN32)
    target_link_libraries(wavequench_miniaudio PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
endif()

if(WIN32)
    # LAME 3.100: MP3 encoding in memory. Its own DLL, as the LGPL asks. The
    # release's configMS.h is its config.h for MSVC (SSE on x64).
    set(LAME_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/lame")
    file(GLOB lame_sources "${LAME_DIR}/libmp3lame/*.c" "${LAME_DIR}/libmp3lame/vector/*.c")
    configure_file("${LAME_DIR}/configMS.h" "${CMAKE_BINARY_DIR}/lame/config.h" COPYONLY)
    add_library(wavequench_lame SHARED ${lame_sources})
    set_target_properties(wavequench_lame PROPERTIES OUTPUT_NAME "libmp3lame" WINDOWS_EXPORT_ALL_SYMBOLS ON)
    target_include_directories(wavequench_lame
        PUBLIC "${LAME_DIR}/include"
        PRIVATE "${LAME_DIR}/libmp3lame" "${CMAKE_BINARY_DIR}/lame")
    target_compile_definitions(wavequench_lame PRIVATE HAVE_CONFIG_H _CRT_SECURE_NO_WARNINGS)
    target_compile_options(wavequench_lame PRIVATE ${audio_dependency_warnings})
    install(FILES "$<TARGET_FILE:wavequench_lame>" DESTINATION ".")  # the DLL, not its import library
    install(FILES "${LAME_DIR}/COPYING" DESTINATION "licenses" RENAME "lame.txt")
else()
    find_path(WQ_LAME_INCLUDE_DIR NAMES lame.h PATH_SUFFIXES lame REQUIRED)
    find_library(WQ_LAME_LIBRARY NAMES mp3lame REQUIRED)
    add_library(wavequench_lame UNKNOWN IMPORTED)
    set_target_properties(wavequench_lame PROPERTIES
        IMPORTED_LOCATION "${WQ_LAME_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${WQ_LAME_INCLUDE_DIR}")
endif()

# The DLLs next to a program after its build, and in the installed folder with
# their licenses.
function(wavequench_add_codec_dlls target)
    if(WIN32)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${WAVEQUENCH_CODEC_DLLS} "$<TARGET_FILE_DIR:${target}>"
            VERBATIM)
    endif()
endfunction()

if(WIN32)
    install(FILES ${WAVEQUENCH_CODEC_DLLS} DESTINATION ".")
    file(GLOB codec_licenses
        "${VGM_SOURCE_DIR}/ext_libs/licenses/ffmpeg-*"
        "${VGM_SOURCE_DIR}/ext_libs/licenses/opus-*")
    install(FILES ${codec_licenses} DESTINATION "licenses")
endif()
install(FILES "${VGM_SOURCE_DIR}/COPYING" DESTINATION "licenses" RENAME "vgmstream.txt")
install(FILES "${MINIAUDIO_DIR}/LICENSE" DESTINATION "licenses" RENAME "miniaudio.txt")
install(FILES "${OGG_DIR}/COPYING" DESTINATION "licenses" RENAME "libogg.txt")
install(FILES "${VORBIS_DIR}/COPYING" DESTINATION "licenses" RENAME "aotuv.txt")
install(FILES "${OPUS_DIR}/COPYING" DESTINATION "licenses" RENAME "libopus.txt")
