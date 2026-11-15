// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "boards/lcd7/board.hpp"
#include "dock.hpp"
#include "network.hpp"

#include <NaWServer/backends/esp_idf_tcp.h>
#include <NaWServer/http_server.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

extern const uint8_t project_start[] asm ("_binary_project_cbor_start");
extern const uint8_t project_end[] asm ("_binary_project_cbor_end");

extern "C" void app_main()
{
	using namespace NaWServer;
	using namespace nasdeck;

	ESP_ERROR_CHECK(initialize_display());
	lv_tick_set_cb([]() -> uint32_t {
		return esp_timer_get_time() / 1000;
	});
	const auto credentials = station_credentials();
	static Dock dock(credentials.token);
	std::string error;
	if(!dock.begin(project_start, project_end - project_start, error))
	{
		ESP_LOGE("NaSDeck", "Project: %s", error.c_str());
		return;
	}

	if(*credentials.token && *credentials.ssid)
	{
		ESP_ERROR_CHECK(start_station(credentials.ssid, credentials.password));
		static tcp::IdfTransport transport;
		static TcpHttpBackend backend(transport, tcp_options("0.0.0.0", port));
		static HandlerBase *const handlers[] = {&dock};
		static HttpServer server(backend, handlers);
		if(transport.start().status != tcp::Status::Ok || server.begin() != HttpError::Ok)
			ESP_LOGE("NaSDeck", "Cannot start WebSocket server");
	}
	else
		ESP_LOGI("NaSDeck", "Set Wi-Fi credentials and token to enable the WebSocket listener");

	for(;;)
	{
		dock.poll();
		lv_timer_handler();
		vTaskDelay(pdMS_TO_TICKS(5));
	}
}
