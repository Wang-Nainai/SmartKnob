idf_component_register(SRCS "webcfg.c"
                       INCLUDE_DIRS include
                       REQUIRES esp_http_server nvs_flash esp_app_format esp_timer app_update app_state motor blehid display led esp_wifi env_hist hass_cfg)
idf_build_get_property(python PYTHON)
set(page "${CMAKE_CURRENT_BINARY_DIR}/web_page.h")
add_custom_command(OUTPUT "${page}"
    COMMAND "${python}" "${CMAKE_CURRENT_SOURCE_DIR}/pack.py" "${page}"
    DEPENDS pack.py index.html style.css app.js export.js glass.js smartknob.yaml ../ui/fonts/lv_font_msyh_16.c
    VERBATIM)
target_sources(${COMPONENT_LIB} PRIVATE "${page}")
target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
