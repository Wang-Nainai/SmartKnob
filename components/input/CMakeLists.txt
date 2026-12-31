idf_component_register(
    SRCS "input.c"
    INCLUDE_DIRS include
    REQUIRES motor esp_timer
    PRIV_REQUIRES esp_driver_gpio)
