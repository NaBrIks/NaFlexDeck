// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "dock.hpp"
#include "panel_settings.hpp"

#include <NaWServer/backends/windows_tcp.h>
#include <NaWServer/http_server.h>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <thread>
#include <windows.h>

int verify_obs(naflexdeck::ObsController &obs, bool exercise);
namespace naflexdeck { int verify_ui(Dock &dock, ObsController *obs); }

int main(int argc, char **argv)
{
	using namespace naflexdeck;
	using namespace NaWServer;

	const bool ui_check = argc == 3 && std::string(argv[1]) == "--ui-check";
	const bool server_check = argc == 3 && std::string(argv[1]) == "--server-check";
	if(argc != 2 && !ui_check && !server_check)
	{
		std::cerr << "Usage: naflexdeck_panel.exe project.cbor\n";
		return 1;
	}

	ObsSettings obs_settings;
	if(const auto *address = std::getenv("NAFLEXDECK_OBS_ADDRESS")) obs_settings.address = address;

	if(const auto *password = std::getenv("NAFLEXDECK_OBS_PASSWORD")) obs_settings.password = password;

	if(const auto *text = std::getenv("NAFLEXDECK_OBS_PORT"))
	{
		char *end{};
		const auto value = std::strtoul(text, &end, 10);
		if(!*text || *end || value < 1 || value > 65535) return 1;

		obs_settings.port = static_cast<uint16_t>(value);
	}

	if(const auto *text = std::getenv("NAFLEXDECK_OBS_STOP_CONFIRMATION_MS"))
	{
		char *end{};
		const auto value = std::strtoul(text, &end, 10);
		if(!*text || *end || value > 30000) return 1;

		obs_settings.stop_confirmation_ms = static_cast<unsigned>(value);
	}

	ObsController obs(obs_settings);
	const bool direct_obs = !obs_settings.address.empty();
	if(direct_obs && !obs.start()) return 1;

	if(std::string(argv[1]) == "--obs-check" || std::string(argv[1]) == "--obs-test")
		return direct_obs ? verify_obs(obs, std::string(argv[1]) == "--obs-test") : 1;

	std::ifstream file(argv[ui_check || server_check ? 2 : 1], std::ios::binary | std::ios::ate);
	if(!file || file.tellg() <= 0 || file.tellg() > max_project_bytes) return 1;

	std::vector<uint8_t> base(static_cast<size_t>(file.tellg()));
	file.seekg(0);
	if(!file.read(reinterpret_cast<char *>(base.data()), base.size())) return 1;

	lv_init();
	auto *display = lv_windows_create_display(L"NaFlexDeck", 800, 480, 100, false, false);
	if(!display) return 1;

	const auto window = lv_windows_get_display_window_handle(display);
	lv_windows_acquire_pointer_indev(display);

	const char *token = std::getenv("NAFLEXDECK_TOKEN");
	Dock dock(token ? token : "", direct_obs ? &obs : nullptr);
	std::string error;
	if(!dock.begin(base.data(), base.size(), error))
	{
		std::cerr << error << '\n';
		return 1;
	}

	if(ui_check) return verify_ui(dock, direct_obs ? &obs : nullptr);

	tcp::WindowsTransport transport;
	TcpHttpBackend backend(transport, tcp_options("127.0.0.1", port));
	PanelSettings settings(dock);
	HandlerBase *const handlers[] = {&dock, &settings};
	HttpServer server(backend, handlers, panel_http_limits());
	if(transport.start().status != tcp::Status::Ok || server.begin() != HttpError::Ok)
	{
		std::cerr << "Cannot listen on port " << port << '\n';
		return 1;
	}

	if(server_check)
	{
		std::cout << "PASS WebSocket server starts with the full project frame and buffer limits\n";
		return server.end() == HttpError::Ok && transport.stop().status == tcp::Status::Ok ? 0 : 1;
	}

	std::cout << "ws://127.0.0.1:" << port << "/ws" << std::endl;
	ShowWindow(window, SW_SHOWNORMAL);
	while(IsWindow(window))
	{
		dock.poll();
		settings.poll();
		lv_timer_handler();
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}

	return server.end() == HttpError::Ok && transport.stop().status == tcp::Status::Ok ? 0 : 1;
}
