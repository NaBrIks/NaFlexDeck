// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#pragma once

#include <NaWServer/backends/tcp.h>
#include <NaWServer/websocket.h>
#include <lvgl_cbor/data_registry.hpp>
#include <lvgl_cbor/project_service.hpp>

#include <deque>
#include <mutex>
#include <optional>

namespace nasdeck
{
	inline constexpr size_t max_project_bytes = 24 * 1024;
	inline constexpr size_t max_packet_bytes = max_project_bytes + 128;
	inline constexpr uint16_t port = 8765;

	class Dock final : public NaWServer::WebSocketEndpoint
	{
	public:
		explicit Dock(std::string token);
		bool begin(const uint8_t *project, size_t length, std::string &error);
		void poll();
		void handleRequest(NaWServer::Request *request, NaWServer::Response &response) override;

	private:
		struct Command
		{
			int operation{};
			std::shared_ptr<std::vector<uint8_t> > payload;
		};

		void receive(NaWServer::WebSocketClient *client, const uint8_t *bytes, size_t size, bool binary);
		bool send(uint64_t generation, const lvgl_cbor::DataValue &value);
		bool press(const lvgl_cbor::DataValue &key, std::string &error);
		void level(int value);
		void status(const std::string &message, bool offline);

		const std::string authorization_;
		std::mutex mutex_;
		uint64_t generation_{};
		std::deque<Command> pending_;

		uint64_t active_generation_{};
		std::optional<int> pending_level_;
		uint32_t last_level_send_{};
		lvgl_cbor::DataRegistry data_;
		std::unique_ptr<lvgl_cbor::ConstProjectSource> base_;
		std::unique_ptr<lvgl_cbor::ProjectService> project_;
	};

	NaWServer::TcpOptions tcp_options(const char *address, uint16_t listen_port);
}
