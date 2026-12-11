// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "audio_fader_widget.hpp"
#include "lvgl_cbor/data_registry.hpp"
#include "lvgl_cbor/widget_execution.hpp"

#include <algorithm>
#include <cmath>
#include <new>
#include <tuple>

namespace naflexdeck
{
	namespace
	{
		constexpr const char *catalog =
		    R"catalog({"title":"Audio gain fader","description":"Normalized 0..1000 gain fader with configurable decibel bounds in tenths. Range changes preserve the current physical gain. KNOB USER_1 is negative gain, the default KNOB is unity, USER_2 is positive gain. SELECTED line styles define the unity marker.","preview":{"width":480,"height":28},"defaults":{"value":1000,"minimum_db":-960,"maximum_db":0,"range":[-960,0],"silence_at_min":true,"orientation":0},"methods":[{"alias":"value","opcode":256,"phase":2,"parameters":[{"type":"int32_t","min":0,"max":1000}]},{"alias":"minimum_db","opcode":257,"phase":0,"parameters":[{"type":"int32_t","min":-1000,"max":260}]},{"alias":"maximum_db","opcode":258,"phase":0,"parameters":[{"type":"int32_t","min":-1000,"max":260}]},{"alias":"range","opcode":259,"phase":0,"constraint":"ascending","parameters":[{"type":"int32_t","min":-1000,"max":260},{"type":"int32_t","min":-1000,"max":260}]},{"alias":"silence_at_min","opcode":260,"phase":0,"parameters":["bool"]},{"alias":"orientation","opcode":261,"phase":0,"parameters":[{"type":"int32_t","values":[0,1,2]}]}],"events":[{"name":"value_changed","value":{"type":"integer","min":0,"max":1000}},{"name":"clicked"},{"name":"ready"},{"name":"long_pressed"}]})catalog";

		struct State
		{
			lv_obj_t *object{};
			GainRange range;
			int32_t requested_minimum{-960}, requested_maximum{};
			bool syncing{};
		};

		void event(lv_event_t *value);

		State *state(lv_obj_t *object)
		{
			if(!object) return nullptr;

			for(uint32_t index = 0; index < lv_obj_get_event_count(object); ++index)
			{
				auto *entry = lv_obj_get_event_dsc(object, index);
				if(!entry || lv_event_dsc_get_cb(entry) != event) continue;

				auto *data = static_cast<State *>(lv_event_dsc_get_user_data(entry));
				return data && data->object == object ? data : nullptr;
			}

			return nullptr;
		}

		bool vertical(lv_obj_t *object)
		{
			const auto orientation = lv_slider_get_orientation(object);
			return orientation == LV_SLIDER_ORIENTATION_VERTICAL ||
			       (orientation == LV_SLIDER_ORIENTATION_AUTO && lv_obj_get_height(object) > lv_obj_get_width(object));
		}

		lv_area_t axis(lv_obj_t *object)
		{
			lv_area_t result;
			lv_obj_get_coords(object, &result);
			result.x1 += lv_obj_get_style_pad_left(object, LV_PART_MAIN);
			result.x2 -= lv_obj_get_style_pad_right(object, LV_PART_MAIN);
			result.y1 += lv_obj_get_style_pad_top(object, LV_PART_MAIN);
			result.y2 -= lv_obj_get_style_pad_bottom(object, LV_PART_MAIN);
			return result;
		}

		int coordinate(lv_obj_t *object, const lv_area_t &area, int position, bool is_vertical)
		{
			// Match the native slider's inclusive indicator length and knob center.
			const int length = is_vertical ? lv_area_get_height(&area) : lv_area_get_width(&area);
			if(length <= 0) return is_vertical ? area.y1 : area.x1;

			const int offset = static_cast<int>(static_cast<int64_t>(length) * position / gain_position_max) - 1;
			if(is_vertical) return std::clamp<int32_t>(area.y2 - offset, area.y1, area.y2);

			const int point = lv_obj_get_style_base_dir(object, LV_PART_MAIN) == LV_BASE_DIR_RTL ?
			    area.x2 - offset : area.x1 + offset;
			return std::clamp<int32_t>(point, area.x1, area.x2);
		}

		void synchronize(lv_obj_t *object, State &data)
		{
			if(data.syncing) return;

			data.syncing = true;
			const int position = lv_slider_get_value(object);
			const auto intent = gain_intent(position, data.range);
			const bool neutral = !intent.silence &&
			    (std::abs(intent.db) <= 0.05 ||
			    (data.range.minimum_db <= 0 && data.range.maximum_db >= 0 &&
			    position == gain_position(0.0, data.range)));
			const lv_state_t desired = neutral ? LV_STATE_DEFAULT :
			    intent.silence || intent.db < 0 ? LV_STATE_USER_1 : LV_STATE_USER_2;
			const auto current = lv_obj_get_state(object);
			const auto signs = static_cast<lv_state_t>(LV_STATE_USER_1 | LV_STATE_USER_2);
			const auto remove = static_cast<lv_state_t>(current & signs & ~desired);
			if(remove != LV_STATE_DEFAULT) lv_obj_remove_state(object, remove);

			if(desired != LV_STATE_DEFAULT && (current & desired) == 0) lv_obj_add_state(object, desired);

			data.syncing = false;
		}

		void set_range(lv_obj_t *object, State &data, const GainRange &range)
		{
			const auto current = gain_intent(lv_slider_get_value(object), data.range);
			data.range = range;
			lv_slider_set_value(object, gain_position(current.db, current.silence, range), LV_ANIM_OFF);
			synchronize(object, data);
			lv_obj_invalidate(object);
		}

		void draw_zero(lv_event_t *value, const State &data)
		{
			if(data.range.minimum_db > 0 || data.range.maximum_db < 0) return;

			auto *object = data.object;
			const auto area = axis(object);
			if(area.x2 < area.x1 || area.y2 < area.y1) return;

			lv_draw_line_dsc_t descriptor;
			lv_draw_line_dsc_init(&descriptor);
			// SELECTED is unused by the native slider. LVGL 9.6 has no TICKS part.
			// The screen's styles own every marker property, including its color.
			lv_obj_init_draw_line_dsc(object, LV_PART_SELECTED, &descriptor);
			if(descriptor.width <= 0 || descriptor.opa == LV_OPA_TRANSP) return;

			const bool is_vertical = vertical(object);
			const int point = coordinate(object, area, gain_position(0.0, data.range), is_vertical);
			if(is_vertical)
			{
				descriptor.p1 = {area.x1, point};
				descriptor.p2 = {area.x2, point};
			}
			else
			{
				descriptor.p1 = {point, area.y1};
				descriptor.p2 = {point, area.y2};
			}

			lv_draw_line(lv_event_get_layer(value), &descriptor);
		}

		void event(lv_event_t *value)
		{
			auto *data = static_cast<State *>(lv_event_get_user_data(value));
			const auto code = lv_event_get_code(value);
			if(code == LV_EVENT_DELETE) delete data;
			else if(code == LV_EVENT_VALUE_CHANGED) synchronize(data->object, *data);
			else if(code == LV_EVENT_DRAW_MAIN) draw_zero(value, *data);
		}

		lv_obj_t *create(lv_obj_t *parent)
		{
			auto *object = lv_slider_create(parent);
			if(!object) return nullptr;

			auto *data = new(std::nothrow) State;
			if(!data) { lv_obj_delete(object); return nullptr; }

			data->object = object;
			lv_obj_add_event_cb(object, event, LV_EVENT_ALL, data);
			lv_obj_set_scrollable(object, false);
			static lv_style_t style = [] {
					lv_style_t result;
					lv_style_init(&result);
					lv_style_set_width(&result, 480);
					lv_style_set_height(&result, 28);
					return result;
				}();
			lv_obj_add_style(object, &style, LV_PART_MAIN);
			lv_slider_set_range(object, 0, gain_position_max);
			lv_slider_set_value(object, gain_position_max, LV_ANIM_OFF);
			synchronize(object, *data);
			return object;
		}

		bool execute(lv_obj_t *object, uint16_t method, CborValue &cursor, lvgl_cbor::WidgetContext &context)
		{
			auto *data = state(object);
			if(!data) return false;

			if(method == 259)
			{
				std::tuple<int32_t, int32_t> values;
				if(!lvgl_cbor::execution::read_arguments(cursor, values, context, std::make_index_sequence<2>{}))
					return false;

				const auto minimum = std::get<0>(values), maximum = std::get<1>(values);
				const GainRange range{minimum / 10.0, maximum / 10.0, data->range.silence_at_min};
				if(!gain_range_valid(range)) return false;

				data->requested_minimum = minimum;
				data->requested_maximum = maximum;
				set_range(object, *data, range);
				return true;
			}

			if(method == 260)
			{
				bool value;
				if(!lvgl_cbor::execution::consume_argument(cursor, value, context)) return false;

				auto range = data->range;
				range.silence_at_min = value;
				set_range(object, *data, range);
				return true;
			}

			if(method != 256 && method != 257 && method != 258 && method != 261) return false;

			int32_t value;
			if(!lvgl_cbor::execution::consume_argument(cursor, value, context)) return false;

			if(method == 256)
			{
				if(value < 0 || value > gain_position_max) return false;

				lv_slider_set_value(object, value, LV_ANIM_OFF);
				synchronize(object, *data);
			}
			else if(method == 261)
			{
				if(value < 0 || value > 2) return false;

				lv_slider_set_orientation(object, value == 0 ? LV_SLIDER_ORIENTATION_AUTO :
				    value == 1 ? LV_SLIDER_ORIENTATION_HORIZONTAL : LV_SLIDER_ORIENTATION_VERTICAL);
				lv_obj_invalidate(object);
			}
			else
			{
				if(value < -1000 || value > 260) return false;

				if(method == 257) data->requested_minimum = value;
				else data->requested_maximum = value;

				const GainRange range{data->requested_minimum / 10.0,
					                  data->requested_maximum / 10.0, data->range.silence_at_min};
				// Separate bindings can arrive in either order. Keep the last valid
				// active range until both requested bounds form an ascending pair.
				if(gain_range_valid(range)) set_range(object, *data, range);
			}

			return true;
		}

		bool read_event(lv_obj_t *object, lv_event_t *event_value, lvgl_cbor::DataValue &value)
		{
			if(lv_event_get_code(event_value) != LV_EVENT_VALUE_CHANGED || !state(object)) return false;

			value = lv_slider_get_value(object);
			return true;
		}

	}

	void register_audio_fader(lvgl_cbor::WidgetRegistry &registry)
	{
		(void)registry.add({257, "audio:fader", "audio-fader-1", create, execute, catalog, read_event, {}, false});
	}

	const char *audio_fader_catalog()
	{
		return catalog;
	}

	GainRange audio_fader_range(lv_obj_t *object)
	{
		const auto *data = state(object);
		return data ? data->range : GainRange{};
	}

	void audio_fader_sync(lv_obj_t *object)
	{
		if(auto *data = state(object)) synchronize(object, *data);
	}

	bool audio_fader_widget_snapshot(lv_obj_t *object, AudioFaderWidgetSnapshot &snapshot)
	{
		snapshot = {};
		const auto *data = state(object);
		if(!data) return false;

		snapshot.range = data->range;
		snapshot.position = lv_slider_get_value(object);
		snapshot.intent = gain_intent(snapshot.position, data->range);
		snapshot.axis = axis(object);
		snapshot.vertical = vertical(object);
		snapshot.zero_visible = data->range.minimum_db <= 0 && data->range.maximum_db >= 0;
		snapshot.zero_position = gain_position(0.0, data->range);
		snapshot.zero_coordinate = coordinate(object, snapshot.axis, snapshot.zero_position, snapshot.vertical);
		return true;
	}

}
