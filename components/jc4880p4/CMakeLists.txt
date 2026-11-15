idf_component_register(SRCS "board_p4.c" INCLUDE_DIRS "."
    REQUIRES esp_lcd esp_driver_gpio esp_driver_i2c esp_driver_ledc esp_driver_ppa esp_mm esp_hw_support esp_lcd_touch_gt911)
