set(shared "${CMAKE_CURRENT_LIST_DIR}/../../vendor/shack-libs/rotator_core")
include("${shared}/sources.cmake")
set(core_sources upstream/control.cpp upstream/motion.cpp upstream/protocol.cpp
    upstream/input.cpp upstream/api.cpp upstream/live.cpp upstream/calibration.cpp upstream/hud.cpp
    ${SHACK_ROTATOR_PLANNER_SOURCES})
if(USC_HOST)
  add_library(rotator_core STATIC ${core_sources})
  target_include_directories(rotator_core PUBLIC upstream "${shared}/src")
  target_compile_features(rotator_core PUBLIC cxx_std_20)
else()
  list(APPEND core_sources upstream/modbus_serial.cpp)
  idf_component_register(SRCS ${core_sources} INCLUDE_DIRS upstream "${shared}/src"
      REQUIRES esp_driver_uart esp_driver_gpio esp_timer)
  target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
endif()
