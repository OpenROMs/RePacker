cmake_minimum_required(VERSION 3.16)

project(repacker VERSION 1.2.0 LANGUAGES CXX)

option(REPACKER_BUILD_TESTS "Build the Catch2 test suite" ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(REPACKER_SOURCES
    src/byte_buffer.cpp
    src/checksum.cpp
    src/json.cpp
    src/log.cpp
    src/path_utils.cpp
    src/fingerprint.cpp
    src/cartridge/nds.cpp
    src/cartridge/nes.cpp
    src/cartridge/n64.cpp
    src/cartridge/megadrive.cpp
    src/cartridge/gb.cpp
    src/cartridge/gba.cpp
    src/cartridge/snes.cpp
    src/disc/iso9660.cpp
    src/disc/xiso.cpp
    src/disc/gamecube.cpp
    src/disc/mode2.cpp
    src/disc/edcecc.cpp
    src/disc/exefs.cpp
    src/disc/romfs.cpp
    src/sha256.cpp
    src/repacker.cpp
)

add_library(repacker STATIC ${REPACKER_SOURCES})
add_library(repacker::repacker ALIAS repacker)
target_include_directories(repacker
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)
target_compile_features(repacker PUBLIC cxx_std_17)
set_target_properties(repacker PROPERTIES OUTPUT_NAME repacker)

if(MSVC)
    target_compile_options(repacker PRIVATE /W4 /permissive-)
else()
    target_compile_options(repacker PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(repacker_cli src/main.cpp)
set_target_properties(repacker_cli PROPERTIES OUTPUT_NAME repacker)
target_link_libraries(repacker_cli PRIVATE repacker)

include(GNUInstallDirs)
install(TARGETS repacker repacker_cli
    EXPORT repackerTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES LICENSE README.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(EXPORT repackerTargets
    NAMESPACE repacker::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/repacker
)

include(CTest)
if(BUILD_TESTING AND REPACKER_BUILD_TESTS)
    include(FetchContent)
    FetchContent_Declare(
        Catch2
        URL https://github.com/catchorg/Catch2/archive/refs/tags/v3.7.1.tar.gz
        URL_HASH SHA256=c991b247a1a0d7bb9c39aa35faf0fe9e19764213f28ffba3109388e62ee0269c
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(Catch2)

    add_executable(repacker_tests
        tests/test_json.cpp
        tests/test_checksum.cpp
        tests/test_fingerprint.cpp
        tests/test_iso9660.cpp
        tests/test_xiso.cpp
        tests/test_gamecube.cpp
        tests/test_mode2.cpp
        tests/test_3ds.cpp
        tests/test_nds.cpp
        tests/test_nes.cpp
        tests/test_gb.cpp
        tests/test_gba.cpp
        tests/test_snes.cpp
        tests/test_n64.cpp
        tests/test_megadrive.cpp
        tests/test_cartridge_fingerprint.cpp
        tests/test_repacker.cpp
    )
    target_link_libraries(repacker_tests PRIVATE repacker Catch2::Catch2WithMain)
    target_include_directories(repacker_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    if(MSVC)
        target_compile_options(repacker_tests PRIVATE /W4 /permissive-)
    else()
        target_compile_options(repacker_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    include(Catch)
    catch_discover_tests(repacker_tests)
endif()
