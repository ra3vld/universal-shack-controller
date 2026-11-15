idf_component_register(SRCS "app.cpp" "platform.cpp" "network.cpp" "wifi.cpp" "setup_network.cpp" INCLUDE_DIRS "."
    REQUIRES usc_core usc_ui jc4880p4 nvs_flash esp_timer esp_http_server esp_http_client app_update esp_netif esp_wifi esp_hosted mdns mqtt esp_adc esp_driver_uart esp_websocket_client)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
set_source_files_properties(app.cpp network.cpp wifi.cpp setup_network.cpp PROPERTIES
    COMPILE_OPTIONS "-Werror=frame-larger-than=4096;-fstack-usage")
