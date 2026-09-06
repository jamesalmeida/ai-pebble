#pragma once

#define WIFI_SSID "your-wifi"
#define WIFI_PASSWORD "your-wifi-password"

// From the parent web app after "Add pebble". Shown once.
#define DEVICE_TOKEN "pb_paste_token_here"

// Convex HTTP site URL from web/.env.local NEXT_PUBLIC_CONVEX_SITE_URL
#define CONVEX_SITE_URL "https://YOUR_DEPLOYMENT.convex.site"

// Same value as Convex env FIRMWARE_HMAC_KEY. Signs the OTA manifest.
#define FIRMWARE_HMAC_KEY "change-me"
