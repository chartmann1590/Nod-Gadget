#pragma once

// Server address, Wi-Fi and bot ids are private: they live in nod_secrets.h,
// which is gitignored. Start from nod_secrets.example.h.
//
// The server URL is also stored in NVS once settings are saved, so changing
// it here does not affect an already-paired device.
#if !__has_include("nod_secrets.h")
#error "Copy main/nod_secrets.example.h to main/nod_secrets.h and fill it in"
#endif
#include "nod_secrets.h"
