// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "audio_meter_widget.hpp"
#include "ui/palette.generated.hpp"
#include "audio_meter.hpp"
#include "lvgl_cbor/widget_execution.hpp"

#include <array>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <new>
#include <tuple>

namespace naflexdeck
{
	namespace
	{
		constexpr const char *catalog =
		    R"catalog({"title":"Audio level meter","preview":{"width":480,"height":54},"defaults":{"reading":[0,0,-10000,-10000,-10000,-10000,-10000,-10000],"orientation":0,"labels":true,"decay":2353,"numbers_mode":1,"ticks":[-60,-54,-48,-42,-36,-30,-24,-18,-12,-6,0],"numbers":[-60,-54,-48,-42,-36,-30,-24,-18,-12,-6,0],"scale_side":0,"bitmap_scale":1,"scale_reserve":0,"axis_inset":0,"bars_visible":true},"methods":[{"alias":"reading","opcode":256,"parameters":[{"type":"int32_t","min":0,"max":2147483647},{"type":"int32_t","min":0,"max":2},{"type":"int32_t","min":-10000,"max":2600},{"type":"int32_t","min":-10000,"max":2600},{"type":"int32_t","min":-10000,"max":2600},{"type":"int32_t","min":-10000,"max":2600},{"type":"int32_t","min":-10000,"max":2600},{"type":"int32_t","min":-10000,"max":2600}]},{"alias":"orientation","opcode":257,"parameters":[{"type":"int32_t","values":[0,1]}]},{"alias":"labels","opcode":258,"parameters":["bool"]},{"alias":"decay","opcode":259,"parameters":[{"type":"int32_t","min":1,"max":10000}]},{"alias":"numbers_mode","opcode":260,"parameters":[{"type":"int32_t","values":[0,1,2]}]},{"alias":"ticks","opcode":261,"parameters":[{"type":"array","minItems":0,"maxItems":32,"items":{"type":"int32_t","min":-60,"max":0}}]},{"alias":"numbers","opcode":262,"parameters":[{"type":"array","minItems":0,"maxItems":16,"items":{"type":"int32_t","min":-60,"max":0}}]},{"alias":"scale_side","opcode":263,"parameters":[{"type":"int32_t","values":[0,1,2]}]},{"alias":"bitmap_scale","opcode":264,"parameters":[{"type":"int32_t","min":1,"max":3}]},{"alias":"scale_reserve","opcode":265,"parameters":[{"type":"int32_t","min":0,"max":96}]},{"alias":"axis_inset","opcode":266,"parameters":[{"type":"int32_t","min":0,"max":64}]},{"alias":"bars_visible","opcode":268,"parameters":["bool"]}]})catalog";

		struct State
		{
			lv_obj_t *object{};
			lv_timer_t *timer{};
			std::array<AudioMeter, 2> meters{{AudioMeter{}, AudioMeter{}}};
			std::array<int32_t, 32> ticks{{-60, -54, -48, -42, -36, -30, -24, -18, -12, -6, 0}};
			std::array<int32_t, 16> numbers{{-60, -54, -48, -42, -36, -30, -24, -18, -12, -6, 0}};
			size_t tick_count{11}, number_count{11};
			int32_t numbers_mode{1}, bitmap_scale{1}, scale_side{}, scale_reserve{}, axis_inset{};
			int32_t sequence{}, channels{}, decay{2353};
			bool has_sequence{}, vertical{}, labels{true}, active{};
			bool bars_visible{true};
			bool clock_started{};
			uint32_t last_tick{};
			uint32_t draws{};
			uint64_t clock{};

			~State()
			{
				if(timer) lv_timer_delete(timer);
			}

			uint64_t now()
			{
				const auto tick = lv_tick_get();
				if(clock_started) clock += static_cast<uint32_t>(tick - last_tick);
				else { clock = tick; clock_started = true; }

				last_tick = tick;
				return clock;
			}

		};

		State &state(lv_obj_t *object)
		{
			return *static_cast<State *>(lv_obj_get_user_data(object));
		}

		// Original 5x7 one-bit glyphs. Numeric scales never require a panel font
		// unless the caller explicitly selects numbers_mode 2.
		constexpr uint8_t digit_rows[11][7] = {
			{14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14},
			{14, 17, 1, 2, 4, 8, 31}, {30, 1, 1, 14, 1, 1, 30},
			{2, 6, 10, 18, 31, 2, 2}, {31, 16, 16, 30, 1, 1, 30},
			{14, 16, 16, 30, 17, 17, 14}, {31, 1, 2, 4, 8, 8, 8},
			{14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 1, 14},
			{0, 0, 0, 31, 0, 0, 0}
		};

		struct Geometry
		{
			lv_area_t bounds{}, bars{};
			const lv_font_t *font{};
			int number_width{}, number_height{}, lane{};
			bool numbers{};
		};

		int bitmap_width(const char *value, int scale)
		{
			int length{};
			while(value[length])
				++length;

			return length ? (length * 6 - 1) * scale : 0;
		}

		Geometry geometry(lv_obj_t *object, const State &data)
		{
			Geometry result;
			lv_obj_get_content_coords(object, &result.bounds);
			result.bars = result.bounds;
			result.numbers = data.labels && data.numbers_mode != 0 && data.number_count != 0;
			if(result.numbers)
			{
				if(data.numbers_mode == 2)
				{
					result.font = lv_obj_get_style_text_font(object, LV_PART_MAIN);
					result.number_height = lv_font_get_line_height(result.font);
				}
				else result.number_height = 7 * data.bitmap_scale;

				for(size_t index = 0; index < data.number_count; ++index)
				{
					char label[8];
					std::snprintf(label, sizeof(label), "%d", static_cast<int>(data.numbers[index]));
					int width = bitmap_width(label, data.bitmap_scale);
					if(result.font)
					{
						lv_point_t size;
						lv_text_get_size(&size, label, result.font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
						width = size.x;
					}

					result.number_width = std::max(result.number_width, width);
				}
			}

			if(data.bars_visible)
			{
				const int minimum_lane = result.numbers ?
				    (data.vertical ? result.number_width : result.number_height) + 6 : data.tick_count ? 5 : 0;
				result.lane = data.scale_reserve ? data.scale_reserve : minimum_lane;
				if(data.vertical)
				{
					if(data.scale_side != 0) result.bars.x1 += result.lane;

					if(data.scale_side != 1) result.bars.x2 -= result.lane;
				}
				else
				{
					if(data.scale_side != 0) result.bars.y1 += result.lane;

					if(data.scale_side != 1) result.bars.y2 -= result.lane;
				}
			}

			if(data.vertical)
			{
				const int inset = std::min<int32_t>(data.axis_inset,
				        std::max<int32_t>(0, (result.bars.y2 - result.bars.y1) / 2));
				result.bars.y1 += inset;
				result.bars.y2 -= inset;
			}
			else
			{
				const int inset = std::min<int32_t>(data.axis_inset,
				        std::max<int32_t>(0, (result.bars.x2 - result.bars.x1) / 2));
				result.bars.x1 += inset;
				result.bars.x2 -= inset;
			}

			return result;
		}

		void invalidate_reading(lv_obj_t *object)
		{
			const auto &data = state(object);
			if(!data.bars_visible) return;

			const auto bars = geometry(object, data).bars;

			if(bars.x2 >= bars.x1 && bars.y2 >= bars.y1) (void)lv_obj_invalidate_area(object, &bars);
		}

		lv_color_t paint(lv_obj_t *object, lv_part_t part, uint32_t fallback)
		{
			const auto selector = static_cast<lv_style_selector_t>(part) |
			    static_cast<lv_style_selector_t>(lv_obj_get_state(object));
			if(lv_obj_has_style_prop(object, selector, LV_STYLE_BG_COLOR))
				return lv_obj_get_style_bg_color_filtered(object, part);

			lv_style_value_t color{};
			color.color = lv_color_hex(fallback);
			return lv_obj_style_apply_color_filter(object, part, color).color;
		}

		void rectangle(lv_layer_t *layer, lv_area_t area, lv_color_t color)
		{
			if(area.x2 < area.x1 || area.y2 < area.y1) return;

			area.x1 = std::max(area.x1, layer->_clip_area.x1);
			area.y1 = std::max(area.y1, layer->_clip_area.y1);
			area.x2 = std::min(area.x2, layer->_clip_area.x2);
			area.y2 = std::min(area.y2, layer->_clip_area.y2);
			if(area.x2 < area.x1 || area.y2 < area.y1) return;

			lv_draw_rect_dsc_t descriptor;
			lv_draw_rect_dsc_init(&descriptor);
			descriptor.bg_color = color;
			descriptor.bg_opa = LV_OPA_COVER;
			lv_draw_rect(layer, &descriptor, &area);
		}

		void text(lv_layer_t *layer, const char *value, lv_area_t area, lv_color_t color,
		    const lv_font_t *font, lv_text_align_t alignment)
		{
			lv_draw_label_dsc_t descriptor;
			lv_draw_label_dsc_init(&descriptor);
			descriptor.text = value;
			descriptor.text_local = 1;
			descriptor.font = font;
			descriptor.color = color;
			descriptor.align = alignment;
			lv_draw_label(layer, &descriptor, &area);
		}

		void bitmap_text(lv_layer_t *layer, const char *value, int x, int y, int scale, lv_color_t color)
		{
			for(size_t index = 0; value[index]; ++index)
			{
				const auto character = value[index];
				if(character != '-' && (character < '0' || character > '9')) continue;

				const auto *rows = digit_rows[character == '-' ? 10 : character - '0'];
				for(int row = 0; row < 7; ++row)
				{
					int column{};
					while(column < 5)
					{
						if((rows[row] & (1 << (4 - column))) == 0) { ++column; continue; }

						const int start = column++;
						while(column < 5 && (rows[row] & (1 << (4 - column))) != 0)
							++column;

						rectangle(layer, {x + start * scale, y + row * scale,
						                  x + column * scale - 1, y + (row + 1) * scale - 1}, color);
					}
				}

				x += 6 * scale;
			}
		}

		int position(double db, const lv_area_t &area, bool vertical)
		{
			const double fraction = (std::clamp(db, -60.0, 0.0) + 60) / 60;
			return vertical ? area.y2 - static_cast<int>(std::lround(fraction * (area.y2 - area.y1))) :
			       area.x1 + static_cast<int>(std::lround(fraction * (area.x2 - area.x1)));
		}

		void draw_scale(lv_layer_t *layer, const State &data, const Geometry &layout, lv_color_t color)
		{
			const auto &bars = layout.bars;
			const auto &bounds = layout.bounds;
			for(int side = 0; side < 2; ++side)
			{
				if(data.scale_side != 2 && data.scale_side != side) continue;

				const bool leading = side == 1;
				for(size_t index = 0; index < data.tick_count; ++index)
				{
					const int point = position(data.ticks[index], bars, data.vertical);
					if(data.vertical)
					{
						const int edge = data.bars_visible ? (leading ? bars.x1 - 4 : bars.x2 + 1) :
						    (leading ? bounds.x1 : bounds.x2 - 3);
						rectangle(layer, {edge, point, edge + 3, point}, color);
					}
					else
					{
						const int edge = data.bars_visible ? (leading ? bars.y1 - 4 : bars.y2 + 1) :
						    (leading ? bounds.y1 : bounds.y2 - 3);
						rectangle(layer, {point, edge, point, edge + 3}, color);
					}
				}

				if(!layout.numbers || (!data.bars_visible && side != (data.scale_side == 1 ? 1 : 0))) continue;

				for(size_t index = 0; index < data.number_count; ++index)
				{
					char label[8];
					std::snprintf(label, sizeof(label), "%d", static_cast<int>(data.numbers[index]));
					int width = bitmap_width(label, data.bitmap_scale);
					const int height = layout.number_height;
					if(layout.font)
					{
						lv_point_t size;
						lv_text_get_size(&size, label, layout.font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
						width = size.x;
					}

					if(width > lv_area_get_width(&bounds) || height > lv_area_get_height(&bounds)) continue;

					const int point = position(data.numbers[index], bars, data.vertical);
					int x, y;
					if(data.vertical)
					{
						x = data.bars_visible ? (leading ? bars.x1 - 5 - width : bounds.x2 - width + 1) :
						    bounds.x1 + (lv_area_get_width(&bounds) - width) / 2;
						y = std::clamp<int32_t>(point - height / 2, bounds.y1, bounds.y2 - height + 1);
					}
					else
					{
						x = std::clamp<int32_t>(point - width / 2, bounds.x1, bounds.x2 - width + 1);
						y = data.bars_visible ? (leading ? bars.y1 - 5 - height : bars.y2 + 6) :
						    bounds.y1 + (lv_area_get_height(&bounds) - height) / 2;
					}

					if(layout.font)
						text(layer, label, {x, y, x + width - 1, y + height - 1}, color,
						    layout.font, LV_TEXT_ALIGN_LEFT);
					else bitmap_text(layer, label, x, y, data.bitmap_scale, color);
				}
			}
		}

		lv_area_t interval(const lv_area_t &area, bool vertical, double low, double high)
		{
			const int a = position(low, area, vertical), b = position(high, area, vertical);
			return vertical ? lv_area_t{area.x1, b, area.x2, a} : lv_area_t{a, area.y1, b, area.y2};
		}

		void marker(lv_layer_t *layer, const lv_area_t &area, bool vertical, double db,
		    lv_color_t color, int thickness = 2, bool short_mark = false)
		{
			const auto p = position(db, area, vertical);
			if(vertical)
				rectangle(layer, {area.x1, std::max<int32_t>(area.y1, p - thickness + 1),
				                  short_mark ? std::min<int32_t>(area.x2, area.x1 + 3) : area.x2, p}, color);
			else
				rectangle(layer, {p, short_mark ? std::max<int32_t>(area.y1, area.y2 - 3) : area.y1,
				                  std::min<int32_t>(area.x2, p + thickness - 1), area.y2}, color);
		}

		void draw_channel(lv_obj_t *object, lv_layer_t *layer, const lv_area_t &area,
		    const AudioMeterValue &value, bool vertical)
		{
			const auto background = paint(object, LV_PART_MAIN, palette_tokens::canvas);
			const std::array<lv_color_t, 3> colors{{paint(object, LV_PART_INDICATOR, palette_tokens::signalGood),
				paint(object, LV_PART_SELECTED, palette_tokens::signalWarning),
				paint(object, LV_PART_KNOB, palette_tokens::signalClip)}};
			constexpr double boundaries[]{-60, -20, -9, 0};
			for(size_t zone = 0; zone < colors.size(); ++zone)
			{
				rectangle(layer, interval(area, vertical, boundaries[zone], boundaries[zone + 1]),
				    lv_color_mix(colors[zone], background, 66));
				if(value.valid && value.peak_db > boundaries[zone])
					rectangle(layer, interval(area, vertical, boundaries[zone],
					    std::min(value.peak_db, boundaries[zone + 1])), colors[zone]);
			}

			if(!value.valid) return;

			const auto foreground = lv_obj_get_style_text_color_filtered(object, LV_PART_MAIN);
			const auto held_color = colors[value.peak_hold_db >= -9 ? 2 : value.peak_hold_db >= -20 ? 1 : 0];
			marker(layer, area, vertical, value.peak_hold_db, held_color);
			marker(layer, area, vertical, value.rms_db, background, 3);
			marker(layer, area, vertical, value.input_peak_hold_db, foreground, 2, true);
			if(value.clipped)
			{
				const lv_area_t clip = vertical ?
				    lv_area_t{area.x1, area.y1, area.x2, std::min<int32_t>(area.y2, area.y1 + 3)} :
				lv_area_t{std::max<int32_t>(area.x1, area.x2 - 3), area.y1, area.x2, area.y2};
				rectangle(layer, clip, colors[2]);
			}
		}

		void draw(lv_event_t *event)
		{
			auto *object = lv_event_get_target_obj(event);
			auto &data = state(object);
			++data.draws;
			auto *layer = lv_event_get_layer(event);
			const auto layout = geometry(object, data);
			const auto foreground = lv_obj_get_style_text_color_filtered(object, LV_PART_MAIN);
			const auto &bars = layout.bars;

			if(bars.x2 < bars.x1 || bars.y2 < bars.y1) return;

			if(!data.bars_visible)
			{
				draw_scale(layer, data, layout, foreground);
				return;
			}

			const int channels = std::max<int32_t>(1, data.channels);
			const int extent = data.vertical ? lv_area_get_width(&bars) : lv_area_get_height(&bars);
			const int channel_extent = std::max<int32_t>(1, (extent - (channels - 1) * 2) / channels);
			for(int index = 0; index < channels; ++index)
			{
				lv_area_t area = bars;
				if(data.vertical)
				{
					area.x1 += index * (channel_extent + 2);
					area.x2 = std::min<int32_t>(bars.x2, area.x1 + channel_extent - 1);
				}
				else
				{
					area.y1 += index * (channel_extent + 2);
					area.y2 = std::min<int32_t>(bars.y2, area.y1 + channel_extent - 1);
				}

				draw_channel(object, layer, area, data.meters[index].current(), data.vertical);
			}

			draw_scale(layer, data, layout, foreground);
		}

		struct ChannelRaster
		{
			bool valid{}, clipped{};
			int peak{}, rms{}, held{}, input_held{}, fill_zones{}, held_zone{};

			bool operator==(const ChannelRaster &other) const
			{
				return std::tie(valid, clipped, peak, rms, held, input_held, fill_zones, held_zone) ==
				       std::tie(other.valid, other.clipped, other.peak, other.rms, other.held, other.input_held,
				           other.fill_zones, other.held_zone);
			}

		};

		struct Raster
		{
			int channels{};
			std::array<ChannelRaster, 2> values;

			bool operator==(const Raster &other) const
			{
				return channels == other.channels && values == other.values;
			}

		};

		Raster raster(const State &data, const lv_area_t &bars)
		{
			// Fresh samples still advance the model. Only changes in the actual
			// integer raster or its color zones need another draw task.
			Raster result;
			result.channels = data.channels;
			for(int index = 0; index < data.channels; ++index)
			{
				const auto &value = data.meters[index].current();
				auto &pixels = result.values[index];
				pixels.valid = value.valid;
				if(!value.valid) continue;

				pixels.clipped = value.clipped;
				pixels.peak = position(value.peak_db, bars, data.vertical);
				pixels.rms = position(value.rms_db, bars, data.vertical);
				pixels.held = position(value.peak_hold_db, bars, data.vertical);
				pixels.input_held = position(value.input_peak_hold_db, bars, data.vertical);
				pixels.fill_zones = (value.peak_db > -60) + (value.peak_db > -20) + (value.peak_db > -9);
				pixels.held_zone = value.peak_hold_db >= -9 ? 2 : value.peak_hold_db >= -20 ? 1 : 0;
			}

			return result;
		}

		void tick(lv_timer_t *timer)
		{
			auto &data = *static_cast<State *>(lv_timer_get_user_data(timer));
			if(!data.active || !data.bars_visible || !lv_obj_is_visible(data.object)) return;

			const auto bars = geometry(data.object, data).bars;
			const auto before = raster(data, bars);
			const auto now = data.now();
			for(auto &meter : data.meters)
				(void)meter.tick(now);

			if(!(before == raster(data, bars))) invalidate_reading(data.object);
		}

		lv_obj_t *create(lv_obj_t *parent)
		{
			auto *object = lv_obj_create(parent);
			if(!object) return nullptr;

			auto *data = new(std::nothrow) State{};
			if(!data) { lv_obj_delete(object); return nullptr; }

			lv_obj_remove_style_all(object);
			lv_obj_set_user_data(object, data);
			lv_obj_add_event_cb(object, [](lv_event_t *event) {
				delete static_cast<State *>(lv_event_get_user_data(event));
			}, LV_EVENT_DELETE, data);
			lv_obj_set_scrollable(object, false);
			lv_obj_set_clickable(object, false);
			static lv_style_t style = [] {
					lv_style_t result;
					lv_style_init(&result);
					lv_style_set_width(&result, 480);
					lv_style_set_height(&result, 54);
					lv_style_set_pad_all(&result, 0);
					lv_style_set_border_width(&result, 0);
					lv_style_set_bg_opa(&result, LV_OPA_TRANSP);
					lv_style_set_bg_color(&result, lv_color_hex(palette_tokens::canvas));
					lv_style_set_text_color(&result, lv_color_hex(palette_tokens::meterTextFallback));
					return result;
				}();
			lv_obj_add_style(object, &style, LV_PART_MAIN);
			data->object = object;
			data->timer = lv_timer_create(tick, 33, data);
			if(!data->timer) { lv_obj_delete(object); return nullptr; }

			lv_timer_pause(data->timer);
			lv_obj_add_event_cb(object, draw, LV_EVENT_DRAW_MAIN, nullptr);
			return object;
		}

		void activate(lv_obj_t *object, bool active)
		{
			auto &data = state(object);
			data.active = active;
			if(active)
			{
				const auto now = data.now();
				for(auto &meter : data.meters)
					(void)meter.tick(now);

				lv_timer_resume(data.timer);
				lv_obj_invalidate(object);
			}
			else lv_timer_pause(data.timer);
		}

		template<size_t Capacity>
		bool read_positions(CborValue &cursor, std::array<int32_t, Capacity> &positions, size_t &count)
		{
			CborValue next = cursor, item;
			size_t length;
			if(!cbor_value_is_array(&next) || !cbor_value_is_length_known(&next) ||
			    cbor_value_get_array_length(&next, &length) != CborNoError || length > Capacity ||
			    cbor_value_enter_container(&next, &item) != CborNoError) return false;

			std::array<int32_t, Capacity> replacement{};
			for(size_t index = 0; index < length; ++index)
			{
				int64_t value;
				if(!lvgl_cbor::execution::read_integer(item, value) || value < -60 || value > 0 ||
				    cbor_value_advance_fixed(&item) != CborNoError) return false;

				replacement[index] = static_cast<int32_t>(value);
			}

			if(!cbor_value_at_end(&item) || cbor_value_leave_container(&next, &item) != CborNoError) return false;

			positions = replacement;
			count = length;
			cursor = next;
			return true;
		}

		bool execute(lv_obj_t *object, uint16_t method, CborValue &cursor, lvgl_cbor::WidgetContext &context)
		{
			auto &data = state(object);
			bool redraw{};
			if(method == 256)
			{
				std::tuple<int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t> values;
				if(!lvgl_cbor::execution::read_arguments(cursor, values, context, std::make_index_sequence<8>{}))
					return false;

				const auto sequence = std::get<0>(values), channels = std::get<1>(values);
				const std::array<int32_t, 6> readings{{std::get<2>(values), std::get<3>(values), std::get<4>(values),
					std::get<5>(values), std::get<6>(values), std::get<7>(values)}};
				if(sequence < 0 || channels < 0 || channels > 2 ||
				    std::any_of(readings.begin(), readings.end(), [](int32_t value) {
					return value < -10000 || value > 2600;
				}))
					return false;

				const auto bars = geometry(object, data).bars;
				const auto before = raster(data, bars);
				if(channels == 0)
				{
					if(data.channels == 0 && !data.has_sequence) return true;

					for(auto &meter : data.meters)
						meter.reset();

					data.channels = 0;
				}
				else if(data.has_sequence && sequence == data.sequence) return true;
				else
				{
					const auto now = data.now();
					for(int index = 0; index < 2; ++index)
					{
						if(index < channels)
							data.meters[index].push(now, readings[index * 3] / 100.0,
							    readings[index * 3 + 1] / 100.0, readings[index * 3 + 2] / 100.0);
						else data.meters[index].reset();
					}

					data.channels = channels;
				}

				data.has_sequence = channels != 0;
				data.sequence = sequence;
				redraw = !(before == raster(data, bars));
			}
			else if(method == 258 || method == 268)
			{
				bool value;
				if(!lvgl_cbor::execution::consume_argument(cursor, value, context)) return false;

				if(method == 258) data.labels = value;
				else data.bars_visible = value;
			}
			else if(method == 261)
			{
				if(!read_positions(cursor, data.ticks, data.tick_count)) return false;
			}
			else if(method == 262)
			{
				if(!read_positions(cursor, data.numbers, data.number_count)) return false;
			}
			else if(method == 257 || method == 259 || method == 260 || (method >= 263 && method <= 266))
			{
				int32_t value;
				if(!lvgl_cbor::execution::consume_argument(cursor, value, context)) return false;

				if(method == 257)
				{
					if(value < 0 || value > 1) return false;

					data.vertical = value == 1;
				}
				else if(method == 259)
				{
					if(value < 1 || value > 10000) return false;

					AudioMeterSettings settings;
					settings.decay_db_per_second = value / 100.0;
					for(auto &meter : data.meters)
						meter = AudioMeter(settings);

					data.decay = value;
					data.has_sequence = false;
				}
				else if(method == 260)
				{
					if(value < 0 || value > 2) return false;

					data.numbers_mode = value;
				}
				else if(method == 263)
				{
					if(value < 0 || value > 2) return false;

					data.scale_side = value;
				}
				else if(method == 264)
				{
					if(value < 1 || value > 3) return false;

					data.bitmap_scale = value;
				}
				else if(method == 265)
				{
					if(value < 0 || value > 96) return false;

					data.scale_reserve = value;
				}
				else
				{
					if(value < 0 || value > 64) return false;

					data.axis_inset = value;
				}
			}
			else return false;

			if(method == 256)
			{
				if(redraw) invalidate_reading(object);
			}
			else lv_obj_invalidate(object);

			return true;
		}

	}

	const char *audio_meter_catalog()
	{
		return catalog;
	}

	bool audio_meter_widget_snapshot(lv_obj_t *object, AudioMeterWidgetSnapshot &snapshot)
	{
		snapshot = {};
		if(!object) return false;

		// Recognize the private draw callback before interpreting user_data.
		// An ordinary LVGL object can carry unrelated application data.
		for(uint32_t index = 0; index < lv_obj_get_event_count(object); ++index)
		{
			auto *entry = lv_obj_get_event_dsc(object, index);
			if(!entry || lv_event_dsc_get_cb(entry) != draw) continue;

			const auto *data = static_cast<const State *>(lv_obj_get_user_data(object));
			if(!data || data->object != object) return false;

			for(size_t channel = 0; channel < data->meters.size(); ++channel)
				snapshot.channels[channel] = data->meters[channel].current();
			snapshot.count = data->channels;
			snapshot.vertical = data->vertical;
			snapshot.labels = data->labels;
			snapshot.draws = data->draws;
			snapshot.bars = geometry(object, *data).bars;
			snapshot.numbers_mode = data->numbers_mode;
			snapshot.bitmap_scale = data->bitmap_scale;
			snapshot.scale_side = data->scale_side;
			snapshot.scale_reserve = data->scale_reserve;
			snapshot.axis_inset = data->axis_inset;
			snapshot.tick_count = static_cast<int>(data->tick_count);
			snapshot.number_count = static_cast<int>(data->number_count);
			snapshot.bars_visible = data->bars_visible;
			return true;
		}
		return false;
	}

	void register_audio_meter(lvgl_cbor::WidgetRegistry &registry)
	{
		(void)registry.add({256, "audio:meter", "audio-meter-1", create, execute, catalog, {}, activate, true});
	}

}
