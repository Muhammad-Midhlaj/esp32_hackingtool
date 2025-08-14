/*
Copyright (c) 2023 kl0ibi

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
 */
#include <stdio.h>
#include "htool_api.h"
#include "htool_wifi.h"
#include "htool_display.h"
#include <esp_event.h>
#include <esp_log.h>
#include "htool_pn532_spi.h"
#include "htool_uart.h"
#include "htool_ble.h"
#include "esp_http_server.h"
#include <string.h>
#include <stdlib.h>


#define MAX_COMMAND_LENGTH 50

#define TAG "htool_api"

static bool beacon_spammer_running = false;
static bool deauther_running = false;
static bool cp_is_running = false;
static bool evil_twin_is_running = false;


bool htool_api_ble_adv_running() {
    return htool_ble_adv_running();
}


void htool_api_ble_stop_adv() {
    htool_ble_stop_adv();
}


void htool_api_ble_start_adv() {
    htool_ble_start_adv();
}


void htool_api_set_ble_adv(uint8_t i) {
    htool_ble_set_adv_data(i);
}


uint8_t htool_api_ble_deinit() {
    return htool_ble_deinit();
}


uint8_t htool_api_ble_init() {
    return htool_ble_init();
}


bool htool_api_is_beacon_spammer_running() {
    return beacon_spammer_running;
}

bool htool_api_is_deauther_running() {
    return deauther_running;
}

bool htool_api_is_captive_portal_running() {
    return cp_is_running;
}

bool htool_api_is_evil_twin_running() {
    return evil_twin_is_running;
}

void htool_api_send_deauth_frame(uint8_t index, bool is_station) {
    htool_wifi_send_deauth_frame(index, is_station);
}

void htool_api_send_disassociate_frame(uint8_t index, bool is_station) {
    htool_wifi_send_disassociate_frame(index, is_station);
}

void htool_api_start_beacon_spammer(uint8_t beacon_index) {
    beacon_spammer_running = true;
    beacon_task_args.beacon_index = beacon_index;
    htool_wifi_start_beacon_spammer();
}

void htool_api_stop_beacon_spammer() {
    beacon_spammer_running = false;
}

void htool_api_start_deauther() {
    deauther_running = true;
    htool_wifi_start_deauth();
}

void htool_api_stop_deauther() {
    deauther_running = false;
}

void htool_api_start_captive_portal(uint8_t cp_index) {
    cp_is_running = true;
    captive_portal_task_args.is_evil_twin = false;
    captive_portal_task_args.cp_index = cp_index;
    htool_wifi_captive_portal_start();
}

void htool_api_stop_captive_portal() {
    if (cp_is_running) {
        cp_is_running = false; htool_wifi_captive_portal_stop();
    }
}

void htool_api_start_evil_twin(uint8_t ssid_index, uint8_t cp_index) {
    evil_twin_is_running = true;
    esp_wifi_scan_stop();
    vTaskDelay(pdMS_TO_TICKS(100));
    //start captive portal with specific ssid and router webpage to get credentials
    captive_portal_task_args.is_evil_twin = true;
    captive_portal_task_args.ssid_index = ssid_index;
    captive_portal_task_args.cp_index = cp_index;
    htool_wifi_captive_portal_start();
}

void htool_api_stop_evil_twin() {
    if (evil_twin_is_running) {
        evil_twin_is_running = false; //TODO: add handling
        htool_wifi_captive_portal_stop();
    }
}

void htool_api_start_active_scan() {
    htool_wifi_start_active_scan();
}

void htool_api_start_passive_scan() {
    htool_wifi_start_passive_scan();
}

bool htool_api_is_wifi_connected() {
    return htool_wifi_is_wifi_connected();
}

uint8_t htool_api_connect_to_wifi() {
    return htool_wifi_connect();
}

void htool_api_setup_station(uint8_t ssid_index, char *password) {
    htool_wifi_setup_station(ssid_index, password);
}

void htool_api_init () {
    esp_log_level_set("wifi", 4);
    if (htool_wifi_init() != HTOOL_OK) {
        ESP_LOGE(TAG, "Error at init HTool_Wifi!");
        abort();
    }
    htool_display_init();
    htool_uart_cli_init();
}

void htool_api_start() {
    htool_wifi_start();
    htool_display_start();
    htool_uart_cli_start();
    // start control web server on port 8080
    start_control_httpd();
    //Debug
    //htool_pn532_spi_init(27, 26, 25, 33);
    //htool_pn532_spi_start();
}

// =====================
// Minimal HTTP control server (port 8080)
// =====================

static httpd_handle_t control_httpd = NULL;

static esp_err_t resp_json(httpd_req_t *req, const char *json) {
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, json);
}

static int query_get_int(httpd_req_t *req, const char *key, int def_value) {
    int value = def_value;
    size_t buf_len = httpd_req_get_url_query_len(req) + 1;
    if (buf_len > 1) {
        char *buf = malloc(buf_len);
        if (buf && httpd_req_get_url_query_str(req, buf, buf_len) == ESP_OK) {
            char val[16];
            if (httpd_query_key_value(buf, key, val, sizeof(val)) == ESP_OK) {
                value = atoi(val);
            }
        }
        if (buf) free(buf);
    }
    return value;
}

static esp_err_t handle_status(httpd_req_t *req) {
    char json[256];
    snprintf(json, sizeof(json),
             "{\"beacon\":%s,\"deauth\":%s,\"cp\":%s,\"evil_twin\":%s,\"wifi_connected\":%s}",
             htool_api_is_beacon_spammer_running() ? "true" : "false",
             htool_api_is_deauther_running() ? "true" : "false",
             htool_api_is_captive_portal_running() ? "true" : "false",
             htool_api_is_evil_twin_running() ? "true" : "false",
             htool_api_is_wifi_connected() ? "true" : "false");
    return resp_json(req, json);
}

static esp_err_t handle_beacon_start(httpd_req_t *req) {
    int mode = query_get_int(req, "mode", 0);
    htool_api_start_beacon_spammer((uint8_t)mode);
    return resp_json(req, "{\"ok\":true}");
}

static esp_err_t handle_beacon_stop(httpd_req_t *req) {
    htool_api_stop_beacon_spammer();
    return resp_json(req, "{\"ok\":true}");
}

static esp_err_t handle_deauth_start(httpd_req_t *req) {
    htool_api_start_deauther();
    return resp_json(req, "{\"ok\":true}");
}

static esp_err_t handle_deauth_stop(httpd_req_t *req) {
    htool_api_stop_deauther();
    return resp_json(req, "{\"ok\":true}");
}

static esp_err_t handle_cp_start(httpd_req_t *req) {
    int template_index = query_get_int(req, "template", 0);
    htool_api_start_captive_portal((uint8_t)template_index);
    return resp_json(req, "{\"ok\":true}");
}

static esp_err_t handle_cp_stop(httpd_req_t *req) {
    htool_api_stop_captive_portal();
    return resp_json(req, "{\"ok\":true}");
}

static esp_err_t handle_evil_start(httpd_req_t *req) {
    int ssid_index = query_get_int(req, "ssid_index", 0);
    int template_index = query_get_int(req, "template", 0);
    htool_api_start_evil_twin((uint8_t)ssid_index, (uint8_t)template_index);
    return resp_json(req, "{\"ok\":true}");
}

static esp_err_t handle_evil_stop(httpd_req_t *req) {
    htool_api_stop_evil_twin();
    return resp_json(req, "{\"ok\":true}");
}

static esp_err_t handle_creds(httpd_req_t *req) {
    const char *user = htool_wifi_get_user_cred();
    const char *pw = htool_wifi_get_pw_cred();
    char json[256];
    snprintf(json, sizeof(json), "{\"user\":\"%s\",\"pass\":\"%s\"}", user ? user : "", pw ? pw : "");
    return resp_json(req, json);
}

static esp_err_t handle_root(httpd_req_t *req) {
    const char *msg =
            "ESP32 HackingTool Control Server\n"
            "GET /api/status\n"
            "GET /api/beacon/start?mode=0..3\n"
            "GET /api/beacon/stop\n"
            "GET /api/deauth/start\n"
            "GET /api/deauth/stop\n"
            "GET /api/cp/start?template=0..3\n"
            "GET /api/cp/stop\n"
            "GET /api/evil_twin/start?ssid_index=N&template=M\n"
            "GET /api/evil_twin/stop\n"
            "GET /api/creds\n";
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, msg);
}

static void start_control_httpd(void) {
    if (control_httpd) return;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 8080;
    config.ctrl_port = 8081;
    config.max_open_sockets = 4;
    if (httpd_start(&control_httpd, &config) == ESP_OK) {
        httpd_uri_t root = { .uri = "/", .method = HTTP_GET, .handler = handle_root };
        httpd_uri_t st = { .uri = "/api/status", .method = HTTP_GET, .handler = handle_status };
        httpd_uri_t bstart = { .uri = "/api/beacon/start", .method = HTTP_GET, .handler = handle_beacon_start };
        httpd_uri_t bstop = { .uri = "/api/beacon/stop", .method = HTTP_GET, .handler = handle_beacon_stop };
        httpd_uri_t dstart = { .uri = "/api/deauth/start", .method = HTTP_GET, .handler = handle_deauth_start };
        httpd_uri_t dstop = { .uri = "/api/deauth/stop", .method = HTTP_GET, .handler = handle_deauth_stop };
        httpd_uri_t cpstart = { .uri = "/api/cp/start", .method = HTTP_GET, .handler = handle_cp_start };
        httpd_uri_t cpstop = { .uri = "/api/cp/stop", .method = HTTP_GET, .handler = handle_cp_stop };
        httpd_uri_t estart = { .uri = "/api/evil_twin/start", .method = HTTP_GET, .handler = handle_evil_start };
        httpd_uri_t estop = { .uri = "/api/evil_twin/stop", .method = HTTP_GET, .handler = handle_evil_stop };
        httpd_uri_t creds = { .uri = "/api/creds", .method = HTTP_GET, .handler = handle_creds };

        httpd_register_uri_handler(control_httpd, &root);
        httpd_register_uri_handler(control_httpd, &st);
        httpd_register_uri_handler(control_httpd, &bstart);
        httpd_register_uri_handler(control_httpd, &bstop);
        httpd_register_uri_handler(control_httpd, &dstart);
        httpd_register_uri_handler(control_httpd, &dstop);
        httpd_register_uri_handler(control_httpd, &cpstart);
        httpd_register_uri_handler(control_httpd, &cpstop);
        httpd_register_uri_handler(control_httpd, &estart);
        httpd_register_uri_handler(control_httpd, &estop);
        httpd_register_uri_handler(control_httpd, &creds);
        ESP_LOGI(TAG, "Control HTTP server started on :8080");
    } else {
        ESP_LOGE(TAG, "Failed to start control HTTP server");
    }
}

