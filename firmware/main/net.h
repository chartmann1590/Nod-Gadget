#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "cJSON.h"
#include "ui.h"

// Wi-Fi with several remembered networks (home, phone hotspot, ...): it joins
// the strongest one in range and moves to another when that one is lost.
// Also the setup page the gadget serves from its own temporary network.
#define NET_MAX 6

void net_start(void (*on_event)(const ui_event_t *evt));
bool net_connected(void);
// Around every request: with the screen off, Wi-Fi otherwise dozes and loses packets.
void net_nap(bool on); // Wi-Fi off until the next request, while the screen is off
bool net_hurry(void); // a request over Wi-Fi with the screen off: Bluetooth should keep quiet
void net_unreachable(void); // connected, but nothing gets through
void net_hold(bool on);
int net_rssi(void);
void net_ip(char *out, size_t len);
void net_ssid(char *out, size_t len); // network in use, "" when none
int net_saved_count(void);
void net_add(const char *ssid, const char *password); // join it; remembered once it works

// Setup page at http://192.168.4.1 on a network named and keyed at random.
void net_setup_start(char name[33], char password[16]);
void net_setup_stop(void);
bool net_setup_active(void);
void net_setup_message(const char *text); // shown on the page and in the app

// What the setup page and the phone app show and ask for.
cJSON *net_state(void);
bool net_action(const cJSON *json);
