// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "dock.hpp"
#include "panel_probe.hpp"
#include <cbor.h>
#include <algorithm>
#include <array>
#include <charconv>

namespace naflexdeck
{
	using namespace lvgl_cbor;

	void Dock::remote_obs(const std::string &command, uint64_t generation)
	{
		if(PanelProbe::accepts(command))
		{
			DataValue result;
			std::string error;
			if(!probe_ || !probe_->command(command, result, error))
				result = DataValue::Object{{"ok", false}, {"error", error.empty() ? "Probe unavailable" : error}};

			(void)send(generation, DataValue::Array{1, 11, result});
			return;
		}

		if(command.compare(0, 13, "capture-next:") == 0)
		{
			size_t offset{};
			const auto parsed = std::from_chars(command.data() + 13, command.data() + command.size(), offset);
			if(capture_ && capture_generation_ == generation && parsed.ec == std::errc{} &&
			    parsed.ptr == command.data() + command.size() && offset == capture_offset_)
			{
				capture_permitted_ = true;
				capture_activity_ = lv_tick_get();
			}
			else (void)send(generation, DataValue::Array{1, 5, "No pending capture"});

			return;
		}

		bool accepted{};
		std::string error;
		if(command == "snapshot") accepted = true;
		else if(command == "capture")
		{
#if LV_USE_SNAPSHOT
			if(!capture_)
			{
				lv_obj_update_layout(project_->root());
				capture_.reset(lv_snapshot_take(project_->root(), LV_COLOR_FORMAT_RGB565));
				capture_offset_ = 0;
				capture_generation_ = generation;
				capture_permitted_ = false;
				capture_activity_ = lv_tick_get();
				accepted = capture_ != nullptr;
			}

#endif
			if(!accepted) error = "Capture unavailable or already pending";
		}
		else if(command.size() > 7 && command.compare(0, 5, "gain:") == 0 &&
		    command[5] >= '0' && command[5] <= '5' && command[6] == ':')
		{
			double value{};
			const auto result = std::from_chars(command.data() + 7, command.data() + command.size(), value);
			if(obs_ && result.ec == std::errc{} && result.ptr == command.data() + command.size())
			{
				const auto state = obs_->snapshot();
				const auto index = static_cast<size_t>(command[5] - '0');
				accepted = index < state.inputs.size() && state.inputs[index].known &&
				    obs_->submit(ObsAction::Gain, state.inputs[index].name, value);
			}
		}
		else accepted = obs_command(command, error);

		const auto state = obs_ ? obs_->snapshot() : ObsState{};
		DataValue::Array inputs, scenes;
		for(const auto &input : state.inputs)
			inputs.emplace_back(DataValue::Object{{"name", input.name}, {"muted", input.muted},
					{"gain", input.gain_db}, {"gain_mul", input.gain_mul},
					{"left", input.meter_db[0]}, {"right", input.meter_db[1]},
					{"meter_at", input.meter_at}, {"active_known", input.active_known},
					{"active", input.active}, {"showing", input.showing}, {"kind", input.kind},
					{"caps_known", input.caps_known}, {"caps", input.caps},
					{"audio_configured", input.audio_enabled_known && input.audio_enabled},
					{"audio_observed", input.audio_observed},
					{"audio_evidence", static_cast<int>(obs_audio_evidence(input))}});
		for(const auto &scene : state.scenes)
			scenes.emplace_back(scene);
		DataValue::Object reply{{"ok", accepted}, {"connected", state.connected}, {"ready", state.ready},
			{"busy", state.busy}, {"record", static_cast<int>(state.recording)}, {"duration", state.duration_ms},
			{"program", state.program}, {"preview", state.preview}, {"studio", state.studio},
			{"streaming", state.streaming}, {"error", error.empty() ? state.error : error}, {"path", state.path},
			{"scenes", scenes}, {"inputs", inputs}, {"meters", state.meter_events}, {"epoch", state.epoch}};
		(void)send(generation, DataValue::Array{1, 9, reply});
	}

	void Dock::poll_capture(uint64_t generation, bool connected)
	{
		if(!capture_) return;

		if(!connected || capture_generation_ != generation || lv_tick_get() - capture_activity_ > 5000)
		{
			capture_.reset();
			return;
		}

		if(!capture_permitted_) return;

		// The peer grants each block after receiving the previous one. There
		// are at most an acknowledgement and one chunk queued for this transfer.
		const auto size = std::min(size_t{4096}, static_cast<size_t>(capture_->data_size) - capture_offset_);
		std::array<uint8_t, 4224> bytes{};
		CborEncoder encoder, envelope, payload;
		cbor_encoder_init(&encoder, bytes.data(), bytes.size(), 0);
		if(cbor_encoder_create_array(&encoder, &envelope, 3) != CborNoError ||
		    cbor_encode_int(&envelope, 1) != CborNoError || cbor_encode_int(&envelope, 10) != CborNoError ||
		    cbor_encoder_create_array(&envelope, &payload, 6) != CborNoError ||
		    cbor_encode_uint(&payload, capture_offset_) != CborNoError ||
		    cbor_encode_uint(&payload, capture_->data_size) != CborNoError ||
		    cbor_encode_uint(&payload, capture_->header.w) != CborNoError ||
		    cbor_encode_uint(&payload, capture_->header.h) != CborNoError ||
		    cbor_encode_uint(&payload, capture_->header.stride) != CborNoError ||
		    cbor_encode_byte_string(&payload, capture_->data + capture_offset_, size) != CborNoError ||
		    cbor_encoder_close_container(&envelope, &payload) != CborNoError ||
		    cbor_encoder_close_container(&encoder, &envelope) != CborNoError)
		{
			capture_.reset();
			return;
		}

		std::lock_guard<std::mutex> lock(mutex_);
		if(generation != generation_ || send_binary(bytes.data(), cbor_encoder_get_buffer_size(&encoder,
		    bytes.data())).queued != 1) return;

		capture_offset_ += size;
		capture_permitted_ = false;
		if(capture_offset_ == capture_->data_size) capture_.reset();
	}

}
