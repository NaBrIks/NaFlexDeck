# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Oleg Kozhevnikov
function(naflexdeck_font_data output)
    set(font "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/ui/fonts/RobotoMono-Regular.ttf")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${font}")
    file(READ "${font}" bytes HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${bytes}")
    set(generated "${CMAKE_CURRENT_BINARY_DIR}/naflexdeck_font_data.c")
    file(GENERATE OUTPUT "${generated}" CONTENT
        "/* Generated from Roboto Mono; see src/ui/fonts/OFL.txt. */\n#include <stdint.h>\n#include <stddef.h>\nconst uint8_t naflexdeck_roboto_mono_ttf[]={${bytes}};\nconst size_t naflexdeck_roboto_mono_ttf_size=sizeof(naflexdeck_roboto_mono_ttf);\n")
    set(${output} "${generated}" PARENT_SCOPE)
endfunction()
