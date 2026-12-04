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
#include "obs.hpp"
#include "gain_scale.hpp"

namespace nasdeck
{
	class PanelProbe;
	inline constexpr size_t max_project_bytes = 96 * 1024;
	inline constexpr size_t max_packet_bytes = max_project_bytes + 128;
	inline constexpr uint16_t port = 8765;
	inline constexpr size_t scene_control_count = 9;

	class Dock final : public NaWServer::WebSocketEndpoint
	{
	public:
		explicit Dock(std::string token, ObsController *obs = nullptr);
		~Dock() override;
		bool begin(const uint8_t *project, size_t length, std::string &error);
		void poll();
		void network_status(bool online, const std::string &ip, int rssi = 0);
		void handleRequest(NaWServer::Request *request, NaWServer::Response &response) override;

	private:
		friend int verify_ui(Dock &, ObsController *);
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
		bool begin_obs(std::string &error);
		bool begin_ui_state(std::string &error);
		bool add_local_state(const std::string &name, lvgl_cbor::DataSchema schema,
		    lvgl_cbor::DataValue initial, std::string &error);
		bool obs_command(const std::string &command, std::string &error);
		void poll_obs();
		void update_gain_widgets(const ObsState &state);
		void remote_obs(const std::string &command, uint64_t generation);
		void poll_capture(uint64_t generation, bool connected);

		const std::string authorization_;
		std::mutex mutex_;
		uint64_t generation_{};
		std::deque<Command> pending_;

		uint64_t active_generation_{};
		std::optional<int> pending_level_;
		uint32_t last_level_send_{};
		lvgl_cbor::DataRegistry data_;
		lvgl_cbor::WidgetRegistry widgets_;
		std::unique_ptr<lvgl_cbor::ConstProjectSource> base_;
		std::unique_ptr<lvgl_cbor::ProjectService> project_;
		std::unique_ptr<PanelProbe> probe_;
		ObsController *obs_{};
		ObsPage obs_page_{ObsPage::Console};
		uint64_t stop_confirm_until_{}, obs_epoch_{};
		uint32_t last_obs_publish_{};
		std::string next_screen_, obs_notice_;
		struct GainEdit
		{
			std::string name;
			int desired{};
			GainRange range{};
			GainIntent requested{-100, true};
			bool pressed{}, pending{}, unsent{};
			bool identity_changed_while_pressed{};
			lv_obj_t *widget{};
		};
		std::array<GainEdit, 6> gain_edits_;
		std::string network_text_;
		int network_rssi_{};
		uint64_t traffic_at_{}, traffic_updates_{}, traffic_previous_updates_{};
		ObsTraffic traffic_previous_;
		std::string traffic_rates_{"RX -- TX -- msg/s"}, traffic_bandwidth_{"RX -- TX -- KiB/s"};
		std::unique_ptr<lv_draw_buf_t, void (*)(lv_draw_buf_t *)> capture_{nullptr, lv_draw_buf_destroy};
		size_t capture_offset_{};
		uint64_t capture_generation_{};
		bool capture_permitted_{};
		uint32_t capture_activity_{};
	};

	NaWServer::TcpOptions tcp_options(const char *address, uint16_t listen_port);
}
