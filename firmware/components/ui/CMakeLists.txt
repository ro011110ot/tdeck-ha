file(GLOB FONTS fonts/*.c)
idf_component_register(SRCS "ui.c" "ui_view.c" "ui_format.c" ${FONTS}
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "fonts"
                       REQUIRES ha)
