include("${CMAKE_CURRENT_LIST_DIR}/../vendor/shack-libs/protocol/firmware/sources.cmake")
idf_component_register(SRCS ${SHACK_WIRE_SOURCES} "app.cpp" "platform.cpp" "network.cpp" "wifi.cpp" "setup_network.cpp" "usb_api.cpp" "remote_api.cpp" "legacy_network.cpp" "modbus.cpp" "bluetooth.cpp" "firmware.cpp" INCLUDE_DIRS "." "${SHACK_FIRMWARE_DIR}"
    REQUIRES arduinojson usc_core usc_ui jc4880p4 nvs_flash esp_timer esp_http_server esp_http_client app_update esp_netif esp_wifi esp_hosted mdns mqtt esp_adc esp_driver_uart esp_driver_usb_serial_jtag mbedtls esp_websocket_client)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
set_source_files_properties(app.cpp network.cpp wifi.cpp setup_network.cpp usb_api.cpp modbus.cpp bluetooth.cpp firmware.cpp PROPERTIES
    COMPILE_OPTIONS "-Werror=frame-larger-than=4096;-fstack-usage")
