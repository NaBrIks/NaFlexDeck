// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "dock.hpp"

#include <NaWServer/backends/windows_tcp.h>
#include <NaWServer/http_server.h>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <thread>
#include <windows.h>

int main(int argc, char **argv)
{
	using namespace nasdeck;
	using namespace NaWServer;

	if(argc != 2)
	{
		std::cerr << "Usage: nasdeck_panel.exe project.cbor\n";
		return 1;
	}

	std::ifstream file(argv[1], std::ios::binary | std::ios::ate);
	if(!file || file.tellg() <= 0 || file.tellg() > max_project_bytes) return 1;

	std::vector<uint8_t> base(static_cast<size_t>(file.tellg()));
	file.seekg(0);
	if(!file.read(reinterpret_cast<char *>(base.data()), base.size())) return 1;

	lv_init();
	auto *display = lv_windows_create_display(L"NaSDeck", 480, 320, 100, false, false);
	if(!display) return 1;

	const auto window = lv_windows_get_display_window_handle(display);
	lv_windows_acquire_pointer_indev(display);

	const char *token = std::getenv("NASDECK_TOKEN");
	Dock dock(token ? token : "");
	std::string error;
	if(!dock.begin(base.data(), base.size(), error))
	{
		std::cerr << error << '\n';
		return 1;
	}

	tcp::WindowsTransport transport;
	TcpHttpBackend backend(transport, tcp_options("127.0.0.1", port));
	HandlerBase *const handlers[] = {&dock};
	HttpServer server(backend, handlers);
	if(transport.start().status != tcp::Status::Ok || server.begin() != HttpError::Ok)
	{
		std::cerr << "Cannot listen on port " << port << '\n';
		return 1;
	}

	std::cout << "ws://127.0.0.1:" << port << "/ws" << std::endl;
	ShowWindow(window, SW_SHOWNORMAL);
	while(IsWindow(window))
	{
		dock.poll();
		lv_timer_handler();
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}

	return server.end() == HttpError::Ok && transport.stop().status == tcp::Status::Ok ? 0 : 1;
}
