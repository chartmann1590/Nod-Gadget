#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "ui.h"

// The phone app (app/). It connects over Bluetooth, shows and changes the
// gadget's settings, installs firmware, and can lend the gadget its internet:
// connections made to 127.0.0.1:BLE_TUNNEL_PORT come out of the phone and go
// to the Nod server. TLS still ends in the gadget, so the phone only carries
// encrypted bytes.
//
// A phone must be paired with the PIN on the gadget's screen, and new phones
// are only accepted while the gadget shows its phone or setup page.
#define BLE_TUNNEL_PORT 4311

void ble_start(void (*on_event)(const ui_event_t *evt));
void ble_allow_pairing(bool on);
bool ble_connected(void);  // a paired phone is here
bool ble_internet(void);
bool ble_near(void); // close enough to be better than Wi-Fi   // ... and lends its internet
int ble_phone_count(void); // paired phones
void ble_forget_phones(void);
