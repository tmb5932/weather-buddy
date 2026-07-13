#include "cap_portal.h"
#include "nvs_storage.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"

#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "esp_idf_version.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

static const char *TAG = "captive_portal";

// Event group bit set when form is submitted successfully
#define PORTAL_DONE_BIT BIT0
#define COORD_FIELD_MAX_LEN 32
#define DNS_PORT 53
#define DNS_PACKET_MAX_LEN 512
#define DNS_TASK_STACK_SIZE 4096
#define DNS_TASK_PRIORITY 4
#define PORTAL_IP_ADDR ESP_IP4TOADDR(192, 168, 4, 1)
static EventGroupHandle_t s_portal_event_group;

// Shared value written by the POST handler, read by captive_portal_run()
static location_coords_t s_submitted_coords;
static wifi_credentials_t s_submitted_wifi;
static bool s_coords_submitted;

static TaskHandle_t s_dns_task_handle = NULL;
static int s_dns_sock = -1;
static volatile bool s_dns_server_running = false;

// ---------------------------------------------------------------------------
// HTML page — inline, no file system needed
// ---------------------------------------------------------------------------
static const char *HTML_PAGE =
    "<!DOCTYPE html>"
    "<html lang='en'>"
    "<head>"
    "<meta charset='UTF-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Device Setup</title>"
    "<style>"
    "  *{box-sizing:border-box;margin:0;padding:0}"
    "  html{color-scheme:dark}"
    "  body{font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',system-ui,sans-serif;"
    "       min-height:100vh;padding:1rem;display:flex;align-items:center;"
    "       justify-content:center;background:#0b1017;color:#eef5ff}"
    "  body:before{content:'';position:fixed;inset:0;background:"
    "       radial-gradient(circle at 20% 0%,rgba(40,120,170,.28),transparent 32%),"
    "       linear-gradient(145deg,#071018 0%,#121722 55%,#1b1a13 100%);z-index:-1}"
    "  .card{width:100%;max-width:420px;border:1px solid rgba(255,255,255,.12);"
    "        border-radius:10px;padding:1.4rem;background:rgba(12,18,27,.88);"
    "        box-shadow:0 18px 48px rgba(0,0,0,.42)}"
    "  .badge{display:inline-flex;align-items:center;gap:.45rem;margin-bottom:1rem;"
    "         padding:.35rem .55rem;border-radius:999px;background:rgba(125,211,252,.12);"
    "         color:#a6e4ff;font-size:.78rem;font-weight:700;letter-spacing:.04em;"
    "         text-transform:uppercase}"
    "  h1{font-size:1.55rem;line-height:1.15;margin-bottom:.45rem;color:#fff}"
    "  p{font-size:.92rem;line-height:1.45;color:#aebacc;margin-bottom:1.35rem}"
    "  label{font-size:.82rem;font-weight:700;color:#d9e6f7;display:block;"
    "        margin-bottom:.4rem}"
    "  .section{margin-top:1rem}"
    "  .section:first-of-type{margin-top:0}"
    "  .section-title{font-size:.76rem;font-weight:800;color:#7dd3fc;"
    "                 text-transform:uppercase;letter-spacing:.06em;margin-bottom:.7rem}"
    "  input{width:100%;padding:.78rem .85rem;border:1px solid rgba(174,186,204,.3);"
    "        border-radius:8px;font-size:1rem;outline:none;color:#fff;background:#111a25;"
    "        transition:border-color .18s,box-shadow .18s;margin-bottom:1rem}"
    "  input[type=number]{appearance:textfield;"
    "                     border:1px solid rgba(174,186,204,.3);border-radius:8px;"
    "                     font-size:1rem;outline:none;color:#fff;background:#111a25;"
    "                     transition:border-color .18s,box-shadow .18s;margin-bottom:1rem}"
    "  input::placeholder{color:#66758a}"
    "  input:focus{border-color:#70d6ff;box-shadow:0 0 0 3px rgba(112,214,255,.14)}"
    "  button{margin-top:.25rem;width:100%;padding:.86rem;background:#7dd3fc;"
    "         color:#071018;border:none;border-radius:8px;font-size:1rem;"
    "         font-weight:800;cursor:pointer;transition:transform .16s,background .16s}"
    "  button:active{transform:translateY(1px)}"
    "  button:hover{background:#a6e4ff}"
    "</style>"
    "</head>"
    "<body>"
    "<div class='card'>"
    "  <div class='badge'>Weather Buddy</div>"
    "  <h1>Set Your Forecast Location</h1>"
    "  <p>Connect this device to WiFi and choose the coordinates it should use for weather updates.</p>"
    "  <form method='POST' action='/save'>"
    "    <div class='section'>"
    "      <div class='section-title'>WiFi Network</div>"
    "      <label for='ssid'>SSID</label>"
    "      <input type='text' id='ssid' name='ssid'"
    "             placeholder='Network name' maxlength='32' required>"
    "      <label for='pass'>Password</label>"
    "      <input type='password' id='pass' name='pass'"
    "             placeholder='Leave blank for open WiFi' maxlength='63'>"
    "    </div>"
    "    <div class='section'>"
    "      <div class='section-title'>Forecast Location</div>"
    "    <label for='lat'>Latitude</label>"
    "    <input type='number' id='lat' name='lat'"
    "           placeholder='e.g. 40.7128' min='-90' max='90' step='any'"
    "           required autofocus>"
    "    <label for='lon'>Longitude</label>"
    "    <input type='number' id='lon' name='lon'"
    "           placeholder='e.g. -74.0060' min='-180' max='180' step='any'"
    "           required>"
    "    </div>"
    "    <button type='submit'>Save &amp; Continue</button>"
    "  </form>"
    "</div>"
    "</body>"
    "</html>";

static const char *HTML_SUCCESS =
    "<!DOCTYPE html>"
    "<html lang='en'>"
    "<head><meta charset='UTF-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Saved</title>"
    "<style>"
    "  *{box-sizing:border-box;margin:0;padding:0}"
    "  html{color-scheme:dark}"
    "  body{font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',system-ui,sans-serif;"
    "       min-height:100vh;text-align:center;padding:1rem;display:flex;"
    "       align-items:center;justify-content:center;background:#0b1017;color:#eef5ff}"
    "  body:before{content:'';position:fixed;inset:0;background:"
    "       radial-gradient(circle at 50% 0%,rgba(74,222,128,.2),transparent 34%),"
    "       linear-gradient(145deg,#071018 0%,#121722 55%,#142016 100%);z-index:-1}"
    "  .card{width:100%;max-width:380px;border:1px solid rgba(255,255,255,.12);"
    "        border-radius:10px;padding:1.6rem;background:rgba(12,18,27,.88);"
    "        box-shadow:0 18px 48px rgba(0,0,0,.42)}"
    "  .check{width:48px;height:48px;margin:0 auto 1rem;border-radius:50%;"
    "         display:flex;align-items:center;justify-content:center;background:#86efac;"
    "         color:#052e16;font-size:1.5rem;font-weight:900}"
    "  h1{color:#fff;font-size:1.45rem;margin-bottom:.5rem}"
    "  p{color:#aebacc;font-size:.95rem;line-height:1.45}"
    "  .muted{margin-top:.8rem;font-size:.8rem;color:#6f8096}"
    "</style>"
    "</head>"
    "<body>"
    "<div class='card'>"
    "  <div class='check'>&#10003;</div>"
    "  <h1>Location Saved</h1>"
    "  <p>Setup saved. The device will now connect and start sending requests.</p>"
    "  <p class='muted'>You can close this page.</p>"
    "</div>"
    "</body>"
    "</html>";

// ---------------------------------------------------------------------------
// URL-decode helper (handles %XX and + → space)
// ---------------------------------------------------------------------------
static void url_decode(const char *src, char *dst, size_t dst_len)
{
    size_t i = 0;
    while (*src && i < dst_len - 1) {
        if (*src == '%' && src[1] && src[2]) {
            char hex[3] = {src[1], src[2], '\0'};
            dst[i++] = (char)strtol(hex, NULL, 16);
            src += 3;
        } else if (*src == '+') {
            dst[i++] = ' ';
            src++;
        } else {
            dst[i++] = *src++;
        }
    }
    dst[i] = '\0';
}

static bool form_get_decoded_field(char *body, const char *name, char *out, size_t out_len)
{
    char pattern[COORD_FIELD_MAX_LEN];
    snprintf(pattern, sizeof(pattern), "%s=", name);

    char *val = strstr(body, pattern);
    if (!val) {
        return false;
    }
    val += strlen(pattern);

    char *amp = strchr(val, '&');
    if (amp) *amp = '\0';

    url_decode(val, out, out_len);

    if (amp) *amp = '&';
    return true;
}

static bool parse_coord(const char *text, double min, double max, double *out_value)
{
    char *end = NULL;
    double value = strtod(text, &end);

    if (end == text || *end != '\0' || value != value || value < min || value > max) {
        return false;
    }

    *out_value = value;
    return true;
}

// ---------------------------------------------------------------------------
// DNS captive portal helper — resolve every hostname to 192.168.4.1
// ---------------------------------------------------------------------------
static int build_dns_response(const uint8_t *query, int query_len, uint8_t *response, int response_len)
{
    if (query_len < 12 || response_len < query_len + 16) {
        return 0;
    }

    uint16_t qdcount = ((uint16_t)query[4] << 8) | query[5];
    if (qdcount == 0) {
        return 0;
    }

    int qname_end = 12;
    while (qname_end < query_len && query[qname_end] != 0) {
        uint8_t label_len = query[qname_end];
        if ((label_len & 0xC0) != 0 || label_len > 63) {
            return 0;
        }
        qname_end += label_len + 1;
    }

    int question_end = qname_end + 5; // zero byte + QTYPE + QCLASS
    if (qname_end >= query_len || question_end > query_len) {
        return 0;
    }

    uint16_t qtype = ((uint16_t)query[qname_end + 1] << 8) | query[qname_end + 2];
    bool answer_with_a_record = (qtype == 1 || qtype == 255); // A or ANY

    memcpy(response, query, question_end);
    response[2] = 0x81; // response, recursion desired
    response[3] = 0x80; // recursion available, no error
    response[6] = 0x00;
    response[7] = answer_with_a_record ? 0x01 : 0x00;
    response[8] = 0x00;
    response[9] = 0x00;
    response[10] = 0x00;
    response[11] = 0x00;

    if (!answer_with_a_record) {
        return question_end;
    }

    uint8_t *answer = response + question_end;
    answer[0] = 0xC0; // pointer to QNAME at offset 12
    answer[1] = 0x0C;
    answer[2] = 0x00; // TYPE A
    answer[3] = 0x01;
    answer[4] = 0x00; // CLASS IN
    answer[5] = 0x01;
    answer[6] = 0x00; // TTL 60 seconds
    answer[7] = 0x00;
    answer[8] = 0x00;
    answer[9] = 0x3C;
    answer[10] = 0x00; // RDLENGTH 4
    answer[11] = 0x04;
    answer[12] = 192;
    answer[13] = 168;
    answer[14] = 4;
    answer[15] = 1;

    return question_end + 16;
}

static void dns_server_task(void *arg)
{
    uint8_t query[DNS_PACKET_MAX_LEN];
    uint8_t response[DNS_PACKET_MAX_LEN];
    struct sockaddr_in server_addr = {
        .sin_family = AF_INET,
        .sin_port = htons(DNS_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };

    s_dns_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (s_dns_sock < 0) {
        ESP_LOGE(TAG, "Failed to create DNS socket.");
        s_dns_task_handle = NULL;
        vTaskDelete(NULL);
        return;
    }

    int reuse = 1;
    setsockopt(s_dns_sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    if (bind(s_dns_sock, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        ESP_LOGE(TAG, "Failed to bind DNS socket.");
        close(s_dns_sock);
        s_dns_sock = -1;
        s_dns_task_handle = NULL;
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "DNS captive portal responder started.");

    while (s_dns_server_running) {
        struct sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);
        int len = recvfrom(s_dns_sock, query, sizeof(query), 0,
                           (struct sockaddr *)&client_addr, &client_len);
        if (len <= 0) {
            continue;
        }

        int response_size = build_dns_response(query, len, response, sizeof(response));
        if (response_size > 0) {
            sendto(s_dns_sock, response, response_size, 0,
                   (struct sockaddr *)&client_addr, client_len);
        }
    }

    if (s_dns_sock >= 0) {
        close(s_dns_sock);
        s_dns_sock = -1;
    }
    s_dns_task_handle = NULL;
    vTaskDelete(NULL);
}

static void start_dns_server(void)
{
    s_dns_server_running = true;
    xTaskCreate(dns_server_task, "dns_server", DNS_TASK_STACK_SIZE, NULL,
                DNS_TASK_PRIORITY, &s_dns_task_handle);
}

static void stop_dns_server(void)
{
    s_dns_server_running = false;
    if (s_dns_sock >= 0) {
        shutdown(s_dns_sock, SHUT_RDWR);
        close(s_dns_sock);
        s_dns_sock = -1;
    }
    vTaskDelay(pdMS_TO_TICKS(50));
}

// ---------------------------------------------------------------------------
// HTTP handlers
// ---------------------------------------------------------------------------

// GET / — serve the form (and any path, so iOS/Android trigger the portal)
static esp_err_t handler_root(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, HTML_PAGE, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

// POST /save — parse body, save coordinates, signal done
static esp_err_t handler_save(httpd_req_t *req)
{
    char body[512] = {0};
    int ret = httpd_req_recv(req, body, sizeof(body) - 1);
    if (ret <= 0) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    body[ret] = '\0';

    char lat_text[COORD_FIELD_MAX_LEN] = {0};
    char lon_text[COORD_FIELD_MAX_LEN] = {0};

    if (!form_get_decoded_field(body, "lat", lat_text, sizeof(lat_text)) ||
        !form_get_decoded_field(body, "lon", lon_text, sizeof(lon_text))) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing coordinate field");
        return ESP_FAIL;
    }

    location_coords_t coords = {0};
    if (!parse_coord(lat_text, -90.0, 90.0, &coords.latitude) ||
        !parse_coord(lon_text, -180.0, 180.0, &coords.longitude)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid coordinates");
        return ESP_FAIL;
    }

    s_submitted_coords = coords;
    memset(&s_submitted_wifi, 0, sizeof(s_submitted_wifi));
    char ssid[WIFI_SSID_MAX_LEN + 1] = {0};
    char password[WIFI_PASS_MAX_LEN + 1] = {0};

    if (!form_get_decoded_field(body, "ssid", ssid, sizeof(ssid)) || ssid[0] == '\0') {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing WiFi SSID");
        return ESP_FAIL;
    }
    form_get_decoded_field(body, "pass", password, sizeof(password));
    if (password[0] != '\0' && strlen(password) < 8) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            "WiFi password must be at least 8 characters, or blank for open WiFi");
        return ESP_FAIL;
    }
    snprintf(s_submitted_wifi.ssid, sizeof(s_submitted_wifi.ssid), "%s", ssid);
    snprintf(s_submitted_wifi.password, sizeof(s_submitted_wifi.password), "%s", password);
    s_coords_submitted = true;

    ESP_LOGI(TAG, "Received coordinates: %.6f, %.6f",
             s_submitted_coords.latitude, s_submitted_coords.longitude);
    ESP_LOGI(TAG, "Received WiFi SSID: \"%s\"", s_submitted_wifi.ssid);

    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, HTML_SUCCESS, HTTPD_RESP_USE_STRLEN);

    // Signal main task — small delay lets the response reach the browser first
    vTaskDelay(pdMS_TO_TICKS(300));
    xEventGroupSetBits(s_portal_event_group, PORTAL_DONE_BIT);
    return ESP_OK;
}

// Catch-all redirect — makes iOS/Android show the "sign in" popup
static esp_err_t handler_redirect(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

// ---------------------------------------------------------------------------
// SoftAP helpers
// ---------------------------------------------------------------------------
static esp_netif_t *s_ap_netif = NULL;

static void start_softap(void)
{
    s_ap_netif = esp_netif_create_default_wifi_ap();

    esp_err_t err = esp_netif_dhcps_stop(s_ap_netif);
    if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
        ESP_LOGW(TAG, "Could not stop DHCP server before configuring captive portal options: %s",
                 esp_err_to_name(err));
    }

    esp_netif_dns_info_t dns_info = {
        .ip = {
            .type = ESP_IPADDR_TYPE_V4,
            .u_addr.ip4.addr = PORTAL_IP_ADDR,
        },
    };
    ESP_ERROR_CHECK(esp_netif_set_dns_info(s_ap_netif, ESP_NETIF_DNS_MAIN, &dns_info));

    uint8_t offer_dns = 1;
    ESP_ERROR_CHECK(esp_netif_dhcps_option(s_ap_netif, ESP_NETIF_OP_SET,
                                           ESP_NETIF_DOMAIN_NAME_SERVER,
                                           &offer_dns, sizeof(offer_dns)));

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)
    static const char portal_uri[] = "http://192.168.4.1/";
    ESP_ERROR_CHECK(esp_netif_dhcps_option(s_ap_netif, ESP_NETIF_OP_SET,
                                           ESP_NETIF_CAPTIVEPORTAL_URI,
                                           (void *)portal_uri, strlen(portal_uri)));
#endif
    err = esp_netif_dhcps_start(s_ap_netif);
    if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED) {
        ESP_ERROR_CHECK(err);
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    wifi_config_t ap_config = {
        .ap = {
            .ssid            = CONFIG_PORTAL_AP_SSID,
            .ssid_len        = strlen(CONFIG_PORTAL_AP_SSID),
            .password        = CONFIG_PORTAL_AP_PASS,
            .max_connection  = 4,
            .authmode        = (strlen(CONFIG_PORTAL_AP_PASS) == 0)
                                   ? WIFI_AUTH_OPEN
                                   : WIFI_AUTH_WPA2_PSK,
        },
    };

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "SoftAP started. SSID: \"%s\"  IP: 192.168.4.1",
             CONFIG_PORTAL_AP_SSID);
}

static void stop_softap(void)
{
    esp_wifi_stop();
    esp_wifi_deinit();
    if (s_ap_netif) {
        esp_netif_destroy(s_ap_netif);
        s_ap_netif = NULL;
    }
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
bool captive_portal_run(location_coords_t *out_coords, wifi_credentials_t *out_wifi)
{
    s_portal_event_group = xEventGroupCreate();
    memset(&s_submitted_coords, 0, sizeof(s_submitted_coords));
    memset(&s_submitted_wifi, 0, sizeof(s_submitted_wifi));
    s_coords_submitted = false;

    start_softap();
    start_dns_server();

    // Start HTTP server
    httpd_handle_t server = NULL;
    httpd_config_t config  = HTTPD_DEFAULT_CONFIG();
    config.uri_match_fn    = httpd_uri_match_wildcard; // needed for catch-all
    config.max_uri_handlers = 8;

    ESP_ERROR_CHECK(httpd_start(&server, &config));

    httpd_uri_t uri_root = {
        .uri      = "/",
        .method   = HTTP_GET,
        .handler  = handler_root,
    };
    httpd_uri_t uri_save = {
        .uri      = "/save",
        .method   = HTTP_POST,
        .handler  = handler_save,
    };
    // Wildcard catch-all for captive portal redirect
    httpd_uri_t uri_catch = {
        .uri      = "/*",
        .method   = HTTP_GET,
        .handler  = handler_redirect,
    };

    httpd_register_uri_handler(server, &uri_root);
    httpd_register_uri_handler(server, &uri_save);
    httpd_register_uri_handler(server, &uri_catch);

    ESP_LOGI(TAG, "Portal ready — connect to WiFi \"%s\" and open http://192.168.4.1",
             CONFIG_PORTAL_AP_SSID);

    // Block until form submitted (no timeout — stays up until user acts)
    xEventGroupWaitBits(s_portal_event_group, PORTAL_DONE_BIT,
                        pdFALSE, pdTRUE, portMAX_DELAY);

    // Tear down
    httpd_stop(server);
    stop_dns_server();
    stop_softap();
    vEventGroupDelete(s_portal_event_group);

    if (s_coords_submitted) {
        *out_coords = s_submitted_coords;
        *out_wifi = s_submitted_wifi;
        return true;
    }
    return false;
}
