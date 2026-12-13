if(NOT EXISTS "${CLI}" OR NOT EXISTS "${FIXTURE}")
    message(FATAL_ERROR "Reflect regression requires the CLI and the Wwise 2019 fixture")
endif()

# The CLI requires a new output directory. This path belongs to this test.
file(REMOVE_RECURSE "${WORK}")
execute_process(
    COMMAND "${CLI}" project "${FIXTURE}" -o "${WORK}" --wwise 2019.2 --no-audio
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Reflect project export failed (${status}): ${output}\n${error}")
endif()

set(effect "${WORK}/Effects/Default Work Unit.wwu")
if(NOT EXISTS "${effect}")
    message(FATAL_ERROR "Reflect effect was missing from the generated work unit: ${output}")
endif()
file(READ "${effect}" xml)
string(REGEX MATCHALL "<CurveInfo Name=" curves "${xml}")
list(LENGTH curves curve_count)
if(NOT curve_count EQUAL 8)
    message(FATAL_ERROR "Expected all 8 Reflect curves, got ${curve_count}")
endif()
foreach(value IN ITEMS
        "<Property Name=\"SpeedOfSound\" Type=\"Real32\" Value=\"400\"/>"
        "<Property Name=\"MaxReflections\" Type=\"Real32\" Value=\"6\"/>"
        "<Property Name=\"Wet\" Type=\"Real32\" Value=\"-3\"/>"
        "<Property Name=\"ParamFilterCutoff\" Type=\"Real32\" Value=\"0.25\"/>"
        "<Property Name=\"OutputChannelConfig\" Type=\"int32\" Value=\"12546\"/>"
        "<XPos>25</XPos>"
        "<YPos>-3</YPos>"
        "<SegmentShape>Log3</SegmentShape>")
    string(FIND "${xml}" "${value}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "Reflect property or curve sample absent: ${value}")
    endif()
endforeach()
