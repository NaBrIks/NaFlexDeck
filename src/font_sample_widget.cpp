// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "font_sample_widget.hpp"
#include "lvgl_cbor/widget_execution.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <new>

extern "C" { LV_FONT_DECLARE(obs_font_20); }

namespace naflexdeck
{
	namespace
	{
		constexpr const char *catalog =
		    R"catalog({"title":"Font specimen","description":"Compare fixed raster fonts, a locally rasterized Roboto Mono TrueType font, and independent one-bit numeric glyphs. Size controls only the TrueType font. Bitmap scale selects 7, 14, or 21 pixel numeric glyphs. All text colors come from MAIN text styles.","preview":{"width":760,"height":220},"defaults":{"text":"Aa 0123456789\n-60 -40 -20 -12 -6 0","family":0,"size":20,"bitmap_scale":2},"methods":[{"alias":"text","opcode":256,"phase":2,"parameters":[{"type":"text","maxBytes":512}]},{"alias":"family","opcode":257,"phase":1,"parameters":[{"type":"int32_t","values":[0,1,2,3,4],"labels":["Roboto Mono raster 20","Montserrat raster 14","Montserrat raster 20","Roboto Mono TrueType","One-bit numerals"]}]},{"alias":"size","opcode":258,"phase":0,"parameters":[{"type":"int32_t","min":8,"max":48}]},{"alias":"bitmap_scale","opcode":259,"phase":0,"parameters":[{"type":"int32_t","min":1,"max":3}]}]})catalog";
		constexpr size_t text_capacity = 512;
		constexpr size_t ttf_cache_entries = 64;

		// Original one-bit numeric glyphs, shared in appearance with audio:meter.
		constexpr uint8_t digit_rows[11][7] = {
			{14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14},
			{14, 17, 1, 2, 4, 8, 31}, {30, 1, 1, 14, 1, 1, 30},
			{2, 6, 10, 18, 31, 2, 2}, {31, 16, 16, 30, 1, 1, 30},
			{14, 16, 16, 30, 17, 17, 14}, {31, 1, 2, 4, 8, 8, 8},
			{14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 1, 14},
			{0, 0, 0, 31, 0, 0, 0}
		};

		struct State
		{
			lv_obj_t *object{};
			lv_font_t *runtime_font{};
			std::array<char, text_capacity + 1> text{};
			int32_t family{}, size{20}, bitmap_scale{2};

			~State()
			{
#if LV_USE_TINY_TTF
				lv_tiny_ttf_destroy(runtime_font);
#endif
			}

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

		const lv_font_t *font(const State &data)
		{
			switch(data.family)
			{
			case 0: return &obs_font_20;
			case 1: return &lv_font_montserrat_14;
			case 2: return &lv_font_montserrat_20;
			case 3: return data.runtime_font;
			default: return nullptr;
			}
		}

		void fill(lv_layer_t *layer, lv_area_t area, lv_color_t color, lv_opa_t opacity)
		{
			area.x1 = std::max(area.x1, layer->_clip_area.x1);
			area.y1 = std::max(area.y1, layer->_clip_area.y1);
			area.x2 = std::min(area.x2, layer->_clip_area.x2);
			area.y2 = std::min(area.y2, layer->_clip_area.y2);
			if(area.x2 < area.x1 || area.y2 < area.y1) return;

			lv_draw_rect_dsc_t descriptor;
			lv_draw_rect_dsc_init(&descriptor);
			descriptor.bg_color = color;
			descriptor.bg_opa = opacity;
			lv_draw_rect(layer, &descriptor, &area);
		}

		void draw_bitmap(lv_obj_t *object, lv_layer_t *layer, const State &data, const lv_area_t &bounds)
		{
			const auto color = lv_obj_get_style_text_color_filtered(object, LV_PART_MAIN);
			const auto opacity = lv_obj_get_style_text_opa(object, LV_PART_MAIN);
			const int scale = data.bitmap_scale;
			int x = bounds.x1, y = bounds.y1;
			const auto *cursor = reinterpret_cast<const uint8_t *>(data.text.data());
			while(*cursor)
			{
				uint32_t character = *cursor++;
				if(character == 0xe2 && cursor[0] == 0x88 && cursor[1] == 0x92)
				{
					character = '-';
					cursor += 2;
				}
				else if(character >= 0x80)
				{
					while((*cursor & 0xc0) == 0x80)
						++cursor;
				}

				if(character == '\n' || x + 5 * scale - 1 > bounds.x2)
				{
					x = bounds.x1;
					y += 9 * scale;
				}

				if(character == '\n') continue;

				if(y + 7 * scale - 1 > bounds.y2) return;

				if(character == '-' || (character >= '0' && character <= '9'))
				{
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

							fill(layer, {x + start * scale, y + row * scale,
							             x + column * scale - 1, y + (row + 1) * scale - 1}, color, opacity);
						}
					}
				}

				x += 6 * scale;
			}
		}

		void draw(lv_event_t *value, const State &data)
		{
			auto *object = data.object;
			auto *layer = lv_event_get_layer(value);
			lv_area_t bounds;
			lv_obj_get_content_coords(object, &bounds);
			if(bounds.x2 < bounds.x1 || bounds.y2 < bounds.y1) return;

			if(data.family == 4)
			{
				draw_bitmap(object, layer, data, bounds);
				return;
			}

			lv_draw_label_dsc_t descriptor;
			lv_draw_label_dsc_init(&descriptor);
			lv_obj_init_draw_label_dsc(object, LV_PART_MAIN, &descriptor);
			descriptor.font = font(data);
			descriptor.text = data.text.data();
			descriptor.text_local = 1;
			lv_draw_label(layer, &descriptor, &bounds);
		}

		void event(lv_event_t *value)
		{
			auto *data = static_cast<State *>(lv_event_get_user_data(value));
			const auto code = lv_event_get_code(value);
			if(code == LV_EVENT_DELETE) delete data;
			else if(code == LV_EVENT_DRAW_MAIN) draw(value, *data);
		}

		lv_obj_t *create(lv_obj_t *parent)
		{
			auto *object = lv_obj_create(parent);
			if(!object) return nullptr;

			auto *data = new(std::nothrow) State;
			if(!data) { lv_obj_delete(object); return nullptr; }

			data->object = object;
			std::strcpy(data->text.data(), "Aa 0123456789\n-60 -40 -20 -12 -6 0");
			lv_obj_add_event_cb(object, event, LV_EVENT_ALL, data);
			static lv_style_t style = [] {
					lv_style_t result;
					lv_style_init(&result);
					lv_style_set_width(&result, 760);
					lv_style_set_height(&result, 220);
					return result;
				}();
			lv_obj_add_style(object, &style, LV_PART_MAIN);
			lv_obj_set_scrollable(object, false);
			lv_obj_set_clickable(object, false);
			return object;
		}

		bool read_text(CborValue &cursor, State &data)
		{
			size_t length;
			if(!cbor_value_is_text_string(&cursor) || !cbor_value_is_length_known(&cursor) ||
			    cbor_value_get_string_length(&cursor, &length) != CborNoError || length > text_capacity) return false;

			std::array<char, text_capacity + 1> replacement{};
			auto next = cursor;
			size_t capacity = replacement.size();
			if(cbor_value_copy_text_string(&cursor, replacement.data(), &capacity, &next) != CborNoError ||
			    std::memchr(replacement.data(), 0, length)) return false;

			data.text = replacement;
			cursor = next;
			return true;
		}

		bool execute(lv_obj_t *object, uint16_t method, CborValue &cursor, lvgl_cbor::WidgetContext &context)
		{
			auto *data = state(object);
			if(!data) return false;

			if(method == 256)
			{
				if(!read_text(cursor, *data)) return false;
			}
			else
			{
				int32_t value;
				if(!lvgl_cbor::execution::consume_argument(cursor, value, context)) return false;

				if(method == 257)
				{
					if(value < 0 || value > 4) return false;

					if(value == data->family) return true;

					if(value == 3)
					{
#if LV_USE_TINY_TTF
						data->runtime_font = lv_tiny_ttf_create_data_ex(naflexdeck_roboto_mono_ttf,
						        naflexdeck_roboto_mono_ttf_size, data->size, LV_FONT_KERNING_NONE, ttf_cache_entries);
						if(!data->runtime_font) return false;

#else
						return false;
#endif
					}
					else if(data->runtime_font)
					{
#if LV_USE_TINY_TTF
						lv_tiny_ttf_destroy(data->runtime_font);
#endif
						data->runtime_font = nullptr;
					}

					data->family = value;
				}
				else if(method == 258)
				{
					if(value < 8 || value > 48) return false;

					if(value == data->size) return true;

#if LV_USE_TINY_TTF
					if(data->runtime_font) lv_tiny_ttf_set_size(data->runtime_font, value);

#endif
					data->size = value;
				}
				else if(method == 259)
				{
					if(value < 1 || value > 3) return false;

					if(value == data->bitmap_scale) return true;

					data->bitmap_scale = value;
				}
				else return false;
			}

			lv_obj_invalidate(object);
			return true;
		}

	}

	void register_font_sample(lvgl_cbor::WidgetRegistry &registry)
	{
		(void)registry.add({258, "font:sample", "font-sample-1", create, execute, catalog, {}, {}, false});
	}

	const char *font_sample_catalog()
	{
		return catalog;
	}

	bool font_sample_widget_snapshot(lv_obj_t *object, FontSampleWidgetSnapshot &snapshot)
	{
		snapshot = {};
		const auto *data = state(object);
		if(!data) return false;

		snapshot.family = data->family;
		snapshot.size = data->size;
		snapshot.bitmap_scale = data->bitmap_scale;
		snapshot.runtime_ttf = data->runtime_font != nullptr;
		snapshot.height = data->family == 4 ? 7 * data->bitmap_scale : lv_font_get_line_height(font(*data));
		snapshot.text_bytes = std::strlen(data->text.data());
		return true;
	}

}
