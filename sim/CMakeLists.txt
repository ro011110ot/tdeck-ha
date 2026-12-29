# PC build of the portable parts: Home Assistant client, user interface and tests.
# Needs the sources that the firmware build downloads to firmware/managed_components.
cmake_minimum_required(VERSION 3.22)
project(tdeck_ha_sim C)
set(CMAKE_C_STANDARD 23)
set(CMAKE_C_EXTENSIONS ON)
find_package(CURL REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)

set(FIRMWARE ${CMAKE_CURRENT_SOURCE_DIR}/../firmware)
set(COMPONENTS ${FIRMWARE}/components)
set(LVGL ${FIRMWARE}/managed_components/lvgl__lvgl)
set(CJSON ${FIRMWARE}/managed_components/espressif__cjson/cJSON)
if(NOT EXISTS ${LVGL}/lvgl.h OR NOT EXISTS ${CJSON}/cJSON.c)
    message(FATAL_ERROR "Libraries not found: build the firmware first")
endif()

file(GLOB_RECURSE LVGL_SOURCES ${LVGL}/src/*.c)
add_library(lvgl STATIC ${LVGL_SOURCES})
target_include_directories(lvgl SYSTEM PUBLIC ${LVGL} ${LVGL}/include)
# Keep the colour format and fonts in step with firmware/sdkconfig.defaults.
target_compile_definitions(lvgl PUBLIC LV_CONF_SKIP LV_USE_SDL=1 LV_USE_QRCODE=1
                           LV_COLOR_FORMAT_DEFAULT=LV_COLOR_FORMAT_RGB565
                           LV_FONT_MONTSERRAT_12=1 LV_FONT_MONTSERRAT_14=1
                           LV_MEM_SIZE=1048576)
target_link_libraries(lvgl PUBLIC PkgConfig::SDL2 m)

add_library(cjson STATIC ${CJSON}/cJSON.c)
target_include_directories(cjson SYSTEM PUBLIC ${CJSON})

# Our own code runs with strict warnings and sanitizers.
add_library(checked INTERFACE)
target_compile_options(checked INTERFACE -Wall -Wextra -Werror -g
                       -fsanitize=address,undefined -fno-sanitize-recover=undefined)
target_link_options(checked INTERFACE -fsanitize=address,undefined)

file(GLOB HA_SOURCES ${COMPONENTS}/ha/*.c)
add_library(ha STATIC ${HA_SOURCES})
target_include_directories(ha PUBLIC ${COMPONENTS}/ha/include)
target_link_libraries(ha PUBLIC cjson m PRIVATE checked)

# Settings.
add_library(config STATIC ${COMPONENTS}/config/config.c)
target_include_directories(config PUBLIC ${COMPONENTS}/config/include)
target_link_libraries(config PRIVATE cjson m checked)

add_executable(test_config tests/test_config.c)
target_link_libraries(test_config PRIVATE config checked)

file(GLOB FONT_SOURCES ${COMPONENTS}/ui/fonts/*.c)
file(GLOB UI_SOURCES ${COMPONENTS}/ui/*.c)
add_library(ui STATIC ${UI_SOURCES} ${FONT_SOURCES})
target_include_directories(ui PUBLIC ${COMPONENTS}/ui/include
                           PRIVATE ${COMPONENTS}/ui/fonts)
# Short times for the tests.
target_compile_definitions(ui PRIVATE UI_PIN_DELAY_MS=1500u UI_LOCK_AFTER_MS=4000u)
target_link_libraries(ui PUBLIC ha config lvgl PRIVATE checked)

add_executable(tdeck_sim main.c platform.c transport.c)
target_link_libraries(tdeck_sim PRIVATE ui checked CURL::libcurl)

add_executable(test_ha tests/test_ha.c)
target_link_libraries(test_ha PRIVATE ha checked)
