idf_component_register(
  SRCS main.cc ui.cc spectrum.cc radio.cc console.cc launcher.cc
  INCLUDE_DIRS "."
  REQUIRES mooncake-ui M5GFX esp_driver_ppa esp_driver_usb_serial_jtag esp_hw_support esp_timer
           esp_app_format mbedtls usb app_update esp_partition
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_20)
target_compile_options(${COMPONENT_LIB} PRIVATE -std=gnu++20 -Wall -Wextra -fno-exceptions -fno-rtti
                       -Wno-missing-field-initializers)
idf_component_get_property(m5gfx_dir M5GFX COMPONENT_DIR)
target_include_directories(${COMPONENT_LIB} SYSTEM PRIVATE "${m5gfx_dir}/src")
