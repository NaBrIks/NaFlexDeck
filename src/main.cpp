// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "boards/lcd7/board.hpp"
#include "dock.hpp"
#include "network.hpp"
#include "panel_probe.hpp"
#include "panel_settings.hpp"

#include <NaWServer/backends/esp_idf_tcp.h>
#include <NaWServer/http_server.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if __has_include(<NaFlexDeckPrivate/obs_secret.hpp>)
#include <NaFlexDeckPrivate/obs_secret.hpp>
#endif
#ifndef NAFLEXDECK_OBS_ADDRESS
#define NAFLEXDECK_OBS_ADDRESS ""
#endif
#ifndef NAFLEXDECK_OBS_PORT
#define NAFLEXDECK_OBS_PORT 4455
#endif
#ifndef NAFLEXDECK_OBS_PASSWORD
#define NAFLEXDECK_OBS_PASSWORD ""
#endif
#ifndef NAFLEXDECK_OBS_STOP_CONFIRMATION_MS
#define NAFLEXDECK_OBS_STOP_CONFIRMATION_MS 4000
#endif

extern const uint8_t project_start[] asm ("_binary_project_cbor_start");
extern const uint8_t project_end[] asm ("_binary_project_cbor_end");

namespace
{
	bool start_server(naflexdeck::Dock &dock, naflexdeck::PanelSettings &settings)
	{
		using namespace NaWServer;
		static tcp::IdfTransport transport;
		static TcpHttpBackend backend(transport, naflexdeck::tcp_options("0.0.0.0", naflexdeck::port));
		static HandlerBase *const handlers[] = {&dock, &settings};
		static HttpServer server(backend, handlers, naflexdeck::panel_http_limits());
		const auto started = transport.start();
		const auto result = started.status == tcp::Status::Ok ? server.begin() : HttpError::InvalidState;
		if(result == HttpError::Ok)
			return true;

		ESP_LOGE("NaFlexDeck", "Cannot start WebSocket server: transport=%d native=%d HTTP=%d",
		    static_cast<int>(started.status), started.native_error, static_cast<int>(result));
		return false;
	}

}

extern "C" void app_main()
{
	using namespace naflexdeck;

	ESP_ERROR_CHECK(initialize_display());
	lv_tick_set_cb([]() -> uint32_t {
		return esp_timer_get_time() / 1000;
	});
	const auto credentials = station_credentials();
	static ObsController obs({NAFLEXDECK_OBS_ADDRESS, NAFLEXDECK_OBS_PORT, NAFLEXDECK_OBS_PASSWORD,
	                          NAFLEXDECK_OBS_STOP_CONFIRMATION_MS});
	const bool direct_obs = *NAFLEXDECK_OBS_ADDRESS;
	static Dock dock(credentials.token, direct_obs ? &obs : nullptr);
	static PanelSettings settings(dock);
	std::string error;
	if(!dock.begin(project_start, project_end - project_start, error))
	{
		ESP_LOGE("NaFlexDeck", "Project: %s", error.c_str());
		return;
	}

	if(*credentials.token || direct_obs)
	{
		const auto result = start_station(credentials.ssid, credentials.password);
		if(result != ESP_OK)
			ESP_LOGE("NaFlexDeck", "Cannot initialize Wi-Fi: %s", esp_err_to_name(result));
	}
	else
		ESP_LOGI("NaFlexDeck", "Set a device token to enable WebSocket");

	if(direct_obs && !obs.start()) ESP_LOGE("NaFlexDeck", "Cannot start OBS worker");

	for(;;)
	{
		const auto loop_start = esp_timer_get_time();
		const auto address = poll_station();
		const auto network = station_status();
		dock.network_status(network.online, network.ip, network.rssi);
		if(!address.empty() && *credentials.token)
		{
			static const bool listening = start_server(dock, settings);
			if(listening)
				ESP_LOGI("NaFlexDeck", "ws://%s:%u/ws", address.c_str(), port);
		}

		const auto network_done = esp_timer_get_time();
		dock.poll();
		settings.poll();
		const auto dock_done = esp_timer_get_time();
		lv_timer_handler();
		const auto lvgl_done = esp_timer_get_time();
		record_ui_loop_timing(network_done - loop_start, dock_done - network_done, lvgl_done - dock_done);
		vTaskDelay(pdMS_TO_TICKS(5));
	}
}
