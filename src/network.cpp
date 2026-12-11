// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "network.hpp"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include <NaWFstore/EspIdfWifiDriver.hpp>
#include <NaWFstore/NvsProfileStore.hpp>

#include <atomic>
#include <cstdio>
#include <limits>

#if __has_include(<NaFlexDeckPrivate/wifi_secret.hpp>)
#include <NaFlexDeckPrivate/wifi_secret.hpp>
#endif
#ifndef NAFLEXDECK_WIFI_SSID
#define NAFLEXDECK_WIFI_SSID ""
#endif
#ifndef NAFLEXDECK_WIFI_PASSWORD
#define NAFLEXDECK_WIFI_PASSWORD ""
#endif
#ifndef NAFLEXDECK_TOKEN
#define NAFLEXDECK_TOKEN ""
#endif

StationCredentials station_credentials()
{
	return {NAFLEXDECK_WIFI_SSID, NAFLEXDECK_WIFI_PASSWORD, NAFLEXDECK_TOKEN};
}

namespace
{
	NaWFstore::NvsProfileStore store;
	NaWFstore::EspIdfWifiDriver driver;
	NaWFstore::EspClock clock_source;
	NaWFstore::Manager manager(store, driver, clock_source, NaWFstore::StartupPolicy::application);
	std::atomic<bool> address_acquired{};
	std::atomic<uint32_t> cached_ip{};
	std::atomic<int> latest_rssi{};
	std::atomic<uint32_t> rssi_samples{}, rssi_max_gap_us{};
	std::atomic<uint32_t> worker_stack_min{};
	std::atomic<unsigned> rssi_interval_ms{5};
	TaskHandle_t network_task{};
	bool started{};

	void clear_link()
	{
		cached_ip.store(0, std::memory_order_release);
		latest_rssi.store(0, std::memory_order_relaxed);
		address_acquired.store(false, std::memory_order_release);
	}

	void notify_link(void *, esp_event_base_t base, int32_t id, void *data)
	{
		if(base == IP_EVENT && id == IP_EVENT_STA_GOT_IP)
		{
			const auto *event = static_cast<const ip_event_got_ip_t *>(data);
			cached_ip.store(event->ip_info.ip.addr, std::memory_order_release);
			address_acquired.store(true, std::memory_order_release);
		}
		else if((base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) ||
		    (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP))
			clear_link();
	}

	void run_network(void *)
	{
		int64_t previous{};
		for(;;)
		{
			manager.poll();
			const auto current = driver.snapshot();
			if(current.connected && cached_ip.load(std::memory_order_acquire))
			{
				const auto now = esp_timer_get_time();
				latest_rssi.store(current.rssi, std::memory_order_relaxed);
				rssi_samples.fetch_add(1, std::memory_order_relaxed);
				if(previous)
				{
					const auto elapsed = now - previous;
					const auto gap = elapsed > std::numeric_limits<uint32_t>::max() ?
					    std::numeric_limits<uint32_t>::max() : static_cast<uint32_t>(elapsed);
					if(gap > rssi_max_gap_us.load(std::memory_order_relaxed))
						rssi_max_gap_us.store(gap, std::memory_order_relaxed);
				}

				previous = now;
			}
			else
			{
				latest_rssi.store(0, std::memory_order_relaxed);
				previous = 0;
			}

			worker_stack_min.store(uxTaskGetStackHighWaterMark(nullptr), std::memory_order_relaxed);
			const auto ticks = pdMS_TO_TICKS(rssi_interval_ms.load(std::memory_order_relaxed));
			vTaskDelay(ticks ? ticks : 1);
		}
	}

	bool start_network_worker()
	{
		if(network_task) return true;

#if defined(CONFIG_FREERTOS_UNICORE) && CONFIG_FREERTOS_UNICORE
		constexpr BaseType_t core = 0;
#else
		constexpr BaseType_t core = 1;
#endif
		return xTaskCreatePinnedToCore(run_network, "naflexdeck_network", 4096, nullptr, 2, &network_task, core) == pdPASS;
	}

}

esp_err_t start_station(const char *ssid, const char *password)
{
	const auto storage = nvs_flash_init();
	if(storage != ESP_OK) return storage;

	const auto loop = esp_event_loop_create_default();
	if(loop != ESP_OK) return loop;

	std::string error;
	if(!driver.initialize(error))
	{
		ESP_LOGE("NaFlexDeck", "Wi-Fi driver: %s", error.c_str());
		return ESP_FAIL;
	}

	const auto event = esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, notify_link, nullptr);
	if(event != ESP_OK) return event;

	const auto disconnect = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, notify_link, nullptr);
	if(disconnect != ESP_OK) return disconnect;

	NaWFstore::Config first_use;
	if(*ssid) first_use.profiles.push_back({1, ssid, password, 0, true});

	if(!manager.initialize(first_use, error))
	{
		ESP_LOGE("NaFlexDeck", "Wi-Fi profiles: %s", error.c_str());
		return ESP_FAIL;
	}

	if(!start_network_worker())
	{
		clear_link();
		ESP_LOGE("NaFlexDeck", "Cannot start network worker");
		return ESP_ERR_NO_MEM;
	}

	started = true;
	return ESP_OK;
}

std::string poll_station()
{
	if(!started) return {};

	if(!address_acquired.exchange(false, std::memory_order_acq_rel)) return {};

	return station_status().ip;
}

StationStatus station_status()
{
	if(!started) return {};

	esp_ip4_addr_t address{};
	address.addr = cached_ip.load(std::memory_order_acquire);
	if(!address.addr) return {};

	char text[16];
	std::snprintf(text, sizeof(text), IPSTR, IP2STR(&address));
	return {true, text, latest_rssi.load(std::memory_order_relaxed)};
}

StationRssiStats station_rssi_stats()
{
	return {rssi_samples.load(std::memory_order_relaxed), rssi_max_gap_us.load(std::memory_order_relaxed),
	        worker_stack_min.load(std::memory_order_relaxed), rssi_interval_ms.load(std::memory_order_relaxed)};
}

bool station_rssi_interval_ms(unsigned interval_ms)
{
	if(interval_ms < 1 || interval_ms > 20) return false;

	rssi_interval_ms.store(interval_ms, std::memory_order_relaxed);
	return true;
}
