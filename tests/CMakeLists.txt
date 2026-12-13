add_test(NAME cli.regression
    COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:wavequench_cli>
        -DFIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/wwise2019/game
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli -P ${CMAKE_CURRENT_SOURCE_DIR}/cli.cmake)
set_tests_properties(cli.regression PROPERTIES TIMEOUT 120)
add_executable(wavequench_audio_tests audio_tests.cpp)
target_link_libraries(wavequench_audio_tests PRIVATE wavequench_audio Catch2::Catch2WithMain)
add_test(NAME audio.regression COMMAND wavequench_audio_tests)
