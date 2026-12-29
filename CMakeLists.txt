# NowTree as a component of ESP-IDF. Arduino and PlatformIO do not use this file.
file(GLOB_RECURSE sources "${CMAKE_CURRENT_LIST_DIR}/src/*.cpp")

idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS src
    PRIV_REQUIRES esp_event esp_hw_support esp_netif esp_timer esp_wifi mbedtls nvs_flash)

# In a project that has Arduino as a component, Arduino manages the Wi-Fi. The
# library then uses it, see src/nowtree/platform/Esp32Wifi.h.
idf_component_optional_requires(PRIVATE arduino-esp32 espressif__arduino-esp32)
