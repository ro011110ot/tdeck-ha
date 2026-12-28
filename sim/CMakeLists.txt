# PC build of the user interface. Needs the LVGL sources that the firmware build
# downloads to firmware/managed_components.
cmake_minimum_required(VERSION 3.22)
project(tdeck_ha_sim C)
set(CMAKE_C_STANDARD 17)

set(FIRMWARE ${CMAKE_CURRENT_SOURCE_DIR}/../firmware)
set(LVGL ${FIRMWARE}/managed_components/lvgl__lvgl)
if(NOT EXISTS ${LVGL}/lvgl.h)
    message(FATAL_ERROR "LVGL not found: build the firmware first")
endif()

file(GLOB_RECURSE LVGL_SOURCES ${LVGL}/src/*.c)
add_library(lvgl STATIC ${LVGL_SOURCES})
target_include_directories(lvgl SYSTEM PUBLIC ${LVGL} ${LVGL}/include)
# Keep these in step with firmware/sdkconfig.defaults.
target_compile_definitions(lvgl PUBLIC LV_CONF_SKIP LV_COLOR_FORMAT_DEFAULT=LV_COLOR_FORMAT_RGB565
                           LV_FONT_MONTSERRAT_12=1 LV_FONT_MONTSERRAT_14=1)

add_executable(bringup_shot bringup_shot.c fake_board.c
               ${FIRMWARE}/main/bringup_screen.c)
target_include_directories(bringup_shot PRIVATE ${FIRMWARE}/main
                           ${FIRMWARE}/components/board/include)
target_compile_options(bringup_shot PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_link_options(bringup_shot PRIVATE -fsanitize=address,undefined)
target_link_libraries(bringup_shot PRIVATE lvgl m)
