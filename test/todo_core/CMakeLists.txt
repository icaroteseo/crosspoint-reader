FetchContent_Declare(
  arduinojson
  GIT_REPOSITORY https://github.com/bblanchon/ArduinoJson.git
  GIT_TAG v7.4.2
  # Header-only use: point at a missing subdirectory so its own CMake project is skipped.
  SOURCE_SUBDIR header-only
)
FetchContent_MakeAvailable(arduinojson)

add_executable(TodoCoreTest
  TodoCoreTest.cpp
  ${REPO_ROOT}/lib/CalendarCore/CalendarDate.cpp
  ${REPO_ROOT}/lib/TodoCore/TodoData.cpp
)

target_include_directories(TodoCoreTest PRIVATE
  ${REPO_ROOT}/lib/CalendarCore
  ${REPO_ROOT}/lib/TodoCore
  ${arduinojson_SOURCE_DIR}/src
)

target_link_libraries(TodoCoreTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(TodoCoreTest)
