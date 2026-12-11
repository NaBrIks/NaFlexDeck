// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "dock.hpp"
#include "audio_fader_widget.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace naflexdeck
{
	using namespace lvgl_cbor;
	namespace
	{
		const char *record_text(RecordState state)
		{
			switch(state)
			{
			case RecordState::Stopped: return "STOPPED";
			case RecordState::Recording: return "REC";
			case RecordState::Paused: return "PAUSED";
			case RecordState::Starting: return "STARTING";
			case RecordState::Stopping: return "STOPPING";
			case RecordState::Pausing: return "PAUSING";
			case RecordState::Resuming: return "RESUMING";
			default: return "UNKNOWN";
			}
		}

		std::string decibel(double value)
		{
			char text[24];
			std::snprintf(text, sizeof(text), value > 0 ? "%+6.1f" : "%6.1f", value);
			return text;
		}

	}

	bool Dock::begin_obs(std::string &error)
	{
		std::map<std::string, DataSchema> session, controls;
		for(const char *key : {"connection", "record", "duration", "message", "stop_text", "program", "preview",
		                       "mode", "path", "details", "rates", "bandwidth"})
			session.emplace(key, DataSchema::text(4096));
		session.emplace("scene_count", DataSchema::integer(0, 64));
		session.emplace("studio", DataSchema::boolean());
		session.emplace("streaming", DataSchema::boolean());

		for(const char *key : {"start_disabled", "stop_disabled", "pause_disabled", "resume_disabled",
		                       "transition_disabled", "disabled", "console_nav", "audio_nav",
		                       "details_nav", "fonts_nav", "obs_online"})
			controls.emplace(key, DataSchema::boolean());

		const auto scene = DataSchema::object({{"name", DataSchema::text(256)}, {"state", DataSchema::text(32)},
					{"disabled", DataSchema::boolean()}, {"number", DataSchema::integer(0, 64)},
					{"exists", DataSchema::boolean()}, {"program", DataSchema::boolean()},
					{"preview", DataSchema::boolean()}});
		std::map<std::string, DataSchema> input;
		for(const char *key : {"name", "mute", "mute_icon", "gain_text"})
			input.emplace(key, DataSchema::text(256));
		input.emplace("disabled", DataSchema::boolean());
		input.emplace("gain_disabled", DataSchema::boolean());
		for(const char *key : {"exists", "active_known", "active", "showing"})
			input.emplace(key, DataSchema::boolean());
		input.emplace("audio_evidence", DataSchema::integer(0, 3));
		input.emplace("meter", DataSchema::array(DataSchema::integer(-10000, 2147483647), 8, 8));
		input.emplace("gain", DataSchema::integer(0, gain_position_max));
		if(!data_.add_source({"obs.session", DataSchema::object(session)}, error) ||
		    !data_.add_source({"obs.controls", DataSchema::object(controls)}, error) ||
		    !data_.add_source({"obs.scenes", DataSchema::array(scene, scene_control_count, scene_control_count)},
		    error) ||
		    !data_.add_source({"obs.inputs", DataSchema::array(DataSchema::object(input), 6, 6)}, error)) return false;

		for(int row = 0; row < 6; ++row)
		{
			if(!data_.add_action({"obs.gain" + std::to_string(row), DataSchema::integer(0, gain_position_max),
			                      [this, row](const DataValue &value, std::string &) {
									  if(!obs_) return false;

									  const auto state = obs_->snapshot();
									  const auto index = static_cast<size_t>(row);
									  if(!state.ready || index >= state.inputs.size() || !state.inputs[index].known)
										  return false;

									  auto &edit = gain_edits_[row];
									  if(!edit.widget || edit.identity_changed_while_pressed) return false;

									  if(edit.name != state.inputs[index].name)
									  {
										  if(edit.pressed || edit.pending) edit.identity_changed_while_pressed = true;

										  edit.pending = edit.unsent = false;
										  return false;
									  }

									  edit.range = audio_fader_range(edit.widget);
									  edit.desired = static_cast<int>(std::get<int64_t>(value.value));
									  edit.requested = gain_intent(edit.desired, edit.range);
									  edit.pending = true;
									  edit.unsent = !obs_->submit(ObsAction::Gain, edit.name,
									  edit.requested.db, edit.requested.silence);
									  return true;
								  }}, error)) return false;
		}
		if(!data_.add_action({"obs.command", DataSchema::text(63),
		                      [this](const DataValue &value, std::string &error) {
								  return obs_command(std::get<std::string>(value.value), error);
							  }}, error)) return false;

		last_obs_publish_ = lv_tick_get() - 100;
		return true;
	}

	void Dock::update_obs_page(const std::string &name)
	{
		// Refresh container layouts after the new screen becomes active. A flex pass
		// on an inactive screen may retain a width from before bound states were set.
		const auto relayout = [](auto &&recurse, lv_obj_t *object) -> void {
				if(lv_obj_get_style_layout(object, LV_PART_MAIN)) lv_obj_mark_layout_as_dirty(object);

				for(uint32_t index = 0; index < lv_obj_get_child_count(object); ++index)
					recurse(recurse, lv_obj_get_child(object, index));
			};
		auto *root = project_->root();
		relayout(relayout, root);
		lv_obj_update_layout(root);

		obs_page_ = name == profile_entries_[0] ? ObsPage::Console : name == "audio" || project_->find("mixer-main") ?
		    ObsPage::Audio : name == "fonts" ? ObsPage::Fonts : ObsPage::Details;
		if(obs_) obs_->page(obs_page_);

		stop_confirm_until_ = 0;
		last_obs_publish_ = lv_tick_get() - 100;
	}

	bool Dock::queue_screen(const std::string &name, std::string &error)
	{
		const auto screens = project_->status().screens;
		if(std::find(screens.begin(), screens.end(), name) == screens.end())
		{
			error = "Screen not in active project";
			return false;
		}

		next_screen_ = name;
		return true;
	}

	bool Dock::obs_command(const std::string &command, std::string &error)
	{
		if(command == "console" || command == "audio" || command == "details" || command == "fonts")
			return queue_screen(command, error);

		if(!obs_) { error = "Configure OBS"; return false; }

		const auto state = obs_->snapshot();
		{
			ObsAction action{};
			std::string target;
			double value{};
			if(command == "start") action = ObsAction::Start;
			else if(command == "pause") action = ObsAction::Pause;
			else if(command == "resume") action = ObsAction::Resume;
			else if(command == "stop")
			{
				if(!state.ready || state.busy || (state.recording != RecordState::Recording &&
				    state.recording != RecordState::Paused)) return false;

				const auto now = ObsController::milliseconds();
				if(obs_->settings().stop_confirmation_ms && now >= stop_confirm_until_)
				{
					stop_confirm_until_ = now + obs_->settings().stop_confirmation_ms;
					last_obs_publish_ = lv_tick_get() - 100;
					return true;
				}

				stop_confirm_until_ = 0;
				action = ObsAction::Stop;
			}
			else if(command == "transition") action = ObsAction::Transition;
			else if(command == "refresh") action = ObsAction::Refresh;
			else if(command.size() == 6 && command.compare(0, 5, "scene") == 0 &&
			    command[5] >= '0' && command[5] <= '8')
			{
				const auto index = static_cast<size_t>(command[5] - '0');
				if(index >= state.scenes.size()) return false;

				action = ObsAction::Scene;
				target = state.scenes[index];
			}
			else if(command.size() == 5 && command.compare(0, 4, "mute") == 0 &&
			    command[4] >= '0' && command[4] <= '5')
			{
				const auto index = static_cast<size_t>(command[4] - '0');
				if(index >= state.inputs.size() || !state.inputs[index].known) return false;

				action = ObsAction::Mute;
				target = state.inputs[index].name;
				value = state.inputs[index].muted ? 0 : 1;
			}
			else return false;

			if(command != "stop") stop_confirm_until_ = 0;

			if(!obs_->submit(action, target, value)) { error = "OBS unavailable or pending"; return false; }
		}

		last_obs_publish_ = lv_tick_get() - 100;
		return true;
	}

	void Dock::poll_obs()
	{
		const auto now = lv_tick_get();
		if(now - last_obs_publish_ < 33 && next_screen_.empty()) return;

		if(!next_screen_.empty())
		{
			ScreenReply result{};
			if(!project_->load_screen(next_screen_, result)) obs_notice_ = result.error;
			else update_obs_page(next_screen_);

			next_screen_.clear();
		}

		last_obs_publish_ = now;
		const auto state = obs_ ? obs_->display_snapshot() : ObsState{};
		update_gain_widgets(state);
		++traffic_updates_;
		const auto time = ObsController::milliseconds();
		if(!traffic_at_)
		{
			traffic_at_ = time;
			traffic_previous_ = state.traffic;
		}

		if(time - traffic_at_ >= 1000)
		{
			const double seconds = static_cast<double>(time - traffic_at_) / 1000;
			auto difference = [](uint64_t value, uint64_t previous) {
					return value >= previous ? value - previous : uint64_t{0};
				};
			char text[112];
			std::snprintf(text, sizeof(text), "RX%.0f TX%.0f UI%.0f",
			    difference(state.traffic.received_messages, traffic_previous_.received_messages) / seconds,
			    difference(state.traffic.sent_messages, traffic_previous_.sent_messages) / seconds,
			    (traffic_updates_ - traffic_previous_updates_) / seconds);
			traffic_rates_ = text;
			std::snprintf(text, sizeof(text), "RX%5.1f TX%4.1f KiB/s RTT%ums",
			    difference(state.traffic.received_bytes, traffic_previous_.received_bytes) / seconds / 1024,
			    difference(state.traffic.sent_bytes, traffic_previous_.sent_bytes) / seconds / 1024,
			    state.traffic.request_rtt_ms);
			traffic_bandwidth_ = text;
			traffic_previous_ = state.traffic;
			traffic_previous_updates_ = traffic_updates_;
			traffic_at_ = time;
		}

		if(state.epoch != obs_epoch_ || !state.ready)
		{
			stop_confirm_until_ = 0;
			obs_epoch_ = state.epoch;
		}

		std::string error;
		DataValue::Object session, controls;
		DataValue::Array scenes(scene_control_count, DataValue::Object{}), inputs(6, DataValue::Object{});
		auto publish = [&](const std::string &key, DataValue value) {
				const auto dot = key.find('.');
				if(dot != std::string::npos)
				{
					auto &rows = key.compare(0, 5, "scene") == 0 ? scenes : inputs;
					const auto row = static_cast<size_t>(key[5] - '0');
					std::get<DataValue::Object>(rows[row].value).emplace(key.substr(dot + 1), std::move(value));
				}
				else if(key != "studio" && key != "streaming" && std::holds_alternative<bool>(value.value))
					controls.emplace(key, std::move(value));
				else session.emplace(key, std::move(value));
			};
		const bool blocked = !state.ready || state.busy || state.transitioning;
		publish("connection", state.ready ? "OBS подключён" : state.connected ? "OBS синхронизация" : "OBS нет связи");
		publish("obs_online", state.ready);
		publish("record", record_text(state.ready ? state.recording : RecordState::Unknown));
		char duration[32];
		const auto seconds = state.duration_ms / 1000;
		std::snprintf(duration, sizeof(duration), "%02u:%02u:%02u", static_cast<unsigned>(seconds / 3600),
		    static_cast<unsigned>((seconds / 60) % 60), static_cast<unsigned>(seconds % 60));
		publish("duration", state.ready ? duration : "--:--:--");
		publish("message", !obs_ ? "Настройте адрес OBS" : !state.error.empty() ? state.error :
		    state.busy ? state.pending : state.transitioning ? "Переход..." : "Готово");
		const bool confirm = ObsController::milliseconds() < stop_confirm_until_;
		publish("stop_text", confirm ? "Подтвердить" : "Остановить");
		publish("start_disabled", blocked || state.recording != RecordState::Stopped);
		publish("stop_disabled",
		    blocked || (state.recording != RecordState::Recording && state.recording != RecordState::Paused));
		publish("pause_disabled", blocked || !state.can_pause || state.recording != RecordState::Recording);
		publish("resume_disabled", blocked || !state.can_pause || state.recording != RecordState::Paused);
		publish("transition_disabled", blocked || !state.studio);
		publish("disabled", blocked);
		publish("console_nav", obs_page_ == ObsPage::Console);
		publish("audio_nav", obs_page_ == ObsPage::Audio);
		publish("details_nav", obs_page_ == ObsPage::Details);
		publish("fonts_nav", obs_page_ == ObsPage::Fonts);
		publish("program", state.ready ? state.program : "--");
		publish("studio", state.ready && state.studio);
		publish("streaming", state.ready && state.streaming);
		publish("scene_count", static_cast<int>(state.scenes.size()));
		publish("preview", state.ready && state.studio ? state.preview : "--");
		publish("mode", state.ready ? state.studio ? "Подготовлено" : "Обычный режим" : "Режим неизвестен");
		publish("path", state.path.empty() ? "--" : state.path);
		publish("rates", traffic_rates_);
		publish("bandwidth", traffic_bandwidth_);
		std::string details = "OBS " + state.version + "\n" + (!state.error.empty() ? state.error : "No error") +
		    "\n" + (state.busy ? state.pending : state.transitioning ? "Transition" : "Ready") +
		    "\nLast file\n" + (state.path.empty() ? "--" : state.path) +
		    "\nScenes " + std::to_string(state.scenes.size()) + " / 64, audio inputs " +
		    std::to_string(state.inputs.size()) + " / 16\nControl pending: " + state.pending +
		    "\n" + traffic_rates_ + "\n" + traffic_bandwidth_ +
		    "\nRX/TX: complete OBS text messages and payload bytes; UI: state polls, not LCD FPS.";
		for(size_t index = 0; index < std::min(scene_control_count, state.scenes.size()); ++index)
			details += "\nScene: " + state.scenes[index];
		for(const auto &input : state.inputs)
		{
			details += "\nInput: " + input.name + (input.active_known ?
			    input.active ? " [Program]" : " [Outside Program]" : " [Program unknown]");
			if(obs_audio_evidence(input) == ObsAudioEvidence::Unconfirmed) details += " [audio unconfirmed]";
		}
		publish("details", details);
		for(size_t row = 0; row < scene_control_count; ++row)
		{
			const auto key = "scene" + std::to_string(row);
			const auto index = row;
			const bool exists = index < state.scenes.size();
			const auto name = exists ? state.scenes[index] : "";
			publish(key + ".name", exists ? name : "--");
			publish(key + ".number", exists ? static_cast<int>(index + 1) : 0);
			publish(key + ".exists", exists);
			publish(key + ".program", state.ready && exists && name == state.program);
			publish(key + ".preview", state.ready && state.studio && exists && name == state.preview);
			publish(key + ".state", !state.ready || !exists ? "--" : name == state.program ?
			    (state.studio && name == state.preview ? "LIVE / PREVIEW" : "LIVE") :
			    state.studio && name == state.preview ? "PREVIEW" : "");
			publish(key + ".disabled", blocked || !exists);
		}
		for(size_t row = 0; row < 6; ++row)
		{
			const auto key = "input" + std::to_string(row);
			const auto index = row;
			const auto input = index < state.inputs.size() ? state.inputs[index] : ObsInput{};
			const bool known = state.ready && input.known;
			publish(key + ".exists", index < state.inputs.size());
			publish(key + ".active_known", state.ready && input.active_known);
			publish(key + ".active", state.ready && input.active);
			publish(key + ".showing", state.ready && input.showing);
			publish(key + ".audio_evidence", static_cast<int>(obs_audio_evidence(input)));
			publish(key + ".name", input.name.empty() ? "--" : input.name);
			publish(key + ".disabled", blocked || !known);
			publish(key + ".gain_disabled", !known);
			publish(key + ".mute", known ? input.muted ? "Muted" : "Mute" : "--");
			publish(key + ".mute_icon", input.muted ? "tabler.volume-off" : "tabler.volume");
			publish(key + ".gain", gain_position(input.gain_db, input.gain_mul == 0, gain_edits_[row].range));
			publish(key + ".gain_text", known ? input.gain_mul == 0 ? "  -inf" : decibel(input.gain_db) : "    --");
			const bool meters = known && input.meter_at &&
			    ObsController::milliseconds() - input.meter_at < 500;
			DataValue::Array reading{static_cast<int>(state.meter_events & 0x7fffffff),
				                     meters ? static_cast<int>(input.channels) : 0};
			for(size_t channel = 0; channel < 2; ++channel)
			{
				reading.emplace_back(static_cast<int>(std::lround(input.magnitude_db[channel] * 100)));
				reading.emplace_back(static_cast<int>(std::lround(input.meter_db[channel] * 100)));
				reading.emplace_back(static_cast<int>(std::lround(input.input_peak_db[channel] * 100)));
			}
			publish(key + ".meter", std::move(reading));
		}
		auto publish_changed = [&](const char *source, DataValue value) {
				const auto *previous = data_.read(source);
				if(!previous || *previous != value) data_.publish(source, std::move(value), error);
			};
		publish_changed("obs.session", std::move(session));
		publish_changed("obs.controls", std::move(controls));
		publish_changed("obs.scenes", std::move(scenes));
		publish_changed("obs.inputs", std::move(inputs));
		data_.flush();
	}

	void Dock::update_gain_widgets(const ObsState &state)
	{
		for(size_t row = 0; row < gain_edits_.size(); ++row)
		{
			auto &edit = gain_edits_[row];
			const auto index = row;
			const auto input = index < state.inputs.size() ? state.inputs[index] : ObsInput{};
			const auto id = "input" + std::to_string(row) + "-gain";
			auto *widget = project_ ? project_->find(id.c_str()) : nullptr;
			if(widget)
			{
				const auto range = audio_fader_range(widget);
				if(range.minimum_db != edit.range.minimum_db || range.maximum_db != edit.range.maximum_db ||
				    range.silence_at_min != edit.range.silence_at_min)
				{
					edit.range = range;
					edit.desired = edit.pending ? gain_position(edit.requested.db, edit.requested.silence, range) :
					    gain_position(input.gain_db, input.gain_mul == 0, range);
				}
			}

			const bool identity_changed = edit.name != input.name;
			if(identity_changed && (edit.pressed || edit.pending || edit.unsent))
				edit.identity_changed_while_pressed = true;

			if(identity_changed || !state.ready || state.epoch != obs_epoch_)
			{
				edit.name = input.name;
				edit.desired = gain_position(input.gain_db, input.gain_mul == 0, edit.range);
				edit.pending = edit.unsent = false;
			}

			if(edit.unsent && !edit.identity_changed_while_pressed && state.ready && obs_)
				edit.unsent = !obs_->submit(ObsAction::Gain, edit.name, edit.requested.db, edit.requested.silence);

			if(edit.pending && !state.busy && !edit.unsent)
			{
				const bool confirmed = edit.requested.silence ? input.gain_mul == 0 :
				    input.gain_mul != 0 && std::abs(edit.requested.db - input.gain_db) < 0.051;
				if(confirmed || !state.error.empty()) edit.pending = false;
			}

			if(!edit.pressed && !edit.pending)
				edit.desired = gain_position(input.gain_db, input.gain_mul == 0, edit.range);

			if(widget && edit.widget != widget)
			{
				edit.widget = widget;
				lv_obj_add_event_cb(widget, [](lv_event_t *event) {
					auto &value = *static_cast<GainEdit *>(lv_event_get_user_data(event));
					const auto code = lv_event_get_code(event);
					if(code == LV_EVENT_PRESSED)
					{
						if(!value.pressed) value.identity_changed_while_pressed = false;

						value.pressed = true;
					}

					if(code == LV_EVENT_VALUE_CHANGED)
					{
						if(value.identity_changed_while_pressed) return;

						value.desired = lv_slider_get_value(static_cast<lv_obj_t *>(lv_event_get_target(event)));
						value.requested = gain_intent(value.desired, audio_fader_range(value.widget));
						value.pending = true;
					}

					if(code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) value.pressed = false;

					// Keep a changed identity fenced until the next press: a value
					// event can already be queued when its matching release arrives.
					if(code == LV_EVENT_DELETE)
					{
						value.widget = nullptr;
						value.pressed = value.identity_changed_while_pressed = false;
					}
				}, LV_EVENT_ALL, &edit);
			}

			if(widget && !edit.pressed)
			{
				lv_slider_set_value(widget, edit.desired, LV_ANIM_OFF);
				audio_fader_sync(widget);
			}
		}
	}

}
