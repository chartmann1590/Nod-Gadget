idf_component_register(
    SRCS
        "main.c"
        "board.c"
        "audio.c"
        "nod_api.c"
        "ui.c"
        "net.c"
        "ble.c"
        "assets/avatar_nod.c"
        "assets/avatar_pc_operator.c"
        "assets/avatar_homelab.c"
        "assets/avatar_church.c"
        "assets/avatar_calls.c"
        "assets/avatar_content.c"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "portal.html"
    REQUIRES esp_wifi esp_coex esp_http_client esp_http_server lwip nvs_flash json esp_netif esp_event
             bt app_update esp_app_format driver esp_lcd esp_timer mbedtls
)
