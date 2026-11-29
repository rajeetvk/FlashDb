add_executable(flashdb_tests
  test_main.cpp
  test_parser.cpp
  test_database.cpp
  test_commands.cpp
)
target_link_libraries(flashdb_tests PRIVATE flashdb_core)
add_test(NAME unit_tests COMMAND flashdb_tests)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(NAME integration_tests
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration_test.py $<TARGET_FILE:flashdb-server>)
endif()

if(Python3_Interpreter_FOUND)
  add_test(NAME fuzz_tests
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/fuzz_test.py $<TARGET_FILE:flashdb-server>)
endif()
