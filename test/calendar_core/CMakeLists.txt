FetchContent_Declare(
  arduinojson
  GIT_REPOSITORY https://github.com/bblanchon/ArduinoJson.git
  GIT_TAG v7.4.2
  # Header-only use: point at a missing subdirectory so its own CMake project is skipped.
  SOURCE_SUBDIR header-only
)
FetchContent_MakeAvailable(arduinojson)

add_executable(CalendarCoreTest
  CalendarCoreTest.cpp
  ${REPO_ROOT}/lib/CalendarCore/CalendarDate.cpp
  ${REPO_ROOT}/lib/CalendarCore/CalendarData.cpp
)

target_include_directories(CalendarCoreTest PRIVATE
  ${REPO_ROOT}/lib/CalendarCore
  ${arduinojson_SOURCE_DIR}/src
)

target_link_libraries(CalendarCoreTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(CalendarCoreTest)
