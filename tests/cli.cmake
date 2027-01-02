file(MAKE_DIRECTORY "${WORK}")
function(run expected)
    execute_process(COMMAND "${CLI}" ${ARGN} WORKING_DIRECTORY "${WORK}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT "${result}" STREQUAL "${expected}")
        message(FATAL_ERROR "${ARGN}: expected ${expected}, got ${result}\n${output}\n${error}")
    endif()
    set(output "${output}" PARENT_SCOPE)
    set(error "${error}" PARENT_SCOPE)
endfunction()

run(0 fnv test)
if(NOT output MATCHES "3157003241|0xBC2C0BE9|0xbc2c0be9")
    message(FATAL_ERROR "Unexpected FNV result: ${output}")
endif()
run(1 info "${WORK}/missing.bnk")
run(1 dump "${WORK}/missing.bnk" -o "${WORK}/missing.xml")
run(1 apply "${WORK}/missing.wqmod" -o "${WORK}/mod")
run(1 wav "${WORK}/missing.bnk" --id 123 -o "${WORK}/missing.wav")

set(bank "${FIXTURE}/TestBank.bnk")
run(0 property "${bank}" --id 10002 --list)
if(NOT output MATCHES "Loop=1 [(]default[)]")
    message(FATAL_ERROR "The unedited fixture has no default Loop property: ${output}")
endif()

run(0 property "${bank}" --id 10002 --set Loop=3 -o "${WORK}/edited")
run(0 property "${WORK}/edited/TestBank.bnk" --id 10002 --list)
if(NOT output MATCHES "Loop=3([.]0)?[\r\n]")
    message(FATAL_ERROR "The inserted Loop property did not survive reopening: ${output}")
endif()

function(check_bundle version input id name default)
    set(work "${WORK}/v${version}")
    cmake_path(GET input FILENAME filename)
    run(0 info "${input}")
    if(NOT output MATCHES "bank v${version},")
        message(FATAL_ERROR "Expected bank v${version}: ${output}")
    endif()

    run(0 property "${input}" --id "${id}" --add "${name}=3" -o "${work}/added"
        --save-project "${work}/added.wqmod")
    set(added "${work}/added/${filename}")
    run(0 property "${added}" --id "${id}" --get "${name}" --verbose)
    if(NOT output MATCHES "${name}=3([.]0)? \\[[^;]+; stored")
        message(FATAL_ERROR "Add should store the requested ${name} value: ${output}")
    endif()
    run(1 property "${added}" --id "${id}" --add "${name}=4" --dry-run)
    if(NOT error MATCHES "property already stored")
        message(FATAL_ERROR "Duplicate add failed for the wrong reason: ${error}")
    endif()

    run(0 property "${added}" --id "${id}" --reset "${name}" -o "${work}/reset")
    run(0 property "${work}/reset/${filename}" --id "${id}" --get "${name}" --verbose)
    if(NOT output MATCHES "${name}=${default}([.]0)? \\[[^;]+; stored")
        message(FATAL_ERROR "Reset should store the default ${name} value: ${output}")
    endif()

    run(0 property "${added}" --id "${id}" --remove "${name}" -o "${work}/removed"
        --save-project "${work}/removed.wqmod")
    file(ARCHIVE_EXTRACT INPUT "${work}/removed.wqmod" DESTINATION "${work}/manifest")
    file(READ "${work}/manifest/project.json" project)
    string(JSON format GET "${project}" format)
    string(JSON kind GET "${project}" changes 0 kind)
    if(NOT format EQUAL 4 OR NOT kind STREQUAL "prop_removed")
        message(FATAL_ERROR "Unexpected project format or change: format=${format}, kind=${kind}")
    endif()
    run(0 apply "${work}/removed.wqmod" -o "${work}/reapplied")
    foreach(output_folder removed reapplied)
        run(0 property "${work}/${output_folder}/${filename}" --id "${id}" --get "${name}")
        if(NOT output MATCHES "${name}=${default} [(]default[)]")
            message(FATAL_ERROR "${output_folder} should leave ${name} absent: ${output}")
        endif()
    endforeach()
    run(1 property "${work}/removed/${filename}" --id "${id}" --remove "${name}" --dry-run)
    if(NOT error MATCHES "property is not stored")
        message(FATAL_ERROR "Removing an absent property failed for the wrong reason: ${error}")
    endif()
endfunction()

check_bundle(135 "${bank}" 10002 Loop 1)
check_bundle(150 "${BANK_V150}" 2845122869 Volume 0)

foreach(year IN ITEMS 2019 2023)
    foreach(wwise IN ITEMS 2019.2 2021.1 2023.1 2024.1 2025.1)
        set(project "${WORK}/midi-${year}-${wwise}")
        file(REMOVE_RECURSE "${project}")
        run(0 project "${CMAKE_CURRENT_LIST_DIR}/fixtures/wwise${year}/MidiRtpc.bnk"
            -o "${project}" --wwise "${wwise}" --no-audio)
        if(wwise STREQUAL "2025.1")
            file(READ "${project}/Containers/MidiRtpc.wwu" xml)
        else()
            file(READ "${project}/Actor-Mixer Hierarchy/MidiRtpc.wwu" xml)
        endif()
        string(REGEX MATCHALL "Name=\"ControlInput\"" controls "${xml}")
        list(LENGTH controls count)
        if(NOT count EQUAL 133)
            message(FATAL_ERROR "Wwise ${year} to ${wwise}: expected 133 MIDI RTPC inputs, got ${count}")
        endif()
        foreach(id RANGE 1 133)
            math(EXPR prefix "0xB618CBBC + ${id}" OUTPUT_FORMAT HEXADECIMAL)
            string(SUBSTRING "${prefix}" 2 -1 prefix)
            string(TOUPPER "${prefix}" prefix)
            if(NOT xml MATCHES "Name=\"ControlInput\">[ \t\r\n]*<ObjectRef [^>]*ID=\"[{]${prefix}-04FA-4149-A36B-37B8A1F2B642[}]\"/>")
                message(FATAL_ERROR "Wwise ${year} to ${wwise}: missing built-in reference for MIDI input ${id}")
            endif()
        endforeach()
    endforeach()
endforeach()

set(legacy "${WORK}/v135")
file(ARCHIVE_EXTRACT INPUT "${legacy}/added.wqmod" DESTINATION "${legacy}")
file(READ "${legacy}/project.json" project)
function(write_project version json)
    string(JSON json SET "${json}" format "${version}")
    file(WRITE "${legacy}/project.json" "${json}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "format-${version}.wqmod" --format=zip project.json
        WORKING_DIRECTORY "${legacy}" COMMAND_ERROR_IS_FATAL ANY)
endfunction()

foreach(version 1 2 3)
    write_project("${version}" "${project}")
    run(0 apply "${legacy}/format-${version}.wqmod" -o "${legacy}/format-${version}")
    run(0 property "${legacy}/format-${version}/TestBank.bnk" --id 10002 --get Loop --verbose)
    if(NOT output MATCHES "Loop=3([.]0)? \\[integer; stored")
        message(FATAL_ERROR "Format ${version} project should apply its property edit: ${output}")
    endif()
endforeach()

string(JSON future SET "${project}" changes 0 kind "\"future_edit\"")
write_project(5 "${future}")
run(1 apply "${legacy}/format-5.wqmod" -o "${legacy}/format-5")
if(NOT error MATCHES "project format 5 [(]this version reads up to 4[)]")
    message(FATAL_ERROR "An unsupported project version should be reported before reading its edits: ${error}")
endif()

run(0 rtpc "${bank}" --id 10002 --list)
if(NOT output MATCHES "Pitch source=[0-9]+ Additive")
    message(FATAL_ERROR "Missing fixture RTPC: ${output}")
endif()

run(1 property "${bank}" --id 10002 --set Volume=abc -o "${WORK}/invalid")
run(1 property "${bank}" --id 10002 --set UnknownProperty=1 -o "${WORK}/invalid")
run(1 property "${bank}" --id 4294967294 --list)
if(EXISTS "${WORK}/invalid/TestBank.bnk")
    message(FATAL_ERROR "A failed edit produced an output bank")
endif()

# Tier 3 CLI checks: Shown::InBank bundle properties, --reset on absent prop,
# range-less 64-bit integer rejection, rtpc --set usage error, check-streamed,
# merge-report-names, and fnv --id recovery.
set(inbank "${WORK}/inbank")
run(0 property "${bank}" --id 10002 --add InitialDelay=2.5 -o "${inbank}/added")
run(0 property "${inbank}/added/TestBank.bnk" --id 10002 --get InitialDelay --verbose)
if(NOT output MATCHES "InitialDelay=2[.]5 \\[[^;]+; stored")
    message(FATAL_ERROR "Expected InitialDelay=2.5 stored: ${output}")
endif()
run(0 property "${inbank}/added/TestBank.bnk" --id 10002 --set InitialDelay=1.25 -o "${inbank}/edited")
run(0 property "${inbank}/edited/TestBank.bnk" --id 10002 --get InitialDelay --verbose)
if(NOT output MATCHES "InitialDelay=1[.]25 \\[[^;]+; stored")
    message(FATAL_ERROR "Expected InitialDelay=1.25 stored: ${output}")
endif()
run(0 property "${inbank}/edited/TestBank.bnk" --id 10002 --reset InitialDelay -o "${inbank}/reset")
run(0 property "${inbank}/reset/TestBank.bnk" --id 10002 --get InitialDelay --verbose)
if(NOT output MATCHES "InitialDelay=0([.]0)? \\[[^;]+; stored")
    message(FATAL_ERROR "Expected InitialDelay=0 stored after reset: ${output}")
endif()
run(0 property "${inbank}/reset/TestBank.bnk" --id 10002 --remove InitialDelay -o "${inbank}/removed")
run(1 property "${inbank}/removed/TestBank.bnk" --id 10002 --reset InitialDelay --dry-run)
if(NOT error MATCHES "property is not stored")
    message(FATAL_ERROR "Resetting an absent property failed for the wrong reason: ${error}")
endif()

run(1 property "${bank}" --id 10002 --set Loop=5000000000 --dry-run)
if(NOT error MATCHES "value outside range")
    message(FATAL_ERROR "64-bit value on range-less integer prop failed for the wrong reason: ${error}")
endif()

run(2 rtpc "${bank}" --id 10002 --set Volume=1)
if(error MATCHES "structural sync editing is not supported yet")
    message(FATAL_ERROR "rtpc --set should be rejected as invalid usage, not stub error: ${error}")
endif()

run(0 check-streamed "${FIXTURE}")
file(REMOVE "${WORK}/merged.wqn")
run(0 merge-report-names "${FIXTURE}/SoundbanksInfo.json" -o "${WORK}/merged.wqn")
file(READ "${WORK}/merged.wqn" merged_names)
if(NOT merged_names MATCHES "TestPlay")
    message(FATAL_ERROR "Merged report names missing TestPlay: ${merged_names}")
endif()

# Compact reports, deterministic v2 output and no partial file after an interrupted report.
file(REMOVE "${WORK}/media.wqn")
file(WRITE "${WORK}/media.xml" [=[<Media><File Id="42"><ShortName>dir\Shot 1.wav</ShortName></File>]=])
run(1 merge-report-names --media media.xml -o media.wqn)
file(APPEND "${WORK}/media.xml" "</Media>")
file(WRITE "${WORK}/media.json" [=[{"Media":[{"Id":10,"ShortName":"Voice.wav"}]}]=])
run(0 merge-report-names --media media.xml media.json -o media.wqn)
run(1 merge-report-names --media media.xml -o media.wqn)
file(READ "${WORK}/media.wqn" media_names)
if(NOT media_names STREQUAL "@version 2\n[Media]\n10 Voice.wav\n42 dir/Shot 1.wav\n")
    message(FATAL_ERROR "Unexpected merged media names")
endif()
file(REMOVE "${WORK}/bad_media.wqn")
file(WRITE "${WORK}/bad_media.json" [=[{"Media":[{"Id":10,"ShortName":"Voice.wav"})]=])
run(1 merge-report-names --media bad_media.json -o bad_media.wqn)
if(EXISTS "${WORK}/bad_media.wqn")
    message(FATAL_ERROR "Interrupted JSON report wrote an output file")
endif()

run(0 fnv --id 3157003241 --min-length 4 --max-length 4 --alphabet est)
if(NOT output MATCHES "(^|[\r\n ])test([\r\n ]|$)")
    message(FATAL_ERROR "Expected fnv recovery to find 'test': ${output}")
endif()

# Bank header xorpad export checks.
set(xorpad_dir "${WORK}/xorpad")
file(REMOVE_RECURSE "${xorpad_dir}")
set(xorpad_key_dir "${xorpad_dir}/keys")
set(xorpad_key "${xorpad_key_dir}/xorpad.bin")
file(MAKE_DIRECTORY "${xorpad_key_dir}")
# Write a 24-byte binary xorpad key (8 zero bytes + 16 non-zero bytes) outside output parents so find_xorpad won't grab it.
if(WIN32)
    execute_process(COMMAND powershell -NoProfile -Command
        "[IO.File]::WriteAllBytes('${xorpad_key}', [byte[]](0,0,0,0,0,0,0,0,165,178,195,212,229,246,7,24,41,58,75,92,109,126,143,144))"
        COMMAND_ERROR_IS_FATAL ANY)
else()
    execute_process(COMMAND python3 -c
        "open('${xorpad_key}','wb').write(bytes([0,0,0,0,0,0,0,0,165,178,195,212,229,246,7,24,41,58,75,92,109,126,143,144]))"
        COMMAND_ERROR_IS_FATAL ANY)
endif()

run(1 property "${bank}" --id 10002 --set Loop=2 --bank-header encrypt -o "${xorpad_dir}/no-key")
if(NOT error MATCHES "no xorpad key")
    message(FATAL_ERROR "Expected missing xorpad key error: ${error}")
endif()

run(0 property "${bank}" --id 10002 --set Loop=2 --xorpad "${xorpad_key}"
    --bank-header encrypt -o "${xorpad_dir}/enc" --save-project "${xorpad_dir}/enc.wqmod")
run(1 info "${xorpad_dir}/enc/TestBank.bnk")
run(0 info "${xorpad_dir}/enc/TestBank.bnk" --xorpad "${xorpad_key}")

file(ARCHIVE_EXTRACT INPUT "${xorpad_dir}/enc.wqmod" DESTINATION "${xorpad_dir}/manifest")
file(READ "${xorpad_dir}/manifest/project.json" xor_project)
string(JSON xor_header GET "${xor_project}" bank_header)
string(JSON xor_key_len LENGTH "${xor_project}" xorpad)
if(NOT xor_header STREQUAL "encrypt" OR NOT xor_key_len EQUAL 24)
    message(FATAL_ERROR "Unexpected xorpad project.json: bank_header=${xor_header}, key_len=${xor_key_len}")
endif()

run(0 apply "${xorpad_dir}/enc.wqmod" --bank-header plain -o "${xorpad_dir}/plain")
run(0 info "${xorpad_dir}/plain/TestBank.bnk")

# Standalone `xorpad` command checks.
set(xorpad_cli_dir "${WORK}/xorpad-cli")
file(REMOVE_RECURSE "${xorpad_cli_dir}")
file(MAKE_DIRECTORY "${xorpad_cli_dir}/in/sub")
file(COPY_FILE "${bank}" "${xorpad_cli_dir}/in/top.bnk")
file(COPY_FILE "${bank}" "${xorpad_cli_dir}/in/sub/nested.bnk")

run(2 xorpad "${xorpad_cli_dir}/in/top.bnk")
run(2 xorpad "${xorpad_cli_dir}/in/top.bnk" --xorpad "${xorpad_key}" --encrypt --decrypt)

run(0 xorpad "${xorpad_cli_dir}/in/top.bnk" --xorpad "${xorpad_key}" --encrypt -o "${xorpad_cli_dir}/single")
run(1 info "${xorpad_cli_dir}/single/top.bnk")
run(0 info "${xorpad_cli_dir}/single/top.bnk" --xorpad "${xorpad_key}")

run(0 xorpad "${xorpad_cli_dir}/single/top.bnk" --xorpad "${xorpad_key}" --encrypt)
if(NOT output MATCHES "0 encrypted, 1 skipped, 0 failed")
    message(FATAL_ERROR "Expected idempotent xorpad re-encrypt output: ${output}")
endif()

set(wrong_xorpad_key "${xorpad_cli_dir}/wrong-xorpad.bin")
if(WIN32)
    execute_process(COMMAND powershell -NoProfile -Command
        "[IO.File]::WriteAllBytes('${wrong_xorpad_key}', [byte[]](0,0,0,0,0,0,0,0,172,188,17,146,56,112,16,163,152,98,207,201,153,71,224,9))"
        COMMAND_ERROR_IS_FATAL ANY)
else()
    execute_process(COMMAND python3 -c
        "open('${wrong_xorpad_key}','wb').write(bytes([0,0,0,0,0,0,0,0,172,188,17,146,56,112,16,163,152,98,207,201,153,71,224,9]))"
        COMMAND_ERROR_IS_FATAL ANY)
endif()
run(1 xorpad "${xorpad_cli_dir}/single/top.bnk" --xorpad "${wrong_xorpad_key}" --decrypt)

run(0 xorpad "${xorpad_cli_dir}/single/top.bnk" --xorpad "${xorpad_key}" --decrypt --backup)
if(NOT EXISTS "${xorpad_cli_dir}/single/top.bnk.bak")
    message(FATAL_ERROR "Expected backup file after in-place xorpad --decrypt --backup")
endif()
run(0 info "${xorpad_cli_dir}/single/top.bnk")

run(0 xorpad "${xorpad_cli_dir}/in" --xorpad "${xorpad_key}" --top-only -o "${xorpad_cli_dir}/flat")
if(NOT EXISTS "${xorpad_cli_dir}/flat/top.bnk" OR EXISTS "${xorpad_cli_dir}/flat/sub/nested.bnk")
    message(FATAL_ERROR "Expected --top-only to process only top-level banks")
endif()
run(0 xorpad "${xorpad_cli_dir}/in" --xorpad "${xorpad_key}" -o "${xorpad_cli_dir}/rec")
if(NOT EXISTS "${xorpad_cli_dir}/rec/top.bnk" OR NOT EXISTS "${xorpad_cli_dir}/rec/sub/nested.bnk")
    message(FATAL_ERROR "Expected recursive folder mode to preserve subfolder layout")
endif()
run(1 info "${xorpad_cli_dir}/rec/sub/nested.bnk")
run(0 info "${xorpad_cli_dir}/rec/sub/nested.bnk" --xorpad "${xorpad_key}")

# Regression #9: CLI stops on validation errors and skipped apply records.
set(cli_err_dir "${WORK}/cli-errors")
file(REMOVE_RECURSE "${cli_err_dir}")
file(MAKE_DIRECTORY "${cli_err_dir}")
file(WRITE "${cli_err_dir}/bad.wem" "not a wem file")
run(1 replace "${bank}" --id 10002 --wem "${cli_err_dir}/bad.wem" -o "${cli_err_dir}/mod")
if(EXISTS "${cli_err_dir}/mod/TestBank.bnk")
    message(FATAL_ERROR "replace wrote a broken bank after validation error")
endif()

# Project with two edits: one missing object (skipped) and one valid edit.
file(COPY_FILE "${bank}" "${cli_err_dir}/TestBank.bnk")
run(0 property "${cli_err_dir}/TestBank.bnk" --id 10002 --set Loop=3 -o "${cli_err_dir}/p_out"
    --save-project "${cli_err_dir}/partial.wqmod")
file(ARCHIVE_EXTRACT INPUT "${cli_err_dir}/partial.wqmod" DESTINATION "${cli_err_dir}/partial_json")
file(READ "${cli_err_dir}/partial_json/project.json" p_json)
string(JSON c0 GET "${p_json}" changes 0)
string(JSON c_miss SET "${c0}" container 99999999)
string(JSON p_all_skip SET "${p_json}" changes "[${c_miss}]")
file(WRITE "${cli_err_dir}/partial_json/project.json" "${p_all_skip}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${cli_err_dir}/all_skip.wqmod" --format=zip project.json
    WORKING_DIRECTORY "${cli_err_dir}/partial_json" COMMAND_ERROR_IS_FATAL ANY)
run(1 apply "${cli_err_dir}/all_skip.wqmod" -o "${cli_err_dir}/skip_out")
if(EXISTS "${cli_err_dir}/skip_out/TestBank.bnk")
    message(FATAL_ERROR "all-skipped apply should not write output")
endif()

string(JSON p_partial SET "${p_json}" changes "[${c0},${c_miss}]")
file(WRITE "${cli_err_dir}/partial_json/project.json" "${p_partial}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${cli_err_dir}/mixed_skip.wqmod" --format=zip project.json
    WORKING_DIRECTORY "${cli_err_dir}/partial_json" COMMAND_ERROR_IS_FATAL ANY)
run(1 apply "${cli_err_dir}/mixed_skip.wqmod" -o "${cli_err_dir}/mixed_out")
if(EXISTS "${cli_err_dir}/mixed_out/TestBank.bnk")
    message(FATAL_ERROR "apply with skipped records should fail without --allow-partial")
endif()
run(0 apply "${cli_err_dir}/mixed_skip.wqmod" --allow-partial -o "${cli_err_dir}/mixed_out")
if(NOT EXISTS "${cli_err_dir}/mixed_out/TestBank.bnk")
    message(FATAL_ERROR "apply --allow-partial should write output")
endif()

# Regression #16: relative input + absolute --save-project in sibling folder, and preserving subfolder layout.
set(cli_rel_dir "${WORK}/cli-rel")
file(REMOVE_RECURSE "${cli_rel_dir}")
file(MAKE_DIRECTORY "${cli_rel_dir}/a" "${cli_rel_dir}/projects" "${cli_rel_dir}/game/ru" "${cli_rel_dir}/elsewhere")
file(COPY_FILE "${bank}" "${cli_rel_dir}/a/TestBank.bnk")
file(COPY_FILE "${bank}" "${cli_rel_dir}/game/ru/TestBank.bnk")

execute_process(COMMAND "${CLI}" property "a/TestBank.bnk" --id 10002 --set Loop=4
    -o "${cli_rel_dir}/rel_out" --save-project "${cli_rel_dir}/projects/p.wqmod"
    WORKING_DIRECTORY "${cli_rel_dir}" RESULT_VARIABLE r1 OUTPUT_VARIABLE o1 ERROR_VARIABLE e1)
if(NOT r1 EQUAL 0)
    message(FATAL_ERROR "relative property --save-project failed: ${o1}\n${e1}")
endif()
execute_process(COMMAND "${CLI}" apply "${cli_rel_dir}/projects/p.wqmod" -o "${cli_rel_dir}/rel_apply"
    WORKING_DIRECTORY "${cli_rel_dir}/elsewhere" RESULT_VARIABLE r2 OUTPUT_VARIABLE o2 ERROR_VARIABLE e2)
if(NOT r2 EQUAL 0 OR NOT EXISTS "${cli_rel_dir}/rel_apply/TestBank.bnk")
    message(FATAL_ERROR "apply from elsewhere failed: ${o2}\n${e2}")
endif()

run(0 property "${cli_rel_dir}/game" --id 10002 --set Loop=4 -o "${cli_rel_dir}/first"
    --save-project "${cli_rel_dir}/full.wqmod")
if(NOT EXISTS "${cli_rel_dir}/first/ru/TestBank.bnk")
    message(FATAL_ERROR "expected subfolder structure in first/ru/TestBank.bnk")
endif()
run(0 apply "${cli_rel_dir}/full.wqmod" -o "${cli_rel_dir}/second")
if(NOT EXISTS "${cli_rel_dir}/second/ru/TestBank.bnk")
    message(FATAL_ERROR "apply lost subfolder structure (missing second/ru/TestBank.bnk)")
endif()

# New CLI features: search, refs, check, bundled libraries, xorpad recover/list,
# selective extract, property --range, and variant --move / --move-switch.
set(cli_new_dir "${WORK}/cli-new")
file(REMOVE_RECURSE "${cli_new_dir}")
file(MAKE_DIRECTORY "${cli_new_dir}")

# 1. search
run(1 search "${bank}" --loop)
if(NOT output MATCHES "0 found")
    message(FATAL_ERROR "Expected no looping objects in unedited TestBank.bnk: ${output}")
endif()
run(0 search "${WORK}/edited/TestBank.bnk" --loop)
if(NOT output MATCHES "Sound 10002")
    message(FATAL_ERROR "Expected Sound 10002 from search --loop: ${output}")
endif()
run(0 search "${bank}" --storage bank)
if(NOT output MATCHES "Sound 10002" OR NOT output MATCHES "30001[.]wem")
    message(FATAL_ERROR "Expected Sound 10002 and 30001.wem from search --storage bank: ${output}")
endif()
run(1 search "${bank}" --storage streamed)
run(0 search "${WORK}/edited/TestBank.bnk" --property Loop --eq 3)
if(NOT output MATCHES "Sound 10002")
    message(FATAL_ERROR "Expected Sound 10002 from search --property Loop --eq 3: ${output}")
endif()
run(1 search "${bank}" --property Volume --gt 10)
run(1 search "${bank}" --property UnknownProp --any)
run(0 search "${FIXTURE}/Init.bnk" "${bank}" --bus "Master Audio Bus" --inherited)
run(1 search "${bank}" --bus "NoSuchBus")

# 2. refs & check
run(0 refs "${bank}" --id 10002)
if(NOT output MATCHES "ActionPlay 40001" OR NOT output MATCHES "idExt")
    message(FATAL_ERROR "Expected ActionPlay 40001 idExt reference to 10002: ${output}")
endif()
run(0 refs "${bank}" --id 30001)
if(NOT output MATCHES "Sound 10002" OR NOT output MATCHES "30001[.]wem")
    message(FATAL_ERROR "Expected Sound 10002 reference and media copy for 30001: ${output}")
endif()
run(1 refs "${bank}" --id 999999999)
run(0 check "${bank}")
if(NOT output MATCHES "0 errors, 0 warnings")
    message(FATAL_ERROR "Expected clean check for TestBank.bnk: ${output}")
endif()

# 3. xorpad --list, --xorpad-name, --bundled-xorpad, --recover, and --bundled-wqn
run(0 xorpad --list)
if(NOT output MATCHES "Limbo Demo" OR NOT output MATCHES "World of Tanks")
    message(FATAL_ERROR "Expected bundled xorpads in xorpad --list: ${output}")
endif()
set(xor_rec_dir "${cli_new_dir}/xor-rec")
file(MAKE_DIRECTORY "${xor_rec_dir}/in")
file(COPY_FILE "${FIXTURE}/Init.bnk" "${xor_rec_dir}/in/Init.bnk")
file(COPY_FILE "${bank}" "${xor_rec_dir}/in/TestBank.bnk")
run(0 xorpad "${xor_rec_dir}/in" --xorpad-name "Limbo" --encrypt -o "${xor_rec_dir}/enc")
run(1 info "${xor_rec_dir}/enc/TestBank.bnk")
run(2 check "${xor_rec_dir}/enc/TestBank.bnk")
run(0 info "${xor_rec_dir}/enc" --bundled-xorpad)
run(1 xorpad "${xor_rec_dir}/enc" --recover -o "${xor_rec_dir}/recovered.bin")
if(NOT error MATCHES "multiple plausible bank versions")
    message(FATAL_ERROR "Expected multiple plausible bank versions error: ${error}")
endif()
run(0 xorpad "${xor_rec_dir}/enc" --recover --bank-version 135 -o "${xor_rec_dir}/recovered.bin")
run(0 info "${xor_rec_dir}/enc/TestBank.bnk" --xorpad "${xor_rec_dir}/recovered.bin")
file(READ "${xor_rec_dir}/recovered.bin" recovered_hex HEX)
cmake_path(GET CLI PARENT_PATH cli_dir)
file(READ "${cli_dir}/WaveQuench/xorpads/Limbo Demo/xorpad.bin" limbo_hex HEX)
if(NOT recovered_hex STREQUAL limbo_hex)
    message(FATAL_ERROR "Recovered xorpad differs from Limbo Demo key")
endif()

run(0 fnv SFX)
string(REGEX MATCH "[0-9]+" sfx_id "${output}")
run(0 fnv --id "${sfx_id}" --bundled-wqn --bases-only)
if(NOT output MATCHES "SFX")
    message(FATAL_ERROR "Expected --bundled-wqn to resolve SFX: ${output}")
endif()

# 4. selective extract
set(sel_ext_dir "${cli_new_dir}/extract")
run(0 extract "${bank}" --id 30001 -o "${sel_ext_dir}/wem")
if(NOT EXISTS "${sel_ext_dir}/wem/30001.wem")
    message(FATAL_ERROR "Expected selective extract to write 30001.wem")
endif()
run(0 extract "${bank}" --id 30001 --format wav -o "${sel_ext_dir}/wav")
if(NOT EXISTS "${sel_ext_dir}/wav/30001.wav")
    message(FATAL_ERROR "Expected selective extract to write 30001.wav")
endif()
run(0 extract "${bank}" --object 1772825051 --format wav -o "${sel_ext_dir}/obj")
if(NOT EXISTS "${sel_ext_dir}/obj/30001.wav")
    message(FATAL_ERROR "Expected selective extract by event object to write 30001.wav")
endif()
run(1 extract "${bank}" --id 999999 -o "${sel_ext_dir}/missing")

# 5. property --range
set(range_dir "${cli_new_dir}/range")
run(0 property "${bank}" --id 10002 --range Volume=-2.5:2.5 -o "${range_dir}/added"
    --save-project "${range_dir}/range.wqmod")
run(0 property "${range_dir}/added/TestBank.bnk" --id 10002 --get Volume)
if(NOT output MATCHES "range=-2[.]5[.][.]2[.]5")
    message(FATAL_ERROR "Expected Volume range=-2.5..2.5 after add: ${output}")
endif()
run(0 apply "${range_dir}/range.wqmod" -o "${range_dir}/reapplied")
run(0 property "${range_dir}/reapplied/TestBank.bnk" --id 10002 --get Volume)
if(NOT output MATCHES "range=-2[.]5[.][.]2[.]5")
    message(FATAL_ERROR "Expected Volume range=-2.5..2.5 after apply: ${output}")
endif()
run(0 property "${range_dir}/added/TestBank.bnk" --id 10002 --range Volume=-1:1 -o "${range_dir}/updated")
run(0 property "${range_dir}/updated/TestBank.bnk" --id 10002 --get Volume)
if(NOT output MATCHES "range=-1([.]0)?[.][.]1([.]0)?")
    message(FATAL_ERROR "Expected Volume range=-1..1 after update: ${output}")
endif()
run(1 property "${bank}" --id 10002 --range Volume=2:3 --dry-run)
run(1 property "${bank}" --id 10002 --range Loop=-1:1 --dry-run)

# 6. variant --move and --move-switch on a synthetic v135 bank
set(var_dir "${cli_new_dir}/variant")
file(MAKE_DIRECTORY "${var_dir}")
set(syn_bank "${var_dir}/switch_random.bnk")
if(WIN32)
    execute_process(COMMAND powershell -NoProfile -Command
        "$ErrorActionPreference='Stop';"
        "function New-Buf { [IO.MemoryStream]::new() };"
        "function U8($s,$v){ $s.WriteByte([byte]$v) };"
        "function U16($s,$v){ $b=[BitConverter]::GetBytes([uint16]$v); $s.Write($b,0,2) };"
        "function U32($s,$v){ $b=[BitConverter]::GetBytes([uint32]$v); $s.Write($b,0,4) };"
        "function F32($s,$v){ $b=[BitConverter]::GetBytes([float]$v); $s.Write($b,0,4) };"
        "function Raw($s,$b){ $s.Write($b,0,$b.Length) };"
        "function Tag($s,$t){ $b=[Text.Encoding]::ASCII.GetBytes($t); $s.Write($b,0,4) };"
        "function Chunk($s,$t,$c){ $b=$c.ToArray(); Tag $s $t; U32 $s $b.Length; Raw $s $b };"
        "function SoundBody($id,$mid,$parentId,$sz){ $d=New-Buf; U32 $d $id; U32 $d 0x00040001; U8 $d 0; U32 $d $mid; U32 $d $sz; U8 $d 0; U8 $d 0; U8 $d 0; U8 $d 0; U32 $d 0; U32 $d $parentId; U8 $d 0; U8 $d 0; U8 $d 0; U8 $d 0; U8 $d 0; U32 $d 0; U8 $d 0; U8 $d 0; U16 $d 0; U8 $d 0; U8 $d 0; U8 $d 0; U8 $d 0; U16 $d 0; $d.ToArray() };"
        "function BaseParams($id){ $d=New-Buf; U32 $d $id; U8 $d 0; U8 $d 0; U8 $d 0; U32 $d 0; U32 $d 0; U8 $d 0; U8 $d 0; U8 $d 0; U8 $d 0; U8 $d 0; U32 $d 0; U8 $d 0; U8 $d 0; U16 $d 0; U8 $d 0; U8 $d 0; U8 $d 0; U8 $d 0; U16 $d 0; $d.ToArray() };"
        "function AddObj($h,$t,$b){ U8 $h $t; U32 $h $b.Length; Raw $h $b };"
        "function AddRan($h,$id,$cs){ $d=New-Buf; Raw $d (BaseParams $id); U16 $d 0; U16 $d 0; U16 $d 0; F32 $d 0; F32 $d 0; F32 $d 0; U16 $d 0; U8 $d 0; U8 $d 0; U8 $d 0; U8 $d 0; U32 $d $cs.Length; foreach($c in $cs){ U32 $d $c }; U16 $d $cs.Length; foreach($c in $cs){ U32 $d $c; U32 $d 50000 }; AddObj $h 5 $d.ToArray() };"
        "function AddSw($h,$id,$c1,$c2){ $d=New-Buf; Raw $d (BaseParams $id); U8 $d 0; U32 $d 777; U32 $d 111; U8 $d 0; U32 $d 2; U32 $d $c1; U32 $d $c2; U32 $d 2; U32 $d 111; U32 $d 2; U32 $d $c1; U32 $d $c2; U32 $d 222; U32 $d 0; U32 $d 2; U32 $d $c1; U8 $d 0; U8 $d 0; F32 $d 0; F32 $d 0; U32 $d $c2; U8 $d 0; U8 $d 0; F32 $d 0; F32 $d 0; AddObj $h 6 $d.ToArray() };"
        "$wem=New-Object byte[] 16; for($i=0;$i -lt 16;$i++){ $wem[$i]=0x11 };"
        "$didx=New-Buf; $data=New-Buf; foreach($id in 5001,5002,5003,5004,5005){ U32 $didx $id; U32 $didx $data.Length; U32 $didx $wem.Length; Raw $data $wem };"
        "$hirc=New-Buf; U32 $hirc 8;"
        "AddObj $hirc 2 (SoundBody 4001 5001 3001 16);"
        "AddObj $hirc 2 (SoundBody 4002 5002 3001 16);"
        "AddObj $hirc 2 (SoundBody 4003 5003 3002 16);"
        "AddObj $hirc 2 (SoundBody 4004 5004 3003 16);"
        "AddObj $hirc 2 (SoundBody 4005 5005 3002 16);"
        "AddRan $hirc 3001 @(4001,4002); AddSw $hirc 3002 4003 4005; AddRan $hirc 3003 @(4004);"
        "$bkhd=New-Buf; U32 $bkhd 135; U32 $bkhd 1234; U32 $bkhd 0; U32 $bkhd 0; U32 $bkhd 0;"
        "$bank=New-Buf; Chunk $bank 'BKHD' $bkhd; Chunk $bank 'DIDX' $didx; Chunk $bank 'DATA' $data; Chunk $bank 'HIRC' $hirc;"
        "[IO.File]::WriteAllBytes('${syn_bank}', $bank.ToArray())"
        COMMAND_ERROR_IS_FATAL ANY)
else()
    execute_process(COMMAND python3 -c [=[
import struct, sys
p = struct.pack
def sbody(id, mid, pid, sz):
    return p('<IIBIIBBBBIIB', id, 0x00040001, 0, mid, sz, 0, 0, 0, 0, 0, pid, 0) + b'\x00\x00\x00\x00' + p('<I',0) + b'\x00\x00' + p('<H',0) + b'\x00\x00\x00\x00' + p('<H',0)
def bparams(id):
    return p('<IBBBII', id, 0, 0, 0, 0, 0) + b'\x00\x00\x00\x00\x00' + p('<I',0) + b'\x00\x00' + p('<H',0) + b'\x00\x00\x00\x00' + p('<H',0)
def obj(t, body): return p('<BI', t, len(body)) + body
def ran(id, cs):
    b = bparams(id) + p('<HHHfffHBBBBI', 0,0,0,0,0,0,0,0,0,0,0,len(cs))
    for c in cs: b += p('<I', c)
    b += p('<H', len(cs))
    for c in cs: b += p('<II', c, 50000)
    return obj(5, b)
def sw(id, c1, c2):
    b = bparams(id) + p('<BIIBI', 0, 777, 111, 0, 2) + p('<III', c1, c2, 2)
    b += p('<IIII', 111, 2, c1, c2) + p('<III', 222, 0, 2)
    b += p('<IBBff', c1, 0, 0, 0.0, 0.0) + p('<IBBff', c2, 0, 0, 0.0, 0.0)
    return obj(6, b)
def chunk(tag, data): return tag + p('<I', len(data)) + data
wem = b'\x11'*16
didx = data = b''
for mid in (5001,5002,5003,5004,5005):
    didx += p('<III', mid, len(data), len(wem))
    data += wem
hirc = p('<I', 8) + obj(2, sbody(4001,5001,3001,16)) + obj(2, sbody(4002,5002,3001,16)) + obj(2, sbody(4003,5003,3002,16)) + obj(2, sbody(4004,5004,3003,16)) + obj(2, sbody(4005,5005,3002,16)) + ran(3001, [4001,4002]) + sw(3002, 4003, 4005) + ran(3003, [4004])
bkhd = p('<IIIII', 135, 1234, 0, 0, 0)
open(sys.argv[1], 'wb').write(chunk(b'BKHD', bkhd) + chunk(b'DIDX', didx) + chunk(b'DATA', data) + chunk(b'HIRC', hirc))
]=] "${syn_bank}"
        COMMAND_ERROR_IS_FATAL ANY)
endif()

run(0 variant "${syn_bank}" --container 3003 --move 4001 -o "${var_dir}/moved"
    --save-project "${var_dir}/moved.wqmod")
run(0 refs "${var_dir}/moved/switch_random.bnk" --id 4001)
if(NOT output MATCHES "RanSeqCntr 3003" OR output MATCHES "RanSeqCntr 3001")
    message(FATAL_ERROR "Expected 4001 moved from 3001 to 3003: ${output}")
endif()
run(0 apply "${var_dir}/moved.wqmod" -o "${var_dir}/moved_apply")
run(0 refs "${var_dir}/moved_apply/switch_random.bnk" --id 4001)
if(NOT output MATCHES "RanSeqCntr 3003" OR output MATCHES "RanSeqCntr 3001")
    message(FATAL_ERROR "Expected applied move from 3001 to 3003: ${output}")
endif()

run(0 variant "${syn_bank}" --container 3002 --move-switch 4003=111:222 -o "${var_dir}/sw"
    --save-project "${var_dir}/sw.wqmod")
run(0 dump "${var_dir}/sw/switch_random.bnk" -o "${var_dir}/sw.xml")
file(READ "${var_dir}/sw.xml" sw_xml)
string(FIND "${sw_xml}" "value=\"222\"" sw222_pos)
if(sw222_pos LESS 0)
    message(FATAL_ERROR "Expected switch 222 in dumped XML")
endif()
string(SUBSTRING "${sw_xml}" "${sw222_pos}" -1 sw222_tail)
if(NOT sw222_tail MATCHES "4003")
    message(FATAL_ERROR "Expected switch 222 to contain 4003 in dumped XML")
endif()
run(0 apply "${var_dir}/sw.wqmod" -o "${var_dir}/sw_apply")
run(0 info "${var_dir}/sw_apply/switch_random.bnk")
