if(USC_HOST)
  set(sources
  src/application.cpp
  src/board_profile.cpp
  src/board_validation.cpp
  src/config.cpp
  src/devices.cpp
  src/drivers.cpp
  src/display.cpp
  src/digital.cpp
  src/pinout.cpp
  src/ha.cpp
  src/firmware.cpp
  src/inputs.cpp
  src/io.cpp
  src/layout.cpp
  src/local.cpp
  src/matrix.cpp
  src/remote.cpp
  src/runtime.cpp
  src/settings.cpp
  src/settings_rules.cpp
  src/setup.cpp
  src/setup_services.cpp
  src/usb_protocol.cpp
  src/types.cpp
  src/wifi.cpp
)
  add_library(usc_core STATIC ${sources})
  target_include_directories(usc_core PUBLIC include)
  find_package(OpenSSL REQUIRED COMPONENTS Crypto)
  target_link_libraries(usc_core PUBLIC arduinojson ldg_core rotator_core OpenSSL::Crypto)
  target_compile_features(usc_core PUBLIC cxx_std_20)
  target_compile_options(usc_core PRIVATE -Wall -Wextra -Werror)
else()
  file(GLOB sources src/*.cpp)
  idf_component_register(SRCS ${sources} INCLUDE_DIRS include REQUIRES arduinojson ldg_core rotator_core mbedtls)
  target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
  set_source_files_properties(src/application.cpp src/digital.cpp src/settings.cpp src/settings_rules.cpp src/devices.cpp src/firmware.cpp PROPERTIES
    COMPILE_OPTIONS "-Werror=frame-larger-than=4096;-fstack-usage")
endif()
