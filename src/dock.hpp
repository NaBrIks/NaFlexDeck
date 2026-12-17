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
#include "panel_palette.hpp"
#include "chat_snapshot.hpp"

namespace naflexdeck
{
	class PanelProbe;
	inline constexpr size_t max_project_bytes = 128 * 1024;
	inline constexpr size_t max_project_package = max_project_bytes + 4096;
	inline constexpr size_t max_packet_bytes = max_project_bytes + 128;
	inline constexpr size_t panel_message_bytes = 8192;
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
		friend class PanelSettings;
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
		bool begin_settings(std::string &error);
		bool set_obs_enabled(bool enabled, std::string &error);
		bool queue_screen(const std::string &name, std::string &error);
		void update_obs_page(const std::string &name);
		bool apply_project(const std::shared_ptr<const std::vector<uint8_t> > &, std::string &error);
		bool add_local_state(const std::string &name, lvgl_cbor::DataSchema schema,
		    lvgl_cbor::DataValue initial, std::string &error);
		bool obs_command(const std::string &command, std::string &error);
		void poll_obs();
		void update_gain_widgets(const ObsState &state);
		void remote_obs(const std::string &command, uint64_t generation);
		void poll_capture(uint64_t generation, bool connected);
		bool begin_panel(std::string &error);
		bool begin_theme(std::string &error);
		bool select_theme(const std::string &name, std::string &error);
		bool activate_panel(const std::string &profile, std::string &error);
		void poll_panel(uint64_t generation, bool connected);
		void panel_request(int operation, const std::vector<uint8_t> &bytes, uint64_t generation);
		void panel_state(uint64_t generation, int64_t request, const std::string &error);
		bool panel_event(const char *channel, const std::string &value, std::string &error);
		void publish_panel(bool hold_rows);
		static void chat_scroll_input(lv_event_t *event);
		void notification_fragment(const lvgl_cbor::DataValue::Object &payload, std::string &error);
		void sources_update(const lvgl_cbor::DataValue::Object &payload, std::string &error);
		void rebuild_visible_rows();
		size_t find_visible_row(std::string_view id) const;
		void apply_chat_mode(lv_obj_t *list);
		void clear_notifications();

		std::string panel_device_, panel_profile_{"studio"}, pending_profile_;
		std::array<std::string, 2> profile_entries_{{"console", "desk"}};
		int64_t panel_epoch_{1};
		uint64_t panel_peer_{};
		uint64_t displayed_peer_{};
		int64_t displayed_epoch_{};
		bool panel_dirty_{true}, panel_has_desk_{}, claude_seen_{}, chat_extended_{false}, chat_mode_dirty_{true};
		ChatSnapshot notifications_, notification_draft_;
		std::optional<ChatSnapshot> pending_notifications_;
		std::optional<size_t> notification_total_;
		std::array<bool, chat_source_count> online_sources_{};
		std::optional<std::array<bool, chat_source_count> > pending_sources_;
		std::optional<ChatSource> source_filter_;
		std::vector<size_t> visible_rows_;
		lv_obj_t *chat_list_{};
		size_t chat_first_{SIZE_MAX};
		int32_t chat_row_pitch_{}, chat_row_gap_{};
		int32_t chat_thumb_grab_{-1};
		int32_t chat_thumb_drag_y_{};

		const std::string authorization_;
		std::mutex mutex_;
		uint64_t generation_{};
		std::deque<Command> pending_;

		uint64_t active_generation_{};
		std::optional<int> pending_level_;
		uint32_t last_level_send_{};
		lvgl_cbor::DataRegistry data_;
		lvgl_cbor::WidgetRegistry widgets_;
		PanelPalette palette_;
		std::vector<lvgl_cbor::Resource> project_resources_;
		std::shared_ptr<const std::vector<uint8_t> > active_package_;
		std::unique_ptr<lvgl_cbor::ConstProjectSource> base_;
		std::unique_ptr<lvgl_cbor::ProjectService> project_;
		std::unique_ptr<PanelProbe> probe_;
		ObsController *obs_{};
		bool obs_enabled_{true};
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
