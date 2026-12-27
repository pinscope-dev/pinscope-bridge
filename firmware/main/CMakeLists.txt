# ESP-IDF 6 moved cJSON to the component registry (espressif/cjson, see idf_component.yml).
if(IDF_VERSION_MAJOR GREATER_EQUAL 6)
    set(JSON_REQ espressif__cjson)
else()
    set(JSON_REQ json)
endif()

idf_component_register(
    SRCS "main.c" "settings.c" "target.c" "net.c" "web.c" "led.c" "usbsetup.c"
    INCLUDE_DIRS "."
    EMBED_FILES "web/fonts/plex-sans-400.woff2" "web/fonts/plex-sans-600.woff2" "web/fonts/plex-mono-400.woff2"
    PRIV_REQUIRES esp_driver_uart esp_driver_gpio esp_driver_usb_serial_jtag esp_http_server
                  esp_wifi esp_event esp_netif nvs_flash esp_timer esp_app_format ${JSON_REQ} lwip
)

# The web page is stored gzipped (about a quarter of its size) and sent as is.
set(PAGE ${CMAKE_CURRENT_SOURCE_DIR}/web/index.html)
set(PAGE_GZ ${CMAKE_CURRENT_BINARY_DIR}/index.html.gz)
add_custom_command(
    OUTPUT ${PAGE_GZ}
    COMMAND ${python} -c "import gzip,sys; open(sys.argv[2],'wb').write(gzip.compress(open(sys.argv[1],'rb').read(),9,mtime=0))" ${PAGE} ${PAGE_GZ}
    DEPENDS ${PAGE}
    VERBATIM)
add_custom_target(bridge_page DEPENDS ${PAGE_GZ})
add_dependencies(${COMPONENT_LIB} bridge_page)
target_add_binary_data(${COMPONENT_LIB} ${PAGE_GZ} BINARY)
