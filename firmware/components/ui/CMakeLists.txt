file(GLOB FONTS fonts/*.c)
idf_component_register(SRCS "ui.c" "ui_view.c" "ui_format.c" "ui_setup.c" "ui_details.c" "ui_chart.c" "ui_language.c"
                            "ui_layout.c" "ui_maintenance.c" ${FONTS}
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "fonts"
                       REQUIRES ha config)
