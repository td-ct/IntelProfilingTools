cmake_minimum_required(VERSION 3.24)

project(IntelProfilingTools VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_library(ipto_core
    src/app/options.cpp
    src/telemetry/aggregator.cpp
    src/telemetry/json.cpp
    src/telemetry/metric_mapper.cpp
)

target_include_directories(ipto_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(ipto_core PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(ipto_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(ipto_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(ipto-core-tests tests/core_tests.cpp)
    target_link_libraries(ipto-core-tests PRIVATE ipto_core)
    if(MSVC)
        target_compile_options(ipto-core-tests PRIVATE /W4 /permissive-)
    else()
        target_compile_options(ipto-core-tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME ipto-core-tests COMMAND ipto-core-tests)
endif()

configure_file(config/utmon-panther-lake.json
               "${CMAKE_CURRENT_BINARY_DIR}/config/utmon-panther-lake.json" COPYONLY)

if(WIN32)
    add_executable(intel-profiling-tools
        src/main.cpp
        src/platform/windows/named_pipe_server.cpp
        src/platform/windows/runtime_setup.cpp
        src/platform/windows/utl_runtime.cpp
        src/platform/windows/windows_system.cpp
    )
    target_link_libraries(intel-profiling-tools PRIVATE ipto_core winhttp bcrypt)
    target_include_directories(intel-profiling-tools PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/intel-utl/include"
    )
    target_compile_definitions(intel-profiling-tools PRIVATE
        UNICODE
        _UNICODE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _WIN32_WINNT=0x0A00
        IPTO_VERSION="${PROJECT_VERSION}"
    )
    if(MSVC)
        target_compile_options(intel-profiling-tools PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(intel-profiling-tools PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_custom_command(TARGET intel-profiling-tools POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/config"
                "$<TARGET_FILE_DIR:intel-profiling-tools>/config"
    )

    add_executable(intel-profiling-tools-gui WIN32
        src/gui_main.cpp
        src/platform/windows/named_pipe_server.cpp
        src/platform/windows/utl_runtime.cpp
        src/platform/windows/windows_system.cpp
    )
    target_link_libraries(intel-profiling-tools-gui PRIVATE ipto_core shell32)
    target_include_directories(intel-profiling-tools-gui PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/intel-utl/include"
    )
    target_compile_definitions(intel-profiling-tools-gui PRIVATE
        UNICODE
        _UNICODE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _WIN32_WINNT=0x0A00
        IPTO_VERSION="${PROJECT_VERSION}"
    )
    if(MSVC)
        target_compile_options(intel-profiling-tools-gui PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(intel-profiling-tools-gui PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_custom_command(TARGET intel-profiling-tools-gui POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/config"
                "$<TARGET_FILE_DIR:intel-profiling-tools-gui>/config"
    )

    install(TARGETS intel-profiling-tools intel-profiling-tools-gui RUNTIME DESTINATION bin)
    install(DIRECTORY config/ DESTINATION bin/config)
    install(FILES README.md DESTINATION share/doc/IntelProfilingTools)
    install(FILES docs/INTERFACE.md docs/RUNTIME.md
            DESTINATION share/doc/IntelProfilingTools)
    install(FILES third_party/intel-utl/LICENSE.txt
            DESTINATION share/doc/IntelProfilingTools
            RENAME intel-utl-LICENSE.txt)
else()
    message(STATUS "Windows executable skipped on this host; core library and tests remain available")
endif()
