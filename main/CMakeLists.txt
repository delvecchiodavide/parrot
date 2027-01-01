idf_component_register(
    SRCS main.c scene.c ear.c voice.c chat.c lcd.c audio.c power.c
    INCLUDE_DIRS .
    PRIV_REQUIRES esp_driver_spi esp_driver_i2s esp_driver_i2c esp_driver_gpio
                  esp_driver_ledc esp_driver_usb_serial_jtag esp_timer esp_hw_support esp_psram)
target_compile_options(${COMPONENT_LIB} PRIVATE -O3 -ffast-math -Wall -Wextra)
# idf.py -DTRACE=1 build: prints microphone measurements over USB (never the audio)
if(NOT TRACE)
    set(TRACE 0)
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE TRACE=${TRACE})
