/*
 * wifi_setup.cpp — captive portal provisioning (see wifi_setup.h).
 *
 * The portal is deliberately tiny: one HTML form, an AP with no password, and
 * a DNSServer that answers every hostname with the AP's IP so the phone's
 * "sign in to network" sheet pops automatically.  On submit we write the
 * credentials to NVS and reboot.
 */
#include "wifi_setup.h"

#include <DNSServer.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_task_wdt.h>

#include "config.h"

namespace wifi_setup {

static const char *AP_SSID = "HanBox-Setup";
static const char *K_SSID  = "ssid";   /* must match net.cpp */
static const char *K_PASS  = "pass";   /* must match net.cpp */
static const char *K_HOST  = "host";   /* must match net.cpp */

static const byte DNS_PORT = 53;

static WebServer s_server(80);
static DNSServer s_dns;

static bool s_submitted = false;
static char s_newSsid[64] = {0};
static char s_newPass[64] = {0};
static char s_newHost[64] = {0};

/* ------------------------------------------------------------------ *
 *  NVS                                                                *
 * ------------------------------------------------------------------ */
bool credentialsStored() {
  Preferences p;
  p.begin(CFG_NVS_NAMESPACE, true);   /* read-only */
  const bool has = p.isKey(K_SSID) && p.getString(K_SSID, "").length() > 0;
  p.end();
  return has;
}

void loadCredentials(char *ssid, size_t ssidLen, char *pass, size_t passLen) {
  Preferences p;
  p.begin(CFG_NVS_NAMESPACE, true);
  strlcpy(ssid, p.getString(K_SSID, "").c_str(), ssidLen);
  strlcpy(pass, p.getString(K_PASS, "").c_str(), passLen);
  p.end();
}

void saveCredentials(const char *ssid, const char *pass, const char *host) {
  Preferences p;
  p.begin(CFG_NVS_NAMESPACE, false);
  p.putString(K_SSID, ssid);
  p.putString(K_PASS, pass ? pass : "");
  /* Only overwrite the server address when one was actually supplied, so a
   * blank field falls back to CFG_DEF_SERVER_HOST rather than wiping it. */
  if (host && host[0]) p.putString(K_HOST, host);
  p.end();
  Serial.printf("[wifi] stored credentials for \"%s\"\n", ssid);
}

/* ------------------------------------------------------------------ *
 *  Portal page                                                        *
 * ------------------------------------------------------------------ */
static const char *PAGE_HEAD =
    "<!DOCTYPE html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Han's Box Setup</title><style>"
    "body{font-family:-apple-system,Segoe UI,Roboto,sans-serif;background:#0e1420;"
    "color:#e8eef6;margin:0;padding:28px 20px}"
    "h1{font-size:20px;margin:0 0 4px}p{color:#8b98a8;font-size:13px}"
    "label{display:block;margin:16px 0 4px;font-size:13px;color:#cfe9ff}"
    "input{width:100%;box-sizing:border-box;padding:12px;border-radius:10px;"
    "border:1px solid #2b3444;background:#141a26;color:#e8eef6;font-size:16px}"
    "button{margin-top:22px;width:100%;padding:14px;border:0;border-radius:10px;"
    "background:#60ceff;color:#0e1420;font-size:16px;font-weight:600}"
    "</style></head><body><h1>Han's AI Box</h1>"
    "<p>Connect the box to your Wi-Fi network.</p><form method='POST' action='/save'>";

static const char *PAGE_TAIL = "</form></body></html>";

static void handleRoot() {
  String html = PAGE_HEAD;
  html += "<label for='s'>Network name (SSID)</label>"
          "<input id='s' name='ssid' autocapitalize='none' autocorrect='off'>"
          "<label for='p'>Password</label>"
          "<input id='p' name='pass' type='password'>"
          /* The LAN address of the voice server. Editable here so a changed
           * DHCP lease does not mean reflashing the firmware. */
          "<label for='h'>Server address (optional)</label>"
          "<input id='h' name='host' autocapitalize='none' autocorrect='off'"
          " placeholder='" CFG_DEF_SERVER_HOST "'>"
          "<button type='submit'>Save &amp; restart</button>";
  html += PAGE_TAIL;
  s_server.send(200, "text/html", html);
}

static void handleSave() {
  if (s_server.hasArg("ssid")) {
    strlcpy(s_newSsid, s_server.arg("ssid").c_str(), sizeof(s_newSsid));
    strlcpy(s_newPass, s_server.hasArg("pass") ? s_server.arg("pass").c_str() : "",
            sizeof(s_newPass));
    strlcpy(s_newHost, s_server.hasArg("host") ? s_server.arg("host").c_str() : "",
            sizeof(s_newHost));
    s_submitted = (s_newSsid[0] != '\0');
  }
  s_server.send(200, "text/html",
                String(PAGE_HEAD) +
                    "<p>Saving… the box will restart and join your network.</p>" +
                    PAGE_TAIL);
}

/* ------------------------------------------------------------------ *
 *  Portal loop                                                        *
 * ------------------------------------------------------------------ */
void runPortal() {
  Serial.println("[wifi] starting captive portal AP \"HanBox-Setup\"");

  WiFi.persistent(false);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID);                 /* open AP: no password */
  const IPAddress apIP = WiFi.softAPIP();
  Serial.printf("[wifi] portal at http://%s/\n", apIP.toString().c_str());

  /* Answer every DNS query with the AP IP so the phone auto-opens the sheet. */
  s_dns.start(DNS_PORT, "*", apIP);

  s_server.on("/", HTTP_GET, handleRoot);
  s_server.on("/save", HTTP_POST, handleSave);
  s_server.onNotFound(handleRoot);      /* any path shows the form */
  s_server.begin();

  for (;;) {
    s_dns.processNextRequest();
    s_server.handleClient();

    if (s_submitted) {
      saveCredentials(s_newSsid, s_newPass, s_newHost);
      s_server.send(200, "text/html",
                    String(PAGE_HEAD) +
                        "<p>Saved. Restarting…</p>" + PAGE_TAIL);
      delay(400);
      Serial.println("[wifi] rebooting into normal operation");
      ESP.restart();
    }

    /* loopTask is subscribed to the task watchdog, and this loop runs for as
     * long as it takes the user to type credentials into a phone - minutes.
     * Without this feed the box reboots itself after 10 s, which made the
     * portal impossible to use. */
    esp_task_wdt_reset();
    delay(2);
  }
}

bool ensureConnectedOrPortal(uint32_t timeoutMs) {
  if (!credentialsStored()) {
    runPortal();          /* does not return */
    return false;
  }

  char ssid[64], pass[64];
  loadCredentials(ssid, sizeof(ssid), pass, sizeof(pass));

  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, pass);

  const uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if ((uint32_t)(millis() - t0) >= timeoutMs) {
      Serial.printf("[wifi] could not join \"%s\" in %lu ms -> portal\n",
                    ssid, (unsigned long)timeoutMs);
      runPortal();        /* does not return */
      return false;
    }
    esp_task_wdt_reset();   /* this wait can run up to timeoutMs */
    delay(100);
  }

  Serial.printf("[wifi] joined \"%s\", ip=%s\n", ssid,
                WiFi.localIP().toString().c_str());
  return true;
}

}  // namespace wifi_setup
