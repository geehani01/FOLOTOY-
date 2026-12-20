set(PS_DIR "app_pasport_solat")
set(AVATAR_PNG "${CMAKE_CURRENT_SOURCE_DIR}/../assets/avatar.png")
set(AVATAR_C "${CMAKE_CURRENT_BINARY_DIR}/avatar_img.c")
set(NEX_PNG "${CMAKE_CURRENT_SOURCE_DIR}/../assets/nex_ai.png")
set(NEX_C "${CMAKE_CURRENT_BINARY_DIR}/nex_frames.c")

idf_component_register(
    SRCS "main.c"
         "${PS_DIR}/solat_logic.c"
         "${PS_DIR}/solat_json.c"
         "${PS_DIR}/solat_input.c"
         "${PS_DIR}/zones.c"
         "${PS_DIR}/ps_audio.c"
         "${PS_DIR}/ps_storage.c"
         "${PS_DIR}/ps_sync.c"
         "${PS_DIR}/ps_wifi.c"
         "${PS_DIR}/theme_pixel.c"
         "${PS_DIR}/icons_wifi.c"
         "${PS_DIR}/ui_pasport.c"
         "${PS_DIR}/ui_solat.c"
         "${PS_DIR}/ui_tetapan.c"
         "${PS_DIR}/ui_ai.c"
         "${PS_DIR}/xz_proto.c"
         "${PS_DIR}/ps_xz.c"
         "${PS_DIR}/fonts/pixel_font_8.c"
         "${PS_DIR}/fonts/pixel_font_16.c"
         "${AVATAR_C}"
         "${NEX_C}"
    INCLUDE_DIRS "." "${PS_DIR}"
    REQUIRES bsp esp_timer esp_event esp_netif esp_wifi esp_http_client mbedtls nvs_flash json
             esp_app_format esp_websocket_client esp_audio_codec
)

# The avatar is generated at build time: assets/avatar.png when present,
# otherwise a built-in pixel placeholder. Re-run CMake when the file appears.
set(AVATAR_DEPS "${CMAKE_CURRENT_SOURCE_DIR}/${PS_DIR}/avatar_gen.py")
if(EXISTS "${AVATAR_PNG}")
    list(APPEND AVATAR_DEPS "${AVATAR_PNG}")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_CURRENT_SOURCE_DIR}/../assets")
add_custom_command(
    OUTPUT "${AVATAR_C}"
    COMMAND ${python} "${CMAKE_CURRENT_SOURCE_DIR}/${PS_DIR}/avatar_gen.py"
            "${AVATAR_PNG}" "${AVATAR_C}"
    DEPENDS ${AVATAR_DEPS}
    COMMENT "Generating Pasport Solat avatar image"
    VERBATIM)

# NEX AI robot poses (TANYA screen), generated the same way from assets/nex_ai.png.
set(NEX_DEPS "${CMAKE_CURRENT_SOURCE_DIR}/${PS_DIR}/nex_gen.py"
             "${CMAKE_CURRENT_SOURCE_DIR}/${PS_DIR}/avatar_gen.py")
if(EXISTS "${NEX_PNG}")
    list(APPEND NEX_DEPS "${NEX_PNG}")
endif()
add_custom_command(
    OUTPUT "${NEX_C}"
    COMMAND ${python} "${CMAKE_CURRENT_SOURCE_DIR}/${PS_DIR}/nex_gen.py"
            "${NEX_PNG}" "${NEX_C}"
    DEPENDS ${NEX_DEPS}
    COMMENT "Generating NEX AI robot frames"
    VERBATIM)
