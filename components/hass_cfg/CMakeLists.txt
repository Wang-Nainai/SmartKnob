idf_component_register(
    SRCS "hass_cfg.c"
    INCLUDE_DIRS "include"
    REQUIRES nvs_flash esp_timer esp_hw_support)
