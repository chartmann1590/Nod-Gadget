idf_component_register(
    SRCS
        "main.c"
        "board.c"
        "audio.c"
        "nod_api.c"
        "ui.c"
        "assets/avatar_nod.c"
        "assets/avatar_pc_operator.c"
        "assets/avatar_homelab.c"
        "assets/avatar_church.c"
        "assets/avatar_calls.c"
        "assets/avatar_content.c"
    INCLUDE_DIRS "."
    REQUIRES esp_wifi esp_http_client nvs_flash json esp_netif esp_event
             driver esp_lcd esp_timer spiffs mbedtls
)
