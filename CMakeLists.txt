cmake_minimum_required(VERSION 3.16)
project(csub_linux VERSION 0.6.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(BUILD_TOOLS "Compilar utilitarios auxiliares de analise estatica (pe_inspect)" ON)

include(CTest)

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBCURL REQUIRED IMPORTED_TARGET libcurl)
find_package(ZLIB REQUIRED)

# Nucleo: hash OpenSubtitles 64-bit, Base64, provedores HTTPS, parsers XML/JSON e extrator ZIP.
add_library(legendas_core STATIC
    src/core.c
    src/providers.c
    src/zip_extract.c
)
target_include_directories(legendas_core PUBLIC include)
target_link_libraries(legendas_core PUBLIC ZLIB::ZLIB)
target_compile_definitions(legendas_core PRIVATE _FILE_OFFSET_BITS=64)

# Cliente CLI Linux.
add_executable(legendas-search src/main.c)
target_link_libraries(legendas-search PRIVATE legendas_core PkgConfig::LIBCURL)

if(MSVC)
    target_compile_options(legendas_core PRIVATE /W4)
    target_compile_options(legendas-search PRIVATE /W4)
else()
    target_compile_options(legendas_core PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(legendas-search PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TOOLS)
    add_executable(pe_inspect tools/pe_inspect.c)
    if(MSVC)
        target_compile_options(pe_inspect PRIVATE /W4)
    else()
        target_compile_options(pe_inspect PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()

install(TARGETS legendas-search RUNTIME DESTINATION bin)

if(BUILD_TESTING)
    add_executable(test_legendas_core tests/test_core.c)
    target_link_libraries(test_legendas_core PRIVATE legendas_core)
    if(MSVC)
        target_compile_options(test_legendas_core PRIVATE /W4)
    else()
        target_compile_options(test_legendas_core PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME legendas_core COMMAND test_legendas_core)

    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(
            NAME legendas_nemo
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_nemo.py
        )
    endif()
endif()
