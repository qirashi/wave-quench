# Sound: vgmstream decodes .wem, miniaudio plays it. Both come from submodules.
#
# vgmstream is built as a static library from its sources. Of the codec
# libraries it can use, Wwise needs only Vorbis and FFmpeg (Opus, XMA, AAC);
# they are the x64 DLLs kept in vgmstream's repository, and go next to the
# programs. PCM, ADPCM, PTADPCM and ATRAC9 are built into vgmstream.

if(NOT MSVC)
    message(FATAL_ERROR "The codec libraries of vgmstream are linked for MSVC only")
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
target_compile_options(libvgmstream PRIVATE /W0)

# Import libraries of the DLLs, made from the .def files next to them.
set(vgm_dlls "${VGM_SOURCE_DIR}/ext_libs/dll-x64")
file(GLOB WWTOOLS_CODEC_DLLS
    "${vgm_dlls}/libvorbis.dll"
    "${vgm_dlls}/avcodec-vgmstream-*.dll"
    "${vgm_dlls}/avformat-vgmstream-*.dll"
    "${vgm_dlls}/avutil-vgmstream-*.dll"
    "${vgm_dlls}/swresample-vgmstream-*.dll")
list(LENGTH WWTOOLS_CODEC_DLLS dll_count)
if(NOT dll_count EQUAL 5)
    message(FATAL_ERROR "Expected libvorbis and 4 FFmpeg DLLs in ${vgm_dlls}, found: ${WWTOOLS_CODEC_DLLS}")
endif()

set(import_libs "")
foreach(dll IN LISTS WWTOOLS_CODEC_DLLS)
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

add_library(wwtools_vgmstream INTERFACE)
target_include_directories(wwtools_vgmstream INTERFACE "${VGM_SOURCE_DIR}/src")
target_link_libraries(wwtools_vgmstream INTERFACE libvgmstream ${import_libs})

# miniaudio: only the playback devices, without its decoders and engine.
set(MINIAUDIO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/miniaudio")
if(NOT EXISTS "${MINIAUDIO_DIR}/miniaudio.c")
    message(FATAL_ERROR "external/miniaudio is empty: git submodule update --init")
endif()
add_library(wwtools_miniaudio STATIC "${MINIAUDIO_DIR}/miniaudio.c")
target_include_directories(wwtools_miniaudio PUBLIC "${MINIAUDIO_DIR}")
target_compile_definitions(wwtools_miniaudio PUBLIC
    MA_NO_DECODING MA_NO_ENCODING MA_NO_GENERATION MA_NO_RESOURCE_MANAGER MA_NO_NODE_GRAPH MA_NO_ENGINE)
target_compile_options(wwtools_miniaudio PRIVATE /W0)

# The DLLs next to a program after its build, and in the installed folder with
# their licenses.
function(wwtools_add_codec_dlls target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${WWTOOLS_CODEC_DLLS} "$<TARGET_FILE_DIR:${target}>"
        VERBATIM)
endfunction()

install(FILES ${WWTOOLS_CODEC_DLLS} DESTINATION ".")
install(FILES "${VGM_SOURCE_DIR}/COPYING" DESTINATION "licenses" RENAME "vgmstream.txt")
install(FILES "${MINIAUDIO_DIR}/LICENSE" DESTINATION "licenses" RENAME "miniaudio.txt")
file(GLOB codec_licenses
    "${VGM_SOURCE_DIR}/ext_libs/licenses/ffmpeg-*"
    "${VGM_SOURCE_DIR}/ext_libs/licenses/libogg-*"
    "${VGM_SOURCE_DIR}/ext_libs/licenses/libvorbis-*"
    "${VGM_SOURCE_DIR}/ext_libs/licenses/opus-*")
install(FILES ${codec_licenses} DESTINATION "licenses")
