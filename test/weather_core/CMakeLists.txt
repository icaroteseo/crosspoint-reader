FetchContent_Declare(
  arduinojson
  GIT_REPOSITORY https://github.com/bblanchon/ArduinoJson.git
  GIT_TAG v7.4.2
  # Header-only use: point at a missing subdirectory so its own CMake project is skipped.
  SOURCE_SUBDIR header-only
)
FetchContent_MakeAvailable(arduinojson)

add_executable(WeatherCoreTest
  WeatherCoreTest.cpp
  ${REPO_ROOT}/lib/WeatherCore/WeatherData.cpp
)

target_include_directories(WeatherCoreTest PRIVATE
  ${REPO_ROOT}/lib/WeatherCore
  ${arduinojson_SOURCE_DIR}/src
)

target_link_libraries(WeatherCoreTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(WeatherCoreTest)
