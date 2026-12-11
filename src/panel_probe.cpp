// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "panel_probe.hpp"
#include "audio_meter_widget.hpp"
#include "audio_fader_widget.hpp"
#include "gain_scale.hpp"
#include "obs.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <string_view>
#include <vector>

#ifdef ESP_PLATFORM
#include "boards/lcd7/board.hpp"
#include "network.hpp"
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

namespace naflexdeck
{
	using namespace lvgl_cbor;
	namespace
	{
		UiLoopTimings loop_timings;

		DataValue timings()
		{
			unsigned interval{};
#ifdef ESP_PLATFORM
			interval = station_rssi_stats().interval_ms;
#endif
			return DataValue::Object{{"network_us", loop_timings.network_us}, {"dock_us", loop_timings.dock_us},
				{"lvgl_us", loop_timings.lvgl_us}, {"loops", loop_timings.loops}, {"rssi_interval_ms", interval}};
		}

		DataValue::Array coordinates(lv_obj_t *object)
		{
			lv_area_t area;
			lv_obj_get_coords(object, &area);
			return {area.x1, area.y1, area.x2, area.y2};
		}

		struct SliderAxis
		{
			int32_t low{}, high{}, cross{};
			bool vertical{};
		};

		SliderAxis slider_axis(lv_obj_t *object)
		{
			lv_area_t area;
			lv_obj_get_coords(object, &area);
			const auto orientation = lv_slider_get_orientation(object);
			const bool vertical = orientation == LV_SLIDER_ORIENTATION_VERTICAL ||
			    (orientation == LV_SLIDER_ORIENTATION_AUTO && lv_obj_get_height(object) > lv_obj_get_width(object));
			if(vertical)
			{
				const auto top = lv_obj_get_style_pad_top(object, LV_PART_MAIN);
				const auto bottom = lv_obj_get_style_pad_bottom(object, LV_PART_MAIN);
				const auto low = area.y2 + bottom;
				return {low, low - lv_obj_get_height(object) + top + bottom, (area.x1 + area.x2) / 2, true};
			}

			const auto left = lv_obj_get_style_pad_left(object, LV_PART_MAIN);
			const auto right = lv_obj_get_style_pad_right(object, LV_PART_MAIN);
			return {area.x1 + left, area.x1 + lv_obj_get_width(object) - right, (area.y1 + area.y2) / 2, false};
		}

		lv_point_t slider_point(const SliderAxis &axis, int32_t position)
		{
			const auto value = axis.low + static_cast<int32_t>(int64_t(position) *
			    (axis.high - axis.low) / gain_position_max);
			return axis.vertical ? lv_point_t{axis.cross, value} : lv_point_t{value, axis.cross};
		}

		DataValue axis_snapshot(lv_obj_t *object)
		{
			if(!object) return nullptr;

			const auto axis = slider_axis(object);
			const auto low = slider_point(axis, 0), high = slider_point(axis, gain_position_max);
			return DataValue::Object{{"vertical", axis.vertical}, {"length", std::abs(axis.high - axis.low)},
				{"points", DataValue::Array{low.x, low.y, high.x, high.y}}};
		}

		DataValue::Array trace_columns()
		{
			return {"elapsed_ms", "target_position", "main_position", "shadow_position", "confirmed_db_tenths",
			        "pending", "pressed", "refreshes", "source_peak_db_hundredths", "display_peak_db_hundredths",
			        "held_peak_db_hundredths", "clipped"};
		}

		DataValue fader(lv_obj_t *object, lv_obj_t *level, lv_obj_t *mute, lv_obj_t *gain_label)
		{
			AudioFaderWidgetSnapshot value;
			if(!audio_fader_widget_snapshot(object, value)) return nullptr;

			return DataValue::Object{{"minimum_db", value.range.minimum_db}, {"maximum_db", value.range.maximum_db},
				{"silence_at_min", value.range.silence_at_min}, {"zero_visible", value.zero_visible},
				{"zero_position", value.zero_position}, {"zero_coordinate", value.zero_coordinate},
				{"cold", lv_obj_has_state(object, LV_STATE_USER_1)},
				{"warm", lv_obj_has_state(object, LV_STATE_USER_2)},
				{"knob_color", lv_color_to_u32(lv_obj_get_style_bg_color_filtered(object, LV_PART_KNOB))},
				{"container_coords", coordinates(lv_obj_get_parent(object))},
				{"parts", DataValue::Object{{"faders", lv_obj_is_visible(object)},
					 {"meters", level &&lv_obj_is_visible(level)}, {"mute", mute &&lv_obj_is_visible(mute)},
					 {"gain", gain_label &&lv_obj_is_visible(gain_label)}}}};
		}

		uint32_t refresh_count()
		{
#ifdef ESP_PLATFORM
			return display_refresh_stats().refreshes;
#else
			return 0;
#endif
		}

		bool parameters(std::string_view text, std::string_view prefix, std::vector<int32_t> &values)
		{
			if(text.substr(0, prefix.size()) != prefix) return false;

			text.remove_prefix(prefix.size());
			while(!text.empty() && values.size() < 6)
			{
				const auto separator = text.find(':');
				const auto token = text.substr(0, separator);
				int32_t value{};
				const auto parsed = std::from_chars(token.data(), token.data() + token.size(), value);
				if(token.empty() || parsed.ec != std::errc{} || parsed.ptr != token.data() + token.size())
					return false;

				values.push_back(value);
				if(separator == std::string_view::npos) return true;

				text.remove_prefix(separator + 1);
				if(text.empty()) return false;
			}
			return false;
		}

		DataValue meter(lv_obj_t *object)
		{
			AudioMeterWidgetSnapshot snapshot;
			if(!object || !audio_meter_widget_snapshot(object, snapshot)) return nullptr;

			DataValue::Array values;
			for(int channel = 0; channel < snapshot.count; ++channel)
			{
				const auto &value = snapshot.channels[channel];
				values.emplace_back(DataValue::Object{{"valid", value.valid}, {"clipped", value.clipped},
						{"rms", value.rms_db}, {"peak", value.peak_db}, {"held", value.peak_hold_db},
						{"input", value.input_peak_db}, {"input_held", value.input_peak_hold_db},
						{"sample_at", value.sample_at}});
			}
			return DataValue::Object{{"count", snapshot.count}, {"vertical", snapshot.vertical},
				{"labels", snapshot.labels}, {"draws", snapshot.draws}, {"values", std::move(values)},
				{"coords", coordinates(object)},
				{"bars", DataValue::Array{snapshot.bars.x1, snapshot.bars.y1, snapshot.bars.x2, snapshot.bars.y2}},
				{"numbers_mode", snapshot.numbers_mode}, {"bitmap_scale", snapshot.bitmap_scale},
				{"scale_side", snapshot.scale_side}, {"scale_reserve", snapshot.scale_reserve},
				{"axis_inset", snapshot.axis_inset}, {"tick_count", snapshot.tick_count},
				{"number_count", snapshot.number_count}, {"bars_visible", snapshot.bars_visible},
				{"visible", lv_obj_is_visible(object)}};
		}

	}

	void record_ui_loop_timing(uint64_t network_us, uint64_t dock_us, uint64_t lvgl_us)
	{
		loop_timings.network_us += network_us;
		loop_timings.dock_us += dock_us;
		loop_timings.lvgl_us += lvgl_us;
		++loop_timings.loops;
	}

	struct PanelProbe::State
	{
		ProjectService &project;
		ObsController *obs;
		lv_indev_t *pointer{};
		lv_point_t point{};
		bool pressed{}, drag_active{}, capture_active{}, done{true}, aborted{};
		bool has_generation{};
		uint64_t generation{}, pointer_activity{}, started{}, next_sample{}, capture_until{}, last_elapsed{};
		uint32_t screen_generation{}, interval{33}, duration{};
		int32_t row{}, from{}, to{}, target{};
		SliderAxis axis;
		size_t trace_count{};
		std::array<std::array<int64_t, 12>, 128> trace{};

		State(ProjectService &service, ObsController *controller)
		  : project(service), obs(controller)
		{
		}

		~State()
		{
			release(true);
			if(pointer) lv_indev_delete(pointer);
		}

		lv_obj_t *find(int index, const char *suffix)
		{
			const auto id = "input" + std::to_string(index) + suffix;
			return project.find(id.c_str());
		}

		const ObsInput *input(const ObsState &snapshot, int index)
		{
			return index >= 0 &&
			       static_cast<size_t>(index) < snapshot.inputs.size() ? &snapshot.inputs[index] : nullptr;
		}

		bool ensure_pointer()
		{
			if(pointer) return true;

			pointer = lv_indev_create();
			if(!pointer) return false;

			lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
			lv_indev_set_display(pointer, lv_display_get_default());
			lv_indev_set_user_data(pointer, this);
			lv_indev_set_mode(pointer, LV_INDEV_MODE_EVENT);
			lv_indev_set_read_cb(pointer, [](lv_indev_t *device, lv_indev_data_t *data) {
				auto &state = *static_cast<State *>(lv_indev_get_user_data(device));
				data->point = state.point;
				data->state = state.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
			});
			return true;
		}

		void move(int32_t x, int32_t yy, bool down)
		{
			point.x = std::clamp<int32_t>(x, 0, 799);
			point.y = std::clamp<int32_t>(yy, 0, 479);
			pressed = down;
			pointer_activity = ObsController::milliseconds();
			lv_indev_read(pointer);
		}

		void release(bool cancel)
		{
			if(!pointer || !pressed) return;

			if(cancel)
			{
				if(project.display_generation() == screen_generation)
				{
					auto *widget = find(row, "-gain");
					if(widget && lv_obj_has_state(widget, LV_STATE_PRESSED))
						lv_obj_send_event(widget, LV_EVENT_PRESS_LOST, pointer);
				}

				lv_indev_reset(pointer, nullptr);
			}

			pressed = false;
			lv_indev_read(pointer);
		}

		void sample(uint64_t time)
		{
			if(trace_count == trace.size()) return;

			auto *gain = find(row, "-gain");
			auto *shadow = find(row, "-confirmed");
			const auto state = obs ? obs->snapshot() : ObsState{};
			const auto *source = input(state, row);
			AudioMeterWidgetSnapshot display;
			const bool displayed = audio_meter_widget_snapshot(find(row, "-meter"), display) && display.count > 0;
			const auto value = displayed ? display.channels[0] : AudioMeterValue{};
			trace[trace_count++] = {{static_cast<int64_t>(time - started), target,
				gain ? lv_slider_get_value(gain) : -10000, shadow ? lv_slider_get_value(shadow) : -10000,
				source ? static_cast<int64_t>(std::llround(source->gain_db * 10)) : -10000,
				state.busy ? 1 : 0, gain && lv_obj_has_state(gain, LV_STATE_PRESSED) ? 1 : 0,
				refresh_count(), source ? static_cast<int64_t>(std::llround(source->meter_db[0] * 100)) : -10000,
				value.valid ? static_cast<int64_t>(std::llround(value.peak_db * 100)) : -10000,
				value.valid ? static_cast<int64_t>(std::llround(value.peak_hold_db * 100)) : -10000,
				value.valid && value.clipped ? 1 : 0}};
		}

		DataValue snapshot()
		{
			lv_obj_update_layout(project.root());
			const auto state = obs ? obs->snapshot() : ObsState{};
			DataValue::Array rows, controls;
			for(int index = 0; index < 6; ++index)
			{
				auto *gain = find(index, "-gain");
				auto *shadow = find(index, "-confirmed");
				auto *level = find(index, "-meter");
				if(!gain && !level) continue;

				const auto *source = input(state, index);
				auto *label = find(index, "-name");
				auto *mute = find(index, "-mute");
				auto slider = fader(gain, level, mute, find(index, "-gain-db"));
				if(auto *fields = std::get_if<DataValue::Object>(&slider.value))
					fields->emplace("source", DataValue::Object{{"exists", source != nullptr},
							{"active_known", source && source->active_known}, {"active", source && source->active},
							{"showing", source && source->showing}, {"kind", source ? source->kind : ""},
							{"audio_evidence", source ? static_cast<int>(obs_audio_evidence(*source)) : 0},
							{"audio_observed", source && source->audio_observed},
							{"visible", label && lv_obj_is_visible(label)},
							{"palette", level ? DataValue(DataValue::Array{
								lv_color_to_u32(lv_obj_get_style_bg_color_filtered(level, LV_PART_INDICATOR)),
								lv_color_to_u32(lv_obj_get_style_bg_color_filtered(level, LV_PART_SELECTED)),
								lv_color_to_u32(lv_obj_get_style_bg_color_filtered(level,
								LV_PART_KNOB))}) : DataValue(nullptr)}});

				rows.emplace_back(DataValue::Object{{"row", index}, {"name", label ? lv_label_get_text(label) : ""},
						{"gain", gain ? DataValue(lv_slider_get_value(gain)) : DataValue(nullptr)},
						{"shadow", shadow ? DataValue(lv_slider_get_value(shadow)) : DataValue(nullptr)},
						{"confirmed", source ? source->gain_db : -100.0}, {"pending", state.busy},
						{"pressed", gain && lv_obj_has_state(gain, LV_STATE_PRESSED)},
						{"coords", coordinates(gain ? gain : level)}, {"has_controls", gain != nullptr},
						{"min", gain ? DataValue(lv_slider_get_min_value(gain)) : DataValue(nullptr)},
						{"max", gain ? DataValue(lv_slider_get_max_value(gain)) : DataValue(nullptr)},
						{"axis", axis_snapshot(gain)},
						{"shadow_coords", shadow ? DataValue(coordinates(shadow)) : DataValue(nullptr)},
						{"mute_coords", mute ? DataValue(coordinates(mute)) : DataValue(nullptr)},
						{"fader", std::move(slider)},
						{"meter", meter(level)}});
			}
			std::vector<std::string> names{"scene-transition", "details-refresh",
				                           "record-start", "record-pause", "record-resume", "record-stop",
				                           "scene0", "scene1", "scene2", "scene3", "scene4", "scene5",
				                           "scene6", "scene7", "scene8",
				                           "mixer-toggle-faders", "mixer-toggle-meters", "mixer-toggle-mute",
				                           "mixer-toggle-gain",
				                           "mixer-toggle-numbers", "mixer-bitmap-scale", "mixer-maximum",
				                           "fonts-family-roboto",
				                           "fonts-family-montserrat", "fonts-family-bitmap", "fonts-size14",
				                           "fonts-size20", "fonts-size",
				                           "fonts-scale"};
			for(const char *screen : {"console", "audio", "details", "fonts"})
				for(const char *suffix : {"-nav-console", "-nav-audio", "-info", "-nav-fonts"})
					names.emplace_back(std::string(screen) + suffix);
			for(const auto &name : names)
			{
				auto *widget = project.find(name.c_str());
				if(widget)
				{
					DataValue::Object control{{"id", name}, {"coords", coordinates(widget)},
						{"disabled", lv_obj_has_state(widget, LV_STATE_DISABLED)},
						{"visible", lv_obj_is_visible(widget)},
						{"state", static_cast<uint32_t>(lv_obj_get_state(widget))}};
					if(name == "fonts-size" || name == "fonts-scale")
					{
						control.emplace("axis", axis_snapshot(widget));
						control.emplace("min", lv_slider_get_min_value(widget));
						control.emplace("max", lv_slider_get_max_value(widget));
						control.emplace("value", lv_slider_get_value(widget));
					}

					controls.emplace_back(std::move(control));
				}
			}
			DataValue::Object display{{"refreshes", refresh_count()}, {"uptime_ms", ObsController::milliseconds()}};
#ifdef ESP_PLATFORM
			const auto stats = display_refresh_stats();
			display.emplace("areas", stats.areas);
			display.emplace("pixels", stats.pixels);
			display.emplace("flush_wait_us", stats.wait_us);
			display.emplace("max_flush_wait_us", stats.max_wait_us);
			display.emplace("display_core", stats.core);
			display.emplace("frame_count", display_frame_count());
			display.emplace("touch_available", display_touch_available());
			display.emplace("touch_errors", display_touch_errors());
			display.emplace("heap_internal", heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
			display.emplace("heap_min_internal",
			    heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
			display.emplace("stack_min", uxTaskGetStackHighWaterMark(nullptr));
			const auto rssi = station_rssi_stats();
			display.emplace("rssi_samples", rssi.samples);
			display.emplace("rssi_max_gap_us", rssi.max_gap_us);
			display.emplace("network_stack_min", rssi.worker_stack_min);
#endif
			auto profiling = timings();
			if(project.status().displayed_screen == "console" || project.status().displayed_screen == "audio")
				std::get<DataValue::Object>(profiling.value).emplace("scale",
				    meter(project.find(project.status().displayed_screen == "console" ?
				    "console-common-scale" : "mixer-common-scale")));

			return DataValue::Object{{"ok", true}, {"screen", project.status().displayed_screen},
				{"drag_active", drag_active}, {"elapsed", last_elapsed}, {"rows", std::move(rows)},
				{"controls", std::move(controls)}, {"display", std::move(display)}, {"timings", std::move(profiling)},
				{"trace_count", trace_count}, {"done", done}, {"aborted", aborted},
				{"position_min", 0}, {"position_max", gain_position_max}, {"trace_columns", trace_columns()},
				{"trace_missing", -10000},
				{"pointer", DataValue::Array{point.x, point.y, pressed}}};
		}

	};

	PanelProbe::PanelProbe(ProjectService &project, ObsController *obs)
	  : state_(std::make_unique<State>(project, obs))
	{
	}

	PanelProbe::~PanelProbe() = default;

	bool PanelProbe::accepts(const std::string &command)
	{
		return command == "probe" || command.compare(0, 6, "probe:") == 0;
	}

	bool PanelProbe::command(const std::string &command, DataValue &reply, std::string &error)
	{
		auto &state = *state_;
		bool accepted = command == "probe";
		if(command == "probe:cancel")
		{
			state.release(true);
			if(state.capture_active) state.sample(ObsController::milliseconds());

			state.drag_active = state.capture_active = false;
			state.done = state.aborted = accepted = true;
		}

		std::vector<int32_t> values;
		if(parameters(command, "probe:rssi:", values) && values.size() == 1)
		{
#ifdef ESP_PLATFORM
			accepted = station_rssi_interval_ms(static_cast<unsigned>(values[0]));
			if(!accepted) error = "RSSI interval must be between 1 and 20 ms";

#else
			error = "RSSI sampling requires ESP hardware";
#endif
		}
		else if(parameters(command, "probe:pointer:", values) && values.size() == 3)
		{
			if(values[0] >= 0 && values[0] < 800 && values[1] >= 0 && values[1] < 480 &&
			    (values[2] == 0 || values[2] == 1) && state.ensure_pointer())
			{
				if(state.drag_active || state.capture_active)
				{
					state.drag_active = state.capture_active = false;
					state.done = state.aborted = true;
					state.release(true);
				}

				state.screen_generation = state.project.display_generation();
				state.move(values[0], values[1], values[2] == 1);
				accepted = true;
			}
		}
		else
		{
			values.clear();
			const bool drag = parameters(command, "probe:drag:", values) && values.size() == 4;
			if(!drag) values.clear();

			const bool observe = !drag && parameters(command, "probe:observe:", values) && values.size() == 2;
			if(drag || observe)
			{
				const auto snapshot = state.obs ? state.obs->snapshot() : ObsState{};
				const int row = values[0], milliseconds = values[drag ? 3 : 1];
				const bool valid_row = row >= 0 && row < 6;
				auto *gain = valid_row ? state.find(row, "-gain") : nullptr;
				auto *level = valid_row ? state.find(row, "-meter") : nullptr;
				const bool valid_slider = gain && lv_slider_get_min_value(gain) == 0 &&
				    lv_slider_get_max_value(gain) == gain_position_max;
				const bool available = snapshot.ready && (drag ? valid_slider : gain || level) &&
				    (!drag || (!snapshot.streaming && snapshot.recording == RecordState::Stopped &&
				    !lv_obj_has_state(gain, LV_STATE_DISABLED)));
				if(available && milliseconds >= 100 && milliseconds <= (drag ? 3500 : 10000) &&
				    (!drag ||
				    (values[1] >= 0 && values[1] <= gain_position_max &&
				    values[2] >= 0 && values[2] <= gain_position_max &&
				    state.ensure_pointer())))
				{
					state.release(true);
					state.row = row;
					state.started = ObsController::milliseconds();
					state.duration = milliseconds;
					state.interval = drag ? 33u : std::max<uint32_t>(33, (milliseconds + 126) / 127);
					state.capture_until = state.started + milliseconds + (drag ? 600 : 0);
					state.next_sample = state.started + state.interval;
					state.last_elapsed = 0;
					state.trace_count = 0;
					state.drag_active = drag;
					state.capture_active = true;
					state.done = state.aborted = false;
					state.screen_generation = state.project.display_generation();
					state.from = drag ? values[1] : gain ? lv_slider_get_value(gain) : -10000;
					state.to = drag ? values[2] : state.from;
					state.target = state.from;
					if(drag)
					{
						lv_obj_update_layout(state.project.root());
						state.axis = slider_axis(gain);
						const auto point = slider_point(state.axis, state.from);
						state.move(point.x, point.y, true);
					}

					state.sample(state.started);
					accepted = true;
				}
				else error = "Probe requires a valid row, bounded duration, and free ready OBS for drag";
			}
			else
			{
				values.clear();
				if(parameters(command, "probe:trace:", values) && values.size() == 1 && values[0] >= 0 &&
				    static_cast<size_t>(values[0]) <= state.trace_count)
				{
					DataValue::Array records;
					const auto offset = static_cast<size_t>(values[0]);
					for(size_t index = offset; index < std::min(state.trace_count, offset + 32); ++index)
					{
						DataValue::Array record;
						for(const auto value : state.trace[index])
							record.emplace_back(value);
						records.emplace_back(std::move(record));
					}
					reply = DataValue::Object{{"ok", true}, {"offset", offset}, {"total", state.trace_count},
						{"trace", std::move(records)}, {"drag_active", state.drag_active}, {"done", state.done},
						{"aborted", state.aborted}, {"trace_columns", trace_columns()}, {"trace_missing", -10000},
						{"position_min", 0}, {"position_max", gain_position_max}};
					return true;
				}
			}
		}

		if(!accepted && error.empty()) error = "Invalid probe command";

		reply = state.snapshot();
		std::get<DataValue::Object>(reply.value)["ok"] = accepted;
		if(!accepted)
		{
			// Keep rejected snapshots inside the 16-field object contract.
			auto &result = std::get<DataValue::Object>(reply.value);
			result.erase("trace_columns");
			result.emplace("error", error);
		}

		return accepted;
	}

	void PanelProbe::poll(bool connected, uint64_t generation)
	{
		auto &state = *state_;
		const auto time = ObsController::milliseconds();
		const bool changed = state.has_generation && state.generation != generation;
		state.generation = generation;
		state.has_generation = true;
		if(!connected || changed || ((state.drag_active || state.capture_active || state.pressed) &&
		    state.project.display_generation() != state.screen_generation) ||
		    (state.pressed && !state.drag_active && time - state.pointer_activity > 4000))
		{
			state.release(true);
			if(state.capture_active) state.aborted = true;

			state.drag_active = state.capture_active = false;
			state.done = true;
			return;
		}

		if(state.drag_active)
		{
			const auto current = state.obs ? state.obs->snapshot() : ObsState{};
			if(!current.ready || current.streaming || current.recording != RecordState::Stopped)
			{
				state.release(true);
				state.drag_active = state.capture_active = false;
				state.done = state.aborted = true;
				return;
			}

			const auto elapsed = std::min<uint64_t>(time - state.started, state.duration);
			state.target = state.from + static_cast<int32_t>(int64_t(state.to - state.from) *
			    static_cast<int64_t>(elapsed) / state.duration);
			auto *gain = state.find(state.row, "-gain");
			if(gain)
			{
				const auto point = slider_point(state.axis, state.target);
				state.move(point.x, point.y, true);
			}

			if(elapsed == state.duration)
			{
				state.release(false);
				state.drag_active = false;
			}
		}

		if(state.capture_active && time >= state.next_sample)
		{
			state.last_elapsed = time - state.started;
			state.sample(time);
			state.next_sample = time + state.interval;
			if(time >= state.capture_until || state.trace_count == state.trace.size())
			{
				state.capture_active = false;
				state.done = true;
			}
		}
	}

}
