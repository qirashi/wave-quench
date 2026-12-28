add_test(NAME cli.regression
    COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:wavequench_cli>
        -DFIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/wwise2019/game
        -DBANK_V150=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/wwise2023/Init.bnk
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli -P ${CMAKE_CURRENT_SOURCE_DIR}/cli.cmake)
set_tests_properties(cli.regression PROPERTIES TIMEOUT 120)
add_test(NAME reflect.regression
    COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:wavequench_cli>
        -DFIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/wwise2019/reflect/ReflectTest.bnk
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/reflect -P ${CMAKE_CURRENT_SOURCE_DIR}/reflect.cmake)
add_executable(wavequench_audio_tests audio_tests.cpp)
target_link_libraries(wavequench_audio_tests PRIVATE wavequench_audio Catch2::Catch2WithMain)
add_test(NAME audio.regression COMMAND wavequench_audio_tests)
add_executable(wavequench_event_tests event_tests.cpp)
target_link_libraries(wavequench_event_tests PRIVATE wavequench_core Catch2::Catch2WithMain)
target_compile_definitions(wavequench_event_tests PRIVATE
    WQ_WWISER_WOTB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../wwiserlib/testdata/wotb")
add_test(NAME event.regression COMMAND wavequench_event_tests)
add_executable(wavequench_action_tests action_tests.cpp)
target_link_libraries(wavequench_action_tests PRIVATE wavequench_core Catch2::Catch2WithMain)
add_test(NAME action.regression COMMAND wavequench_action_tests)
add_executable(wavequench_workspace_tests workspace_tests.cpp)
target_link_libraries(wavequench_workspace_tests PRIVATE wavequench_core Catch2::Catch2WithMain)
target_compile_definitions(wavequench_workspace_tests PRIVATE
    WQ_TEST_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
add_test(NAME workspace.regression COMMAND wavequench_workspace_tests)
add_executable(wavequench_project_tests project_tests.cpp)
target_link_libraries(wavequench_project_tests PRIVATE wavequench_project Catch2::Catch2WithMain)
target_compile_definitions(wavequench_project_tests PRIVATE
    WQ_TEST_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
add_test(NAME project.regression COMMAND wavequench_project_tests)
add_executable(wavequench_utility_tests utility_tests.cpp)
target_link_libraries(wavequench_utility_tests PRIVATE wavequench_core Catch2::Catch2WithMain)
target_compile_definitions(wavequench_utility_tests PRIVATE
    WQ_NAMES_DIR="${CMAKE_SOURCE_DIR}/data/names")
add_test(NAME utility.regression COMMAND wavequench_utility_tests)
