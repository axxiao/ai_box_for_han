/*
 * wifi_setup.h — first-boot provisioning via a captive portal.
 *
 * A 240x280 screen cannot host a usable QWERTY keyboard, and the v1 firmware
 * needed a serial cable to set the Wi-Fi credentials.  Instead:
 *   - if NVS holds no credentials, or the box cannot connect within the boot
 *     timeout, it raises an AP named "HanBox-Setup" with a captive portal;
 *   - Alex joins it from his phone and enters SSID + password;
 *   - the credentials are written to NVS and the box reboots into normal use.
 *
 * The parent menu's "WiFi setup" item re-enters portal mode.
 *
 * Implementation: the ESP32 Arduino core's built-in WebServer + DNSServer
 * (no third-party dependency — the platform is already pinned to
 * espressif32@8.0.0 in platformio.ini, which is the "pin").
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace wifi_setup {

/* True if NVS holds a stored SSID (the key net.cpp reads). */
bool credentialsStored();

/* Load the stored credentials (NUL-terminated; empty strings if none). */
void loadCredentials(char *ssid, size_t ssidLen, char *pass, size_t passLen);

/* Write credentials to NVS (the same namespace/keys net.cpp uses).
 * `host` is optional: pass NULL or "" to leave the stored server address alone. */
void saveCredentials(const char *ssid, const char *pass, const char *host);

/*
 * Blocking boot gate.  If credentials exist, try to associate for up to
 * `timeoutMs`; on success return true.  Otherwise (no credentials, or the
 * association failed) run the captive portal, which reboots the box on a
 * successful submission and therefore does not return on that path.
 * Returns false only if the portal could not be started.
 */
bool ensureConnectedOrPortal(uint32_t timeoutMs);

/* Run the captive portal to completion.  Blocks; reboots on success. */
void runPortal();

}  // namespace wifi_setup
