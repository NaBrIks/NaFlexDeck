// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include <NaWServer/backends/tcp.h>
#include "dock.hpp"
#include "audio_meter_widget.hpp"
#include "audio_fader_widget.hpp"
#include "font_sample_widget.hpp"
#include "panel_probe.hpp"
#ifdef ESP_PLATFORM
#include <NaWServer/backends/esp_idf_memory.h>
#endif

#include <cbor.h>
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <iterator>

extern "C" { LV_FONT_DECLARE(obs_font_14); LV_FONT_DECLARE(obs_font_20); LV_FONT_DECLARE(obs_digits_32); }

namespace naflexdeck
{
	using namespace lvgl_cbor;
	using namespace NaWServer;

	namespace
	{
		// Outgoing messages stay small, but this backend currently requires TX
		// blocks at least as large as the endpoint's common RX/TX frame limit.
		constexpr size_t outgoing_block_bytes = 24 * 1024 + 128;
		lv_image_dsc_t icon(const uint8_t *pixels, uint16_t size)
		{
			lv_image_dsc_t image{};
			image.header.magic = LV_IMAGE_HEADER_MAGIC;
			image.header.cf = LV_COLOR_FORMAT_ARGB8888;
			image.header.w = size;
			image.header.h = size;
			image.header.stride = size * 4;
			image.data = pixels;
			image.data_size = size * size * 4;
			return image;
		}

#include "ui/icons.generated.inc"

		bool command(const uint8_t *bytes, size_t size, int &operation, std::vector<uint8_t> &payload)
		{
			CborParser parser;
			CborValue root, item;
			size_t count;
			int version;
			if(cbor_parser_init(bytes, size, 0, &parser, &root) != CborNoError ||
			    !cbor_value_is_array(&root) || !cbor_value_is_length_known(&root) ||
			    cbor_value_get_array_length(&root, &count) != CborNoError || count != 3 ||
			    cbor_value_enter_container(&root, &item) != CborNoError ||
			    !cbor_value_is_unsigned_integer(&item) ||
			    cbor_value_get_int_checked(&item, &version) != CborNoError || version != 1 ||
			    cbor_value_advance_fixed(&item) != CborNoError ||
			    !cbor_value_is_unsigned_integer(&item) ||
			    cbor_value_get_int_checked(&item,
			    &operation) != CborNoError || (operation != 1 && operation != 2 && operation != 7 && operation != 8 &&
			    (operation != 12 && operation != 13 && operation != 14 && operation != 17)) ||
			    cbor_value_advance_fixed(&item) != CborNoError)
				return false;

			if(operation >= 12)
			{
				const auto *start = cbor_value_get_next_byte(&item);
				if(!cbor_value_is_map(&item) || size > panel_message_bytes) return false;

				// Decode the bounded map in the display task, including its exact end.
				payload.assign(start, bytes + size);
				return true;
			}

			if(operation == 7)
			{
				int level;
				if(!cbor_value_is_integer(&item) || cbor_value_get_int_checked(&item, &level) != CborNoError ||
				    level < -1 || level > 100 || cbor_value_advance_fixed(&item) != CborNoError) return false;

				payload.push_back(static_cast<uint8_t>(level + 1));
				return cbor_value_get_next_byte(&item) == bytes + size;
			}

			if(!cbor_value_is_length_known(&item)) return false;

			size_t length;
			if(operation == 1)
			{
				if(!cbor_value_is_byte_string(&item) || cbor_value_get_string_length(&item, &length) != CborNoError ||
				    length == 0 || length > max_project_bytes) return false;

				payload.resize(length);
				if(cbor_value_copy_byte_string(&item, payload.data(), &length, &item) != CborNoError) return false;
			}
			else
			{
				if(!cbor_value_is_text_string(&item) || cbor_value_get_string_length(&item, &length) != CborNoError ||
				    length > 96) return false;

				char text[97];
				const auto start = cbor_value_get_next_byte(&item);
				auto capacity = sizeof(text);
				if(cbor_value_copy_text_string(&item, text, &capacity, &item) != CborNoError ||
				    std::memchr(text, 0, length) ||
				    cbor_parser_init(start, cbor_value_get_next_byte(&item) - start, 0, &parser,
				    &root) != CborNoError ||
				    cbor_value_validate(&root, CborValidateUtf8) != CborNoError) return false;

				payload.assign(text, text + length);
				return cbor_value_get_next_byte(&item) == bytes + size;
			}

			return cbor_value_get_next_byte(&item) == bytes + size;
		}

		std::vector<uint8_t> reply(int operation, const DataValue &payload)
		{
			return encode_data_value(DataValue::Array{1, operation, payload});
		}

	}

	TcpOptions tcp_options(const char *address, uint16_t listen_port)
	{
		TcpOptions options;
		options.bind_address = address;
		options.port = listen_port;
		options.max_websocket_clients = 1;
		options.websocket_tx_block_size = max_packet_bytes;
		options.websocket_tx_blocks = 3;
		// Three TX blocks and two RX buffers plus HTTP/metadata reservations.
		options.buffer_memory.max_bytes = 1024 * 1024;
#ifdef ESP_PLATFORM
		options.buffer_memory.allocator = espIdfBufferAllocator(EspIdfMemoryPolicy::PreferPsram);
#endif
		return options;
	}

	Dock::Dock(std::string token, ObsController *obs)
	  : WebSocketEndpoint("/ws", {max_packet_bytes, 3, 1, 3 * outgoing_block_bytes}),
	    authorization_(token.empty() ? "" : "Bearer " + token),
	    obs_(obs)
	{
		onMessage([this](auto *client, auto *bytes, auto size, auto binary) {
			receive(client, bytes, size, binary);
		});
	}

	void Dock::handleRequest(Request *request, Response &response)
	{
		auto *exchange = static_cast<WebSocketExchange *>(request->transportExtension(&websocket_exchange_key));
		if(exchange && exchange->opening())
		{
			if(request->header("Origin") ||
			    (!authorization_.empty() && request->header("Authorization") != authorization_))
			{
				exchange->close();
				return;
			}

			std::lock_guard<std::mutex> lock(mutex_);
			++generation_;
			pending_.clear();
			WebSocketEndpoint::handleRequest(request, response);
			if(auto *client = exchange->client())
			{
				const auto hello = reply(0, "NaFlexDeck");
				(void)client->send_binary(hello.data(), hello.size());
			}

			return;
		}

		WebSocketEndpoint::handleRequest(request, response);
	}

	Dock::~Dock()
	{
		probe_.reset();
		// Widget callbacks refer to gain_edits_ while their screen is destroyed.
		project_.reset();
	}

	bool Dock::begin(const uint8_t *bytes, size_t length, std::string &error)
	{
		if(!data_.add_source({"dock.status", DataSchema::text(96)}, error) ||
		    !data_.add_source({"dock.offline", DataSchema::boolean()}, error) ||
		    !data_.add_source({"dock.level", DataSchema::integer(0, 100)}, error) ||
		    !data_.add_source({"dock.level_text", DataSchema::text(5)}, error) ||
		    !data_.add_source({"dock.level_disabled", DataSchema::boolean()}, error) ||
		    !data_.add_action({"dock.adjust", DataSchema::integer(0, 100),
		                       [this](const DataValue &value, std::string &) {
								   if(!active_generation_) return false;

								   pending_level_ = static_cast<int>(std::get<int64_t>(value.value));
								   level(*pending_level_);
								   return true;
							   }}, error) ||
		    !data_.add_action({"dock.press", DataSchema::text(63),
		                       [this](const auto &key, auto &message) {
								   return press(key, message);
							   }}, error))
			return false;

		level(-1);
		status("NaFlexDeck | Offline", true);
		if(!begin_obs(error) || !begin_ui_state(error) || !begin_panel(error) || !begin_theme(error) ||
		    !begin_settings(error)) return false;

		if(!data_.add_source({"dock.network", DataSchema::text(128)}, error) ||
		    !data_.add_source({"dock.ip", DataSchema::text(64)}, error) ||
		    !data_.add_source({"dock.network_online", DataSchema::boolean()}, error) ||
		    !data_.add_source({"dock.rssi", DataSchema::text(16)}, error)) return false;

		network_status(false, "");

		register_audio_meter(widgets_);
		register_audio_fader(widgets_);
		register_font_sample(widgets_);
		project_resources_.assign(std::begin(resources), std::end(resources));
		project_resources_.push_back({"panel-palette", "const lv_style_t *", &palette_.style()});
		base_ = std::make_unique<ConstProjectSource>(bytes, length);
		project_ = std::make_unique<ProjectService>(*base_, nullptr, ProjectPolicy{}, ProjectLimits{max_project_bytes},
		        project_resources_.data(), project_resources_.size(), &widgets_, std::vector<ProjectStorageInfo>{},
		        &data_,
		        ScreenViewport::Display);
		if(!project_->begin(error)) return false;

		const auto installed = project_->status();
		panel_has_desk_ = installed.entry == "console" &&
		    std::find(installed.screens.begin(), installed.screens.end(), "desk") != installed.screens.end();
		if(panel_has_desk_ && panel_profile_ == "desk")
		{
			obs_page_ = ObsPage::Details;
			if(obs_) obs_->page(obs_page_);
		}

		probe_ = std::make_unique<PanelProbe>(*project_, obs_);

		ScreenReply result{};
		if(project_->load_screen(panel_has_desk_ && panel_profile_ == "desk" ? "desk" : "", result))
		{
			update_obs_page(project_->status().displayed_screen);
			return true;
		}

		error = result.error;
		return false;
	}

	void Dock::level(int value)
	{
		std::string error;
		if(value >= 0) data_.publish("dock.level", value, error);

		data_.publish("dock.level_disabled", value < 0, error);
		data_.publish("dock.level_text", value < 0 ? "--" : std::to_string(value) + "%", error);
	}

	void Dock::status(const std::string &message, bool offline)
	{
		std::string error;
		data_.publish("dock.status", message, error);
		data_.publish("dock.offline", offline, error);
		data_.flush();
	}

	void Dock::receive(WebSocketClient *client, const uint8_t *bytes, size_t size, bool binary)
	{
		Command incoming;
		incoming.payload = std::make_shared<std::vector<uint8_t> >();
		if(binary && size && command(bytes, size, incoming.operation, *incoming.payload))
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if(pending_.size() < 4)
			{
				pending_.push_back(std::move(incoming));
				return;
			}
		}

		const auto error = reply(5, "Invalid message or queue full");
		(void)client->send_binary(error.data(), error.size());
	}

	bool Dock::send(uint64_t generation, const DataValue &value)
	{
		const auto bytes = encode_data_value(value);
		std::lock_guard<std::mutex> lock(mutex_);
		return generation == generation_ && send_binary(bytes.data(), bytes.size()).queued == 1;
	}

	bool Dock::press(const DataValue &key, std::string &error)
	{
		if(active_generation_ && send(active_generation_, DataValue::Array{1, 4, key})) return true;

		error = "Agent is unavailable";
		return false;
	}

	void Dock::poll()
	{
		// Dispatch the gesture against the screen and source that produced it.
		data_.flush();
		poll_obs();
		Command incoming;
		uint64_t generation;
		bool connected;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			generation = generation_;
			connected = count() != 0;
			if(connected && !pending_.empty())
			{
				incoming = std::move(pending_.front());
				pending_.pop_front();
			}
		}

		if(active_generation_ && (!connected || generation != active_generation_))
		{
			active_generation_ = 0;
			pending_level_.reset();
			level(-1);
			status("NaFlexDeck | Offline", true);
		}

		poll_panel(generation, connected);
		if(incoming.payload)
		{
			const auto &payload = *incoming.payload;
			if(incoming.operation >= 12)
				panel_request(incoming.operation, payload, generation);
			else if(incoming.operation == 8)
				remote_obs(std::string(payload.begin(), payload.end()), generation);
			else if(incoming.operation == 1 && panel_peer_ == generation)
				(void)send(generation, DataValue::Array{1, 5, "Panel peer owns this session"});
			else if(incoming.operation == 1)
			{
				ScreenReply result{};
				if(project_->preview({payload.data(), payload.size(), incoming.payload}, "", result))
				{
					active_generation_ = generation;
					pending_level_.reset();
					level(-1);
					status("NaFlexDeck | Connected", false);
					(void)send(generation, DataValue::Array{1, 3, true});
				}
				else
				{
					std::fprintf(stderr, "Profile rejected: %s\n", result.error);
					(void)send(generation, DataValue::Array{1, 3, false});
				}
			}
			else if(active_generation_ == generation)
			{
				if(incoming.operation == 7)
				{
					pending_level_.reset();
					level(static_cast<int>(payload.front()) - 1);
				}
				else
					status(std::string(payload.begin(), payload.end()), false);
			}
		}

		poll_capture(generation, connected);

		const auto now = lv_tick_get();
		if(pending_level_ && now - last_level_send_ >= 80)
		{
			last_level_send_ = now;
			if(send(active_generation_, DataValue::Array{1, 6, *pending_level_}))
				pending_level_.reset();
		}

		data_.flush();
		if(probe_) probe_->poll(connected, generation);
	}

}
