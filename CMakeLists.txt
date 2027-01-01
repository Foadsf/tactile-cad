cmake_minimum_required(VERSION 3.20)
project(tactile_cad VERSION 0.3.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(TCAD_WITH_OCCT "Build opt-in LGPL-2.1 OpenCASCADE adapter and CLI" OFF)
option(TCAD_WITH_QT_STUDIO "Build native Qt6 + OpenGL 3.3 TactileCAD Studio desktop MVP" OFF)
option(TCAD_WITH_NATIVE_APP "Build minimal SDL2 + OpenGL 3.3 GPU viewport harness" OFF)

# 1. Core MIT/Apache-2.0 Static Library & C99 ABI
add_library(tactile_cad STATIC core/src/c_api.cpp)
target_include_directories(tactile_cad PUBLIC core/include)
if(MSVC)
    target_compile_options(tactile_cad PRIVATE /W4 /WX)
else()
    target_compile_options(tactile_cad PRIVATE -Wall -Wextra -Werror -Wpedantic)
endif()

add_executable(tcad-cli core/src/tcad_cli.cpp)
target_link_libraries(tcad-cli PRIVATE tactile_cad)

# 2. Core Verification Test Suite
enable_testing()
add_executable(test_canonical core/tests/test_canonical.cpp)
target_link_libraries(test_canonical PRIVATE tactile_cad)
add_test(NAME canonical_cpp20 COMMAND test_canonical)

add_executable(test_layout_matrix core/tests/test_layout_matrix.cpp)
target_link_libraries(test_layout_matrix PRIVATE tactile_cad)
add_test(NAME responsive_layout_matrix COMMAND test_layout_matrix)

add_executable(test_mvp core/tests/test_mvp.cpp)
target_link_libraries(test_mvp PRIVATE tactile_cad)
add_test(NAME mvp_end_to_end COMMAND test_mvp)

add_executable(test_c99_consumer core/tests/test_c99_consumer.c)
target_link_libraries(test_c99_consumer PRIVATE tactile_cad m)
add_test(NAME c99_ffi_abi COMMAND test_c99_consumer)

# 3. Opt-in OpenCASCADE 7.9+/8.x Adapter (LGPL-2.1-only WITH OCCT-exception-1.0)
if(TCAD_WITH_OCCT)
    find_package(OpenCASCADE REQUIRED)
    add_library(tactile_cad_occt STATIC adapters/occt/src/occt_bridge.cpp adapters/occt/src/occt_session.cpp)
    target_include_directories(tactile_cad_occt PUBLIC adapters/occt/include core/include ${OpenCASCADE_INCLUDE_DIR})
    target_link_libraries(tactile_cad_occt PUBLIC
        TKDESTEP TKXCAF TKCAF TKLCAF TKCDF TKXSBase TKHLR TKFillet TKOffset TKShHealing TKBO TKBool TKPrim TKMesh
        TKTopAlgo TKGeomAlgo TKBRep TKGeomBase TKG3d TKG2d TKMath TKernel
    )

    add_executable(tcad-occt-cli adapters/occt/src/tcad_occt_cli.cpp)
    target_link_libraries(tcad-occt-cli PRIVATE tactile_cad_occt)

    add_executable(test_occt_bridge adapters/occt/tests/test_occt_bridge.cpp)
    target_link_libraries(test_occt_bridge PRIVATE tactile_cad_occt)
    add_test(NAME occt_bridge COMMAND test_occt_bridge)
endif()

# 4. Opt-in Native Qt6 + OpenGL 3.3 TactileCAD Studio Desktop MVP
if(TCAD_WITH_QT_STUDIO)
    find_package(Qt6 REQUIRED COMPONENTS Widgets OpenGLWidgets)
    find_package(Qt6 OPTIONAL_COMPONENTS Test)
    find_package(GLEW REQUIRED)
    find_package(OpenGL REQUIRED)
    add_library(tcad_studio_lib STATIC
        apps/native-qt/src/document_session.cpp
        apps/native-qt/src/viewport_widget.cpp
        apps/native-qt/src/studio_window.cpp
    )
    target_include_directories(tcad_studio_lib PUBLIC apps/native-qt/src)
    target_link_libraries(tcad_studio_lib PUBLIC tactile_cad Qt6::Widgets Qt6::OpenGLWidgets GLEW::GLEW OpenGL::GL)
    if(TCAD_WITH_OCCT)
        target_compile_definitions(tcad_studio_lib PUBLIC TCAD_HAS_OCCT=1)
        target_link_libraries(tcad_studio_lib PUBLIC tactile_cad_occt)
    endif()

    add_executable(tcad-studio apps/native-qt/src/main.cpp)
    target_link_libraries(tcad-studio PRIVATE tcad_studio_lib)
    if(WIN32)
        find_package(Python3 COMPONENTS Interpreter)
        if(Python3_FOUND)
            add_custom_command(TARGET tcad-studio POST_BUILD
                COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/scripts/deploy_studio_windows.py" "$<TARGET_FILE:tcad-studio>"
                COMMENT "Deploying Windows runtime DLL and Qt6 plugin closure beside tcad-studio.exe"
            )
        endif()
    endif()
    add_test(NAME qt_studio_startup COMMAND tcad-studio --self-check-startup)

    add_executable(test_session_core apps/native-qt/tests/test_session_core.cpp apps/native-qt/src/document_session.cpp)
    target_include_directories(test_session_core PRIVATE apps/native-qt/src)
    target_link_libraries(test_session_core PRIVATE tactile_cad)
    if(TCAD_WITH_OCCT)
        target_compile_definitions(test_session_core PRIVATE TCAD_HAS_OCCT=1)
        target_link_libraries(test_session_core PRIVATE tactile_cad_occt)
    endif()
    add_test(NAME qt_studio_session_core COMMAND test_session_core)

    if(TCAD_WITH_OCCT)
        add_executable(test_random_sketches apps/native-qt/tests/test_random_sketches.cpp apps/native-qt/src/document_session.cpp)
        target_include_directories(test_random_sketches PRIVATE apps/native-qt/src)
        target_compile_definitions(test_random_sketches PRIVATE TCAD_HAS_OCCT=1)
        target_link_libraries(test_random_sketches PRIVATE tactile_cad tactile_cad_occt)
        add_test(NAME qt_studio_random_sketches COMMAND test_random_sketches)

        add_executable(test_random_histories apps/native-qt/tests/test_random_histories.cpp apps/native-qt/src/document_session.cpp)
        target_include_directories(test_random_histories PRIVATE apps/native-qt/src)
        target_compile_definitions(test_random_histories PRIVATE TCAD_HAS_OCCT=1)
        target_link_libraries(test_random_histories PRIVATE tactile_cad tactile_cad_occt)
        add_test(NAME qt_studio_random_histories COMMAND test_random_histories)
    endif()

    if(Qt6Test_FOUND)
        add_executable(test_journeys apps/native-qt/tests/test_journeys.cpp)
        set_target_properties(test_journeys PROPERTIES AUTOMOC ON)
        target_link_libraries(test_journeys PRIVATE tcad_studio_lib Qt6::Test)
        add_test(NAME qt_studio_journeys COMMAND test_journeys)

        add_executable(test_phase2 apps/native-qt/tests/test_phase2.cpp)
        set_target_properties(test_phase2 PROPERTIES AUTOMOC ON)
        target_link_libraries(test_phase2 PRIVATE tcad_studio_lib Qt6::Test)
        add_test(NAME qt_studio_phase2 COMMAND test_phase2)

        add_executable(test_phase3 apps/native-qt/tests/test_phase3.cpp)
        set_target_properties(test_phase3 PROPERTIES AUTOMOC ON)
        target_link_libraries(test_phase3 PRIVATE tcad_studio_lib Qt6::Test)
        add_test(NAME qt_studio_phase3 COMMAND test_phase3)

        add_executable(test_phase4 apps/native-qt/tests/test_phase4.cpp)
        set_target_properties(test_phase4 PROPERTIES AUTOMOC ON)
        target_link_libraries(test_phase4 PRIVATE tcad_studio_lib Qt6::Test)
        add_test(NAME qt_studio_phase4 COMMAND test_phase4)
    endif()
endif()

# 5. Opt-in Minimal SDL2 + OpenGL 3.3 GPU Viewport Harness
if(TCAD_WITH_NATIVE_APP)
    find_package(SDL2 REQUIRED)
    find_package(GLEW REQUIRED)
    find_package(OpenGL REQUIRED)
    add_executable(tcad-app apps/native-gl/src/main.cpp)
    target_link_libraries(tcad-app PRIVATE tactile_cad SDL2::SDL2 GLEW::GLEW OpenGL::GL)
    add_test(NAME native_gl_smoke COMMAND tcad-app --smoke-test)
endif()
