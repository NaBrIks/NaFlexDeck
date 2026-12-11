cmake_minimum_required(VERSION 3.24)
project(NaFlexDeckNative LANGUAGES C CXX)
if(NOT WIN32)
    message(FATAL_ERROR "The native panel uses the LVGL Windows backend")
endif()

get_filename_component(DOCK_ROOT ".." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
include("${DOCK_ROOT}/cmake/font-data.cmake")
naflexdeck_font_data(font_data)
set(MANAGED "${DOCK_ROOT}/managed_components")
set(UI_DIR "${MANAGED}/nacboruiforlvgl")
set(WEB_DIR "${MANAGED}/nawserver" CACHE PATH "NaWServer source matching src/idf_component.yml")
set(LVGL_SOURCE_DIR "${MANAGED}/lvgl__lvgl" CACHE PATH "LVGL 9.6 source")
set(TINYCBOR_SOURCE_DIR "${MANAGED}/espressif__cbor/tinycbor" CACHE PATH "TinyCBOR source")
set(LV_BUILD_CONF_PATH "${CMAKE_CURRENT_LIST_DIR}/lv_conf.h" CACHE FILEPATH "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)
add_subdirectory("${LVGL_SOURCE_DIR}" lvgl)

set(CBOR "${TINYCBOR_SOURCE_DIR}/src")
add_library(tinycbor STATIC "${CBOR}/cborparser.c" "${CBOR}/cborparser_float.c"
    "${CBOR}/cborencoder.c" "${CBOR}/cborvalidation.c")
target_include_directories(tinycbor PUBLIC "${CBOR}")
add_library(dock_ui STATIC)
foreach(source style_service style_runtime style_dispatch screen_runtime screen_decode widget_registry widget_dispatch
        screen_styles capabilities project_codec project_service project_store project_catalog_store
        data_value data_registry data_catalog binding_expression screen_bindings screen_views)
    target_sources(dock_ui PRIVATE "${UI_DIR}/src/${source}.cpp")
endforeach()
target_include_directories(dock_ui PUBLIC "${UI_DIR}/include")
target_compile_features(dock_ui PUBLIC cxx_std_17)
target_compile_definitions(dock_ui PUBLIC LVGL_CBOR_HAS_HISTORY=0)
target_link_libraries(dock_ui PUBLIC lvgl::lvgl tinycbor)

include("${WEB_DIR}/cmake/NaWServer.cmake")
nawserver_add_library(dock_web PLATFORM windows WS_CLIENT NO_SSE NO_AUTH NO_CLIENT_QUOTAS NO_API_KEYS)
add_executable(naflexdeck_panel main.cpp obs_verify.cpp ui_verify.cpp "${DOCK_ROOT}/src/dock.cpp" "${DOCK_ROOT}/src/dock_obs.cpp" "${DOCK_ROOT}/src/obs.cpp")
target_sources(naflexdeck_panel PRIVATE "${DOCK_ROOT}/src/dock_capture.cpp")
target_sources(naflexdeck_panel PRIVATE "${DOCK_ROOT}/src/audio_meter_widget.cpp")
target_sources(naflexdeck_panel PRIVATE "${DOCK_ROOT}/src/audio_fader_widget.cpp")
target_sources(naflexdeck_panel PRIVATE "${DOCK_ROOT}/src/font_sample_widget.cpp" "${font_data}")
target_sources(naflexdeck_panel PRIVATE "${DOCK_ROOT}/src/dock_ui_state.cpp" "${DOCK_ROOT}/src/dock_network.cpp")
target_sources(naflexdeck_panel PRIVATE
    "${DOCK_ROOT}/src/panel_probe.cpp"
    "${DOCK_ROOT}/src/dock_panel.cpp"
    "${DOCK_ROOT}/src/dock_project.cpp"
    "${DOCK_ROOT}/src/panel_palette.cpp"
    "${DOCK_ROOT}/src/panel_settings.cpp"
    "${DOCK_ROOT}/src/chat_snapshot.cpp")
target_sources(naflexdeck_panel PRIVATE "${DOCK_ROOT}/src/ui/fonts/obs_font_14.c" "${DOCK_ROOT}/src/ui/fonts/obs_font_20.c" "${DOCK_ROOT}/src/ui/fonts/obs_digits_32.c")
include("${WEB_DIR}/cmake/NaWServerJson.cmake")
nawserver_attach_json(naflexdeck_panel bounded)
target_include_directories(naflexdeck_panel PRIVATE "${DOCK_ROOT}/src")
target_compile_definitions(naflexdeck_panel PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(naflexdeck_panel PRIVATE dock_ui dock_web user32 gdi32 imm32 shcore crypt32)

add_executable(naflexdeck_obs_state_test EXCLUDE_FROM_ALL obs_state_test.cpp "${DOCK_ROOT}/src/obs.cpp")
target_include_directories(naflexdeck_obs_state_test PRIVATE "${DOCK_ROOT}/src")
target_link_libraries(naflexdeck_obs_state_test PRIVATE dock_web crypt32)
nawserver_attach_json(naflexdeck_obs_state_test bounded)

add_executable(naflexdeck_audio_meter_test EXCLUDE_FROM_ALL audio_meter_test.cpp)
target_include_directories(naflexdeck_audio_meter_test PRIVATE "${DOCK_ROOT}/src")
target_compile_features(naflexdeck_audio_meter_test PRIVATE cxx_std_17)

add_executable(naflexdeck_gain_scale_test EXCLUDE_FROM_ALL gain_scale_test.cpp)
target_include_directories(naflexdeck_gain_scale_test PRIVATE "${DOCK_ROOT}/src")
target_compile_features(naflexdeck_gain_scale_test PRIVATE cxx_std_17)
