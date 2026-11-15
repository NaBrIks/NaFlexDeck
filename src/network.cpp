// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "network.hpp"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

#include <cstdio>
#include <cstring>

#if __has_include("wifi_secret.hpp")
#include "wifi_secret.hpp"
#else
#define NASDECK_WIFI_SSID ""
#define NASDECK_WIFI_PASSWORD ""
#define NASDECK_TOKEN ""
#endif

StationCredentials station_credentials()
{
	return {NASDECK_WIFI_SSID, NASDECK_WIFI_PASSWORD, NASDECK_TOKEN};
}

namespace
{
	void network_event(void *, esp_event_base_t base, int32_t id, void *data)
	{
		if(base == WIFI_EVENT && (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED))
			esp_wifi_connect();

		if(base == IP_EVENT && id == IP_EVENT_STA_GOT_IP)
		{
			const auto &event = *static_cast<ip_event_got_ip_t *>(data);
			ESP_LOGI("NaSDeck", "ws://" IPSTR ":8765/ws", IP2STR(&event.ip_info.ip));
		}
	}

}

esp_err_t start_station(const char *ssid, const char *password)
{
	wifi_config_t credentials{};
	if(!*ssid || std::strlen(ssid) > sizeof(credentials.sta.ssid) ||
	    std::strlen(password) >= sizeof(credentials.sta.password))
		return ESP_ERR_INVALID_ARG;

	std::memcpy(credentials.sta.ssid, ssid, std::strlen(ssid));
	std::memcpy(credentials.sta.password, password, std::strlen(password));
	ESP_ERROR_CHECK(nvs_flash_init());
	ESP_ERROR_CHECK(esp_netif_init());
	ESP_ERROR_CHECK(esp_event_loop_create_default());
	if(!esp_netif_create_default_wifi_sta()) return ESP_ERR_NO_MEM;

	wifi_init_config_t options = WIFI_INIT_CONFIG_DEFAULT();
	options.nvs_enable = false;
	ESP_ERROR_CHECK(esp_wifi_init(&options));
	ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
	ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, network_event, nullptr));
	ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, network_event, nullptr));
	ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
	ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &credentials));
	return esp_wifi_start();
}
