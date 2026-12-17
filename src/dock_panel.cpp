// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "dock.hpp"
#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstring>
#include <iterator>
#ifdef ESP_PLATFORM
#include <esp_mac.h>
#include <nvs.h>
#include <nvs_flash.h>
#endif

namespace naflexdeck
{
	using namespace lvgl_cbor;
	namespace
	{
		// Covers a row as tall as the whole LCD7 while keeping every row position in LVGL range.
		constexpr int32_t max_row_pitch = 512;
		constexpr size_t max_scroll_rows = (LV_COORD_MAX - max_row_pitch) / max_row_pitch;
		constexpr int32_t min_scroll_thumb = 32;

		int32_t chat_list_height(size_t rows, int32_t pitch, int32_t gap)
		{
			return rows && pitch ? static_cast<int32_t>(rows * pitch) - gap : 0;
		}

		struct ChatScrollGeometry
		{
			ChatScrollGeometry(lv_obj_t *list, lv_obj_t *track, int32_t content)
			{
				page = lv_obj_get_content_height(list);
				maximum = std::max<int32_t>(0, content - page);
				const auto height = lv_obj_get_content_height(track);
				if(!maximum || height <= min_scroll_thumb) return;

				thumb = std::max<int32_t>(min_scroll_thumb, static_cast<int64_t>(height) * page / content);
				travel = height - thumb;
			}

			int32_t position(int32_t scroll) const
			{
				const auto bounded = std::clamp<int32_t>(scroll, 0, maximum);
				return maximum ? static_cast<int64_t>(travel) * bounded / maximum : 0;
			}

			int32_t page{}, maximum{}, thumb{}, travel{};
		};

		bool fail(std::string &error, const char *reason)
		{
			error = reason;
			return false;
		}

		bool start_identity(std::string &device, std::string &profile, std::string &error)
		{
#ifdef ESP_PLATFORM
			uint8_t mac[6]{};
			if(esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) return fail(error, "Station identity unavailable");

			char id[24];
			std::snprintf(id, sizeof(id), "naflexdeck-%02x%02x%02x%02x%02x%02x",
			    mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
			device = id;
			auto result = nvs_flash_init();
			if(result != ESP_OK) return fail(error, esp_err_to_name(result));

			nvs_handle_t storage;
			result = nvs_open("naflexdeck", NVS_READONLY, &storage);
			if(result == ESP_ERR_NVS_NOT_FOUND) return true;

			if(result != ESP_OK) return fail(error, esp_err_to_name(result));

			uint8_t saved{};
			result = nvs_get_u8(storage, "profile", &saved);
			nvs_close(storage);
			if(result == ESP_ERR_NVS_NOT_FOUND) return true;

			if(result != ESP_OK) return fail(error, esp_err_to_name(result));

			if(saved > 1) return fail(error, "Invalid stored profile");

			profile = saved ? "desk" : "studio";
#else
			device = "naflexdeck-native";
			(void)profile;
			(void)error;
#endif
			return true;
		}

		bool save_selection(const std::string &profile, std::string &error)
		{
#ifdef ESP_PLATFORM
			nvs_handle_t storage;
			auto result = nvs_open("naflexdeck", NVS_READWRITE, &storage);
			if(result != ESP_OK) return fail(error, esp_err_to_name(result));

			const uint8_t requested = profile == "desk" ? 1 : 0;
			result = nvs_set_u8(storage, "profile", requested);
			if(result == ESP_OK) result = nvs_commit(storage);

			uint8_t actual{};
			if(result == ESP_OK) result = nvs_get_u8(storage, "profile", &actual);

			nvs_close(storage);
			if(result != ESP_OK) return fail(error, esp_err_to_name(result));

			if(actual != requested) return fail(error, "Profile readback mismatch");

#else
			(void)profile;
			(void)error;
#endif
			return true;
		}

		template<class T> const T *field(const DataValue::Object &value, const char *name)
		{
			const auto it = value.find(name);
			return it == value.end() ? nullptr : std::get_if<T>(&it->second.value);
		}

		bool valid_text(const std::string *value, size_t max_bytes, bool allow_empty = false)
		{
			return value && (allow_empty || !value->empty()) && value->size() <= max_bytes &&
			       std::none_of(value->begin(), value->end(), [](unsigned char ch) {
				return ch < 32 || ch == 127;
			});
		}

		bool pointer_down()
		{
			for(auto *input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input))
				if(lv_indev_get_type(input) == LV_INDEV_TYPE_POINTER &&
				    lv_indev_get_state(input) == LV_INDEV_STATE_PRESSED) return true;

			return false;
		}

		constexpr size_t chat_meta_text_bytes = 128;

		size_t utf8_length(std::string_view text)
		{
			size_t count = 0;
			for(unsigned char ch : text)
				if((ch & 0xC0) != 0x80) ++count;

			return count;
		}

		std::string utf8_prefix(std::string_view text, size_t max_chars)
		{
			size_t count = 0;
			size_t bytes = 0;
			for(size_t index = 0; index < text.size(); ++index)
			{
				if((static_cast<unsigned char>(text[index]) & 0xC0) != 0x80)
				{
					if(count == max_chars) break;

					++count;
				}

				bytes = index + 1;
			}

			return std::string(text.substr(0, bytes));
		}

		std::string_view trim_spaces(std::string_view text)
		{
			while(!text.empty() && text.front() == ' ') text.remove_prefix(1);

			while(!text.empty() && text.back() == ' ') text.remove_suffix(1);

			return text;
		}

		std::string replace_star(std::string_view text)
		{
			std::string result;
			result.reserve(text.size());
			constexpr std::string_view star = "\xE2\x98\x85";
			for(size_t index = 0; index < text.size();)
			{
				if(text.substr(index, star.size()) == star)
				{
					result.push_back('*');
					index += star.size();
				}
				else
					result.push_back(text[index++]);
			}

			return result;
		}

		bool is_age_token(std::string_view token)
		{
			if(token == "now") return true;

			if(token.size() < 2 || token.size() > 8) return false;

			const char unit = token.back();
			if(unit != 'm' && unit != 'h' && unit != 'd') return false;

			return std::all_of(token.begin(), token.end() - 1, [](unsigned char ch) {
				return ch >= '0' && ch <= '9';
			});
		}

		struct ParsedDetail
		{
			std::string flags;
			std::string age;
		};

		ParsedDetail parse_detail(std::string_view raw_detail)
		{
			ParsedDetail parsed;
			constexpr std::string_view middle_dot = "\xC2\xB7";
			constexpr std::string_view separator = " \xC2\xB7 ";
			std::vector<std::string> tokens;
			size_t pos = 0;
			while(pos <= raw_detail.size())
			{
				const auto next = raw_detail.find(middle_dot, pos);
				const auto part = next == std::string_view::npos ? raw_detail.substr(pos) :
				    raw_detail.substr(pos, next - pos);
				const auto cleaned = trim_spaces(part);
				if(!cleaned.empty() && cleaned.front() != '#') tokens.push_back(replace_star(cleaned));

				if(next == std::string_view::npos) break;

				pos = next + middle_dot.size();
			}

			if(!tokens.empty() && is_age_token(tokens.back()))
			{
				parsed.age = std::move(tokens.back());
				tokens.pop_back();
			}

			for(const auto &token : tokens)
			{
				if(!parsed.flags.empty()) parsed.flags += separator;

				parsed.flags += token;
			}

			return parsed;
		}

		std::string_view extract_project(std::string_view context)
		{
			constexpr std::string_view middle_dot = "\xC2\xB7";
			const auto pos = context.find(middle_dot);
			return trim_spaces(pos == std::string_view::npos ? context : context.substr(0, pos));
		}

		std::string format_model_effort(std::string_view model, std::string_view effort)
		{
			if(model.empty()) return std::string(effort);

			if(effort.empty()) return std::string(model);

			return std::string(model) + " " + std::string(effort);
		}

		std::string format_compact_meta(std::string_view context, std::string_view model, std::string_view effort)
		{
			constexpr std::string_view separator = " \xC2\xB7 ";
			constexpr size_t max_chars = 34;
			const auto project = extract_project(context);
			auto model_effort = format_model_effort(model, effort);
			if(project.empty() && model_effort.empty()) return {};

			if(model_effort.empty())
				return utf8_length(project) > 22 ? utf8_prefix(project, 19) + "..." : std::string(project);

			if(utf8_length(model_effort) > 28) model_effort = utf8_prefix(model_effort, 25) + "...";

			if(project.empty()) return model_effort;

			const size_t project_chars = utf8_length(project);
			const size_t me_chars = utf8_length(model_effort);
			if(project_chars + 3 + me_chars <= max_chars)
				return std::string(project) + std::string(separator) + model_effort;

			const size_t avail = max_chars > me_chars + 6 ? max_chars - me_chars - 6 : 0;
			if(avail >= 8)
				return utf8_prefix(project, avail) + "..." + std::string(separator) + model_effort;

			const std::string short_proj = project_chars > 11 ? utf8_prefix(project, 8) + "..." : std::string(project);
			return short_proj + std::string(separator) + model_effort;
		}

		std::string format_extended_meta(std::string_view context, std::string_view flags, std::string_view model,
		    std::string_view effort)
		{
			constexpr std::string_view separator = " \xC2\xB7 ";
			constexpr size_t max_chars = 78;
			const auto model_effort = format_model_effort(model, effort);
			std::string suffix;
			if(!flags.empty()) suffix = std::string(flags);

			if(!model_effort.empty())
			{
				if(!suffix.empty()) suffix += separator;

				suffix += model_effort;
			}

			if(context.empty())
				return utf8_length(suffix) > max_chars ? utf8_prefix(suffix, max_chars - 3) + "..." : suffix;

			if(suffix.empty())
				return utf8_length(context) > max_chars ? utf8_prefix(context, max_chars - 3) + "..." :
				       std::string(context);

			const size_t suffix_chars = utf8_length(suffix);
			const size_t context_chars = utf8_length(context);
			if(context_chars + 3 + suffix_chars <= max_chars)
				return std::string(context) + std::string(separator) + suffix;

			if(suffix_chars + 6 < max_chars)
				return utf8_prefix(context, max_chars - suffix_chars - 6) + "..." + std::string(separator) + suffix;

			return utf8_length(suffix) > max_chars ? utf8_prefix(suffix, max_chars - 3) + "..." : suffix;
		}

		const char *chat_mark_icon(ChatState state)
		{
			return state == ChatState::Working ? "chat.working" : "chat.attention";
		}

		int64_t chat_state_bits(const ChatNotification &row, bool extended, bool meta_empty)
		{
			int64_t bits = 0;
			if(row.state == ChatState::Ready) bits |= 4096;

			if(row.state == ChatState::Attention) bits |= 8192;

			if(!extended && meta_empty) bits |= 16384;

			if(row.state == ChatState::Working) bits |= 32768;

			return bits;
		}

		bool read_notification(const DataValue &item, ChatNotification &row)
		{
			const auto *fields = std::get_if<DataValue::Object>(&item.value);
			if(!fields || (fields->size() != 6 && fields->size() != 8)) return false;

			const auto *id = field<std::string>(*fields, "id");
			const auto *title = field<std::string>(*fields, "title");
			const auto *state = field<std::string>(*fields, "state");
			const auto *source = field<std::string>(*fields, "source");
			const auto *model = field<std::string>(*fields, "model");
			const auto *effort = field<std::string>(*fields, "reasoningEffort");
			const auto *context = field<std::string>(*fields, "context");
			const auto *detail = field<std::string>(*fields, "detail");
			if(!valid_text(id, chat_text_bytes) || !valid_text(title, chat_text_bytes) || !state || !source ||
			    !valid_text(model, chat_model_bytes, true) || !valid_text(effort, chat_effort_bytes, true))
				return false;

			if(fields->size() == 8 && (!valid_text(context, chat_context_bytes, true) ||
			    !valid_text(detail, chat_detail_bytes, true)))
				return false;

			constexpr std::string_view states[] = {"working", "ready", "attention", "read"};
			const auto *state_kind = std::find(std::begin(states), std::end(states), *state);
			if(!parse_chat_source(*source, row.source) || state_kind == std::end(states)) return false;

			std::memcpy(row.id, id->data(), id->size());
			std::memcpy(row.title, title->data(), title->size());
			std::memcpy(row.model, model->data(), model->size());
			std::memcpy(row.effort, effort->data(), effort->size());
			if(context) std::memcpy(row.context, context->data(), context->size());

			if(detail) std::memcpy(row.detail, detail->data(), detail->size());

			row.state = static_cast<ChatState>(state_kind - std::begin(states));
			return true;
		}

	}

	bool Dock::begin_panel(std::string &error)
	{
		if(!start_identity(panel_device_, panel_profile_, error)) return false;

		const auto row = DataSchema::object({{"id", DataSchema::text(chat_text_bytes)},
					{"title", DataSchema::text(chat_text_bytes)},
					{"model", DataSchema::text(chat_model_bytes)},
					{"reasoningEffort", DataSchema::text(chat_effort_bytes)},
					{"context", DataSchema::text(chat_context_bytes)},
					{"detail", DataSchema::text(chat_detail_bytes)},
					{"meta_text", DataSchema::text(chat_meta_text_bytes)},
					{"age", DataSchema::text(8)},
					{"icon", DataSchema::text(16)},
					{"mark_icon", DataSchema::text(16)},
					{"state_bits", DataSchema::integer(0, 61440)},
					{"ready", DataSchema::boolean()},
					{"attention", DataSchema::boolean()},
					{"fresh", DataSchema::boolean()}, {"working", DataSchema::boolean()}});
		const auto working = DataSchema::object({{"visible", DataSchema::boolean()}, {"icon", DataSchema::text(16)}});
		const auto status = DataSchema::object({{"profile", DataSchema::text(16)}, {"online", DataSchema::boolean()},
					{"working", DataSchema::integer(0, max_scroll_rows)},
					{"ready", DataSchema::integer(0, max_scroll_rows)},
					{"available", DataSchema::integer(0, max_scroll_rows)},
					{"extended", DataSchema::boolean()}});
		const auto sources = DataSchema::object({{"codex", DataSchema::boolean()},
					{"antigravity", DataSchema::boolean()}, {"claude", DataSchema::boolean()},
					{"claude_visible", DataSchema::boolean()}, {"filter", DataSchema::text(16)},
					{"online_count", DataSchema::integer(0, chat_source_count)}});
		if(!data_.add_source({"panel.rows", DataSchema::array(row, chat_view_slots, chat_view_slots)}, error) ||
		    !data_.add_source({"panel.work", DataSchema::array(working, chat_work_slots, chat_work_slots)}, error) ||
		    !data_.add_source({"panel.state", status}, error) ||
		    !data_.add_source({"panel.sources", sources}, error)) return false;

		if(!data_.add_action({"panel.profile", DataSchema::text(16),
		                      [this](const DataValue &value, std::string &message) {
								  const auto &name = std::get<std::string>(value.value);
								  if(!panel_has_desk_ || (name != "studio" && name != "desk"))
									  return fail(message, "Unknown installed profile");

								  if(!pending_profile_.empty()) return fail(message, "Profile selection pending");

								  pending_profile_ = name;
								  return true;
							  }}, error) ||
		    !data_.add_action({"panel.open", DataSchema::text(96),
		                       [this](const DataValue &value, std::string &message) {
								   const auto &id = std::get<std::string>(value.value);
								   const auto &latest =
								   pending_notifications_ ? *pending_notifications_ : notifications_;
								   const bool exists = latest.find(id) != latest.size();
								   return exists ? panel_event("open", id, message) : fail(message,
								          "Notification no longer available");
							   }}, error) ||
		    !data_.add_action({"panel.filter", DataSchema::text(16),
		                       [this](const DataValue &value, std::string &message) {
								   const auto &target = std::get<std::string>(value.value);
								   if(target == "all")
								   {
									   if(source_filter_.has_value())
									   {
										   source_filter_.reset();
										   rebuild_visible_rows();
										   if(chat_list_)
										   {
											   lv_obj_stop_scroll_anim(chat_list_);
											   lv_obj_scroll_to_y(chat_list_, 0, LV_ANIM_OFF);
										   }

										   chat_first_ = SIZE_MAX;
										   panel_dirty_ = true;
									   }

									   return true;
								   }

								   ChatSource source{};
								   if(!parse_chat_source(target, source))
									   return fail(message, "Unknown chat source filter");

								   const auto &online = pending_sources_ ? *pending_sources_ : online_sources_;
								   if(!online[static_cast<size_t>(source)])
									   return fail(message, "Chat source is offline");

								   if(source_filter_ == source) source_filter_.reset();
								   else source_filter_ = source;

								   rebuild_visible_rows();
								   if(chat_list_)
								   {
									   lv_obj_stop_scroll_anim(chat_list_);
									   lv_obj_scroll_to_y(chat_list_, 0, LV_ANIM_OFF);
								   }

								   chat_first_ = SIZE_MAX;
								   panel_dirty_ = true;
								   return true;
							   }}, error) ||
		    !data_.add_action({"panel.top", DataSchema::boolean(),
		                       [this](const DataValue &, std::string &message) {
								   auto *list = project_ ? project_->find("chat-tasks-list") : nullptr;
								   if(!list) return fail(message, "Chat list unavailable");

								   lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
								   return true;
							   }}, error) ||
		    !data_.add_action({"panel.chat_mode", DataSchema::boolean(),
		                       [this](const DataValue &, std::string &) {
								   chat_extended_ = !chat_extended_;
								   chat_mode_dirty_ = true;
								   panel_dirty_ = true;
								   chat_first_ = SIZE_MAX;
								   return true;
							   }}, error) ||
		    !data_.add_action({"panel.trigger", DataSchema::text(96),
		                       [this](const DataValue &value, std::string &message) {
								   return panel_event("trigger", std::get<std::string>(value.value), message);
							   }}, error)) return false;

		publish_panel(false);
		return true;
	}

	void Dock::chat_scroll_input(lv_event_t *event)
	{
		const auto code = lv_event_get_code(event);
		auto &dock = *static_cast<Dock *>(lv_event_get_user_data(event));
		if(code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST)
		{
			dock.chat_thumb_grab_ = -1;
			return;
		}

		if(code != LV_EVENT_PRESSED && (code != LV_EVENT_PRESSING || dock.chat_thumb_grab_ < 0)) return;

		auto *input = lv_event_get_indev(event);
		if(!input || lv_indev_get_type(input) != LV_INDEV_TYPE_POINTER || !dock.chat_list_ || !dock.chat_row_pitch_)
			return;

		auto *list = dock.chat_list_;
		auto *track = lv_event_get_target_obj(event);
		const ChatScrollGeometry shape(list, track,
		    chat_list_height(dock.visible_rows_.size(), dock.chat_row_pitch_, dock.chat_row_gap_));
		if(!shape.travel) return;

		lv_point_t point{};
		lv_area_t area{};
		lv_indev_get_point(input, &point);
		lv_obj_get_content_coords(track, &area);
		const int32_t y = point.y - area.y1;
		if(code == LV_EVENT_PRESSED)
		{
			lv_obj_stop_scroll_anim(list);
			const auto scroll = lv_obj_get_scroll_y(list);
			const auto top = shape.position(scroll);
			if(y >= top && y < top + shape.thumb)
			{
				dock.chat_thumb_grab_ = y - top;
				dock.chat_thumb_drag_y_ = y;
				return;
			}

			dock.chat_thumb_grab_ = -1;
			const auto page = y < top ? -shape.page : shape.page;
			lv_obj_scroll_to_y(list, std::clamp<int32_t>(scroll + page, 0, shape.maximum), LV_ANIM_OFF);
			return;
		}

		if(y == dock.chat_thumb_drag_y_) return;

		dock.chat_thumb_drag_y_ = y;
		const auto position = std::clamp<int32_t>(y - dock.chat_thumb_grab_, 0, shape.travel);
		const auto scroll = (static_cast<int64_t>(position) * shape.maximum + shape.travel / 2) / shape.travel;
		lv_obj_scroll_to_y(list, scroll, LV_ANIM_OFF);
	}

	void Dock::rebuild_visible_rows()
	{
		visible_rows_.clear();
		if(!source_filter_)
		{
			visible_rows_.reserve(notifications_.size());
			for(size_t index = 0; index < notifications_.size(); ++index)
				visible_rows_.push_back(index);
			return;
		}

		for(size_t index = 0; index < notifications_.size(); ++index)
			if(notifications_[index].source == *source_filter_) visible_rows_.push_back(index);
	}

	size_t Dock::find_visible_row(std::string_view id) const
	{
		for(size_t index = 0; index < visible_rows_.size(); ++index)
			if(id == notifications_[visible_rows_[index]].id) return index;

		return visible_rows_.size();
	}

	void Dock::apply_chat_mode(lv_obj_t *list)
	{
		const int32_t row_height = chat_extended_ ? 46 : 32;
		const int32_t row_gap = chat_extended_ ? 3 : 2;
		lv_obj_set_style_pad_row(list, row_gap, LV_PART_MAIN);
		chat_row_pitch_ = row_height + row_gap;
		chat_row_gap_ = row_gap;
		for(size_t slot = 0; slot < chat_view_slots; ++slot)
		{
			const auto suffix = std::to_string(slot);
			if(auto *row = project_->find(("chat-open" + suffix).c_str())) lv_obj_set_height(row, row_height);

			if(auto *age = project_->find(("chat-age" + suffix).c_str()))
				lv_obj_move_to_index(age, chat_extended_ ? 3 : 4);

			if(auto *meta = project_->find(("chat-meta" + suffix).c_str()))
			{
				if(chat_extended_)
				{
					lv_obj_add_flag(meta, LV_OBJ_FLAG_FLEX_IN_NEW_TRACK);
					lv_obj_set_width(meta, 0);
					lv_obj_set_flex_grow(meta, 1);
					lv_obj_set_style_margin_left(meta, 0, LV_PART_MAIN);
					lv_obj_set_style_text_align(meta, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
				}
				else
				{
					lv_obj_remove_flag(meta, LV_OBJ_FLAG_FLEX_IN_NEW_TRACK);
					lv_obj_set_width(meta, LV_SIZE_CONTENT);
					lv_obj_set_flex_grow(meta, 0);
					lv_obj_set_style_margin_left(meta, 6, LV_PART_MAIN);
					lv_obj_set_style_text_align(meta, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
				}
			}
		}

		chat_mode_dirty_ = false;
	}

	void Dock::publish_panel(bool hold_rows)
	{
		auto *list = project_ ? project_->find("chat-tasks-list") : nullptr;
		const bool new_list = list != chat_list_;
		int32_t scroll = list ? std::max<int32_t>(lv_obj_get_scroll_y(list), 0) : 0;
		const auto old_scroll = scroll;
		if(new_list)
		{
			chat_list_ = list;
			chat_row_pitch_ = chat_row_gap_ = 0;
			if(list) apply_chat_mode(list);
		}
		else if(list && chat_mode_dirty_)
		{
			size_t mode_anchor_index = 0;
			if(scroll > 0 && chat_row_pitch_ > 0)
				mode_anchor_index = static_cast<size_t>(scroll / chat_row_pitch_);

			apply_chat_mode(list);
			if(scroll > 0 && mode_anchor_index < visible_rows_.size())
				scroll = static_cast<int32_t>(mode_anchor_index * chat_row_pitch_);

			panel_dirty_ = true;
		}

		if(!chat_row_pitch_) list = nullptr;

		if((pending_notifications_ || pending_sources_) && !hold_rows && (!list || !lv_obj_is_scrolling(list)))
		{
			std::string anchor_id;
			if(scroll > 0)
			{
				const auto index = static_cast<size_t>(scroll / chat_row_pitch_);
				if(index < visible_rows_.size()) anchor_id = notifications_[visible_rows_[index]].id;
			}

			if(pending_notifications_)
			{
				notifications_ = std::move(*pending_notifications_);
				pending_notifications_.reset();
				if(notifications_.has_source(ChatSource::Claude)) claude_seen_ = true;
			}

			bool reset_scroll = false;
			if(pending_sources_)
			{
				online_sources_ = *pending_sources_;
				pending_sources_.reset();
				if(online_sources_[static_cast<size_t>(ChatSource::Claude)]) claude_seen_ = true;

				if(source_filter_ && !online_sources_[static_cast<size_t>(*source_filter_)])
				{
					source_filter_.reset();
					reset_scroll = true;
				}
			}

			rebuild_visible_rows();
			if(reset_scroll) scroll = 0;
			else if(!anchor_id.empty())
			{
				const auto anchor = find_visible_row(anchor_id);
				if(anchor != visible_rows_.size())
					scroll = static_cast<int32_t>(anchor * chat_row_pitch_) + scroll % chat_row_pitch_;
			}

			panel_dirty_ = true;
		}

		const auto length = visible_rows_.size();
		const int32_t height = chat_list_height(length, chat_row_pitch_, chat_row_gap_);
		if(list && (new_list || panel_dirty_))
		{
			if(auto *extent = project_->find("chat-scroll-extent")) lv_obj_set_height(extent, height);

			lv_obj_update_layout(list);
			scroll = std::min(scroll, std::max<int32_t>(0, height - lv_obj_get_content_height(list)));
		}

		if(list)
		{
			auto *track = project_->find("chat-scroll-track");
			auto *thumb = project_->find("chat-scroll-thumb");
			if(track && thumb)
			{
				if(new_list)
				{
					chat_thumb_grab_ = -1;
					lv_obj_add_event_cb(track, chat_scroll_input, LV_EVENT_ALL, this);
				}

				const ChatScrollGeometry shape(list, track, height);
				lv_obj_set_state(track, LV_STATE_DISABLED, !shape.travel);
				lv_obj_set_hidden(thumb, !shape.travel);
				if(shape.travel)
				{
					if(lv_obj_get_style_height(thumb, LV_PART_MAIN) != shape.thumb)
						lv_obj_set_height(thumb, shape.thumb);

					const auto y = shape.position(scroll);
					if(lv_obj_get_style_y(thumb, LV_PART_MAIN) != y) lv_obj_set_y(thumb, y);
				}
			}
		}

		const auto first = list ? static_cast<size_t>(std::max<int32_t>(0, scroll / chat_row_pitch_ - 1)) : 0;
		if(!panel_dirty_ && !new_list && first == chat_first_) return;

		DataValue::Array rows;
		for(size_t slot = 0; slot < chat_view_slots; ++slot)
		{
			const auto index = first + slot;
			ChatNotification empty;
			empty.state = ChatState::Read;
			const auto &row = index < length ? notifications_[visible_rows_[index]] : empty;
			const auto detail = parse_detail(row.detail);
			const auto meta = chat_extended_ ?
			    format_extended_meta(row.context, detail.flags, row.model, row.effort) :
			    format_compact_meta(row.context, row.model, row.effort);
			rows.emplace_back(DataValue::Object{{"id", row.id}, {"title", row.title}, {"icon", chat_icon(row.source)},
					{"mark_icon", chat_mark_icon(row.state)},
					{"state_bits", chat_state_bits(row, chat_extended_, meta.empty())},
					{"model", row.model}, {"reasoningEffort", row.effort},
					{"context", row.context}, {"detail", row.detail},
					{"meta_text", meta}, {"age", detail.age},
					{"ready", index < length},
					{"attention", row.state == ChatState::Attention}, {"fresh", row.state == ChatState::Ready},
					{"working", row.state == ChatState::Working}});
			if(list)
			{
				const auto id = "chat-open" + std::to_string(slot);
				if(auto *object = project_->find(id.c_str()))
					lv_obj_set_y(object, index < length ? static_cast<int32_t>(index * chat_row_pitch_) : 0);
			}
		}
		std::string error;
		if(!data_.publish("panel.rows", std::move(rows), error))
		{
			std::fprintf(stderr, "Panel state: %s\n", error.c_str());
			return;
		}

		if(list && old_scroll != scroll) lv_obj_scroll_to_y(list, scroll, LV_ANIM_OFF);

		chat_first_ = first;
		if(!panel_dirty_) return;

		const auto working_count = source_filter_ ? notifications_.working(*source_filter_) : notifications_.working();
		const auto unread_count = source_filter_ ? notifications_.unread(*source_filter_) : notifications_.unread();
		DataValue::Array working;
		for(size_t slot = 0; slot < chat_work_slots; ++slot)
		{
			const auto icon = source_filter_ ? *source_filter_ : notifications_.active_icon(slot);
			working.emplace_back(DataValue::Object{{"visible", slot < working_count}, {"icon", chat_icon(icon)}});
		}

		const size_t online_count = static_cast<size_t>(online_sources_[0]) +
		    static_cast<size_t>(online_sources_[1]) + static_cast<size_t>(online_sources_[2]);
		const std::string filter_name = source_filter_ ? chat_source_name(*source_filter_) : "all";
		if(!data_.publish("panel.work", std::move(working), error) ||
		    !data_.publish("panel.state", DataValue::Object{{"profile", panel_profile_}, {"online", panel_peer_ != 0},
				{"working", static_cast<int64_t>(working_count)},
				{"ready", static_cast<int64_t>(unread_count)},
				{"available", static_cast<int64_t>(length)},
				{"extended", chat_extended_}}, error) ||
		    !data_.publish("panel.sources", DataValue::Object{
				{"codex", online_sources_[static_cast<size_t>(ChatSource::Codex)]},
				{"antigravity", online_sources_[static_cast<size_t>(ChatSource::Antigravity)]},
				{"claude", online_sources_[static_cast<size_t>(ChatSource::Claude)]},
				{"claude_visible", claude_seen_},
				{"filter", filter_name},
				{"online_count", static_cast<int64_t>(online_count)}}, error))
		{
			std::fprintf(stderr, "Panel state: %s\n", error.c_str());
			return;
		}

		panel_dirty_ = false;
		displayed_peer_ = panel_peer_;
		displayed_epoch_ = panel_epoch_;
	}

	bool Dock::activate_panel(const std::string &name, std::string &error)
	{
		if(!panel_has_desk_ || (name != "studio" && name != "desk")) return fail(error, "Unknown installed profile");

		ScreenReply result{};
		const auto previous = project_->status().displayed_screen;
		const auto &entry = profile_entries_[name == "desk" ? 1 : 0];
		const bool changing_profile = name != panel_profile_;
		if(!changing_profile && previous == entry) return true;

		if(!project_->load_screen(entry, result)) return fail(error, result.error);

		if(changing_profile && !save_selection(name, error))
		{
			if(!project_->load_screen(previous, result)) error += std::string("; restore: ") + result.error;

			return false;
		}

		if(changing_profile)
		{
			panel_profile_ = name;
			++panel_epoch_;
			clear_notifications();
		}

		for(auto &edit : gain_edits_)
			edit.pending = edit.unsent = false;

		next_screen_.clear();
		update_obs_page(entry);
		return true;
	}

	bool Dock::panel_event(const char *channel, const std::string &value, std::string &error)
	{
		if(displayed_peer_ != panel_peer_ || displayed_epoch_ != panel_epoch_)
			return fail(error, "Displayed action belongs to a previous session");

		if(!panel_peer_ || !send(panel_peer_, DataValue::Array{1, 16, DataValue::Object{{"profile", panel_profile_},
																   {"generation", panel_epoch_}, {"channel", channel},
																   {"value", value}}}))
			return fail(error, "Panel peer unavailable");

		return true;
	}

	void Dock::panel_state(uint64_t generation, int64_t request, const std::string &error)
	{
		(void)send(generation, DataValue::Array{1, 15, DataValue::Object{{"request", request}, {"ok", error.empty()},
													{"error", error}, {"device", panel_device_},
													{"profile", panel_profile_}, {"revision", 2},
													{"theme", std::string(palette_.name())},
													{"generation", panel_epoch_},
													{"profiles", DataValue::Array{"studio", "desk"}},
													{"channels",
													 DataValue::Array{"notifications", "open", "trigger", "sources",
														              "details"}}}});
	}

	void Dock::clear_notifications()
	{
		notifications_.clear();
		notification_draft_.clear();
		pending_notifications_.reset();
		notification_total_.reset();
		pending_sources_.reset();
		online_sources_.fill(false);
		source_filter_.reset();
		claude_seen_ = false;
		visible_rows_.clear();
		chat_first_ = SIZE_MAX;
		panel_dirty_ = true;
	}

	void Dock::sources_update(const DataValue::Object &payload, std::string &error)
	{
		const auto *channel = field<std::string>(payload, "channel");
		const auto *items = field<DataValue::Array>(payload, "value");
		if(payload.size() != 5 || !channel || *channel != "sources" || !items || items->size() > chat_source_count)
		{
			error = "Invalid sources payload";
			return;
		}

		std::array<bool, chat_source_count> next{};
		for(const auto &item : *items)
		{
			const auto *name = std::get_if<std::string>(&item.value);
			ChatSource source{};
			if(!name || !parse_chat_source(*name, source) || next[static_cast<size_t>(source)])
			{
				error = "Invalid or duplicate source";
				return;
			}

			next[static_cast<size_t>(source)] = true;
		}

		pending_sources_ = next;
	}

	void Dock::notification_fragment(const DataValue::Object &payload, std::string &error)
	{
		auto discard = [&](const char *message) {
				notification_draft_.clear();
				notification_total_.reset();
				error = message;
			};
		const auto *channel = field<std::string>(payload, "channel");
		const auto *items = field<DataValue::Array>(payload, "value");
		const auto *offset = field<int64_t>(payload, "offset");
		const auto *total = field<int64_t>(payload, "total");
		if(payload.size() != 7 || !channel || *channel != "notifications" || !items || !offset || !total ||
		    *total < 0 || *offset < 0 || *offset > *total || items->size() > chat_chunk_rows ||
		    items->size() > static_cast<uint64_t>(*total - *offset) || (items->empty() && *total != 0))
		{
			discard("Invalid notification fragment");
			return;
		}

		if(static_cast<uint64_t>(*total) > max_scroll_rows)
		{
			discard("Notification list exceeds scroll range");
			return;
		}

		const auto expected = static_cast<size_t>(*total);
		const auto start = static_cast<size_t>(*offset);
		if(start == 0)
		{
			notification_draft_.clear();
			notification_total_ = expected;
		}
		else if(notification_total_ != expected || notification_draft_.size() != start)
		{
			discard("Notification fragment out of sequence");
			return;
		}

		for(const auto &item : *items)
		{
			ChatNotification row;
			if(!read_notification(item, row) || notification_draft_.find(row.id) != notification_draft_.size())
			{
				discard("Invalid or duplicate notification");
				return;
			}

			if(!notification_draft_.append(row))
			{
				discard("Insufficient notification memory");
				return;
			}
		}

		if(notification_draft_.size() == expected)
		{
			notification_draft_.seal();
			pending_notifications_ = std::move(notification_draft_);
			notification_total_.reset();
		}
	}

	void Dock::panel_request(int operation, const std::vector<uint8_t> &bytes, uint64_t generation)
	{
		DataValue decoded;
		std::string error;
		if(!decode_data_value(bytes.data(), bytes.size(), decoded, error, panel_message_bytes, 5))
		{
			(void)send(generation, DataValue::Array{1, 5, "Invalid panel CBOR"});
			return;
		}

		auto *payload = std::get_if<DataValue::Object>(&decoded.value);
		auto *request = payload ? field<int64_t>(*payload, "request") : nullptr;
		if(!request || *request < 1 || *request > INT_MAX)
		{
			(void)send(generation, DataValue::Array{1, 5, "Invalid panel request id"});
			return;
		}

		auto *expected = field<int64_t>(*payload, "generation");
		auto *profile = field<std::string>(*payload, "profile");
		if(authorization_.empty()) error = "Panel peer requires a configured token";
		else if(!panel_has_desk_) error = "Installed profiles unavailable";
		else if(operation == 12)
		{
			if(payload->size() != 1) error = "Invalid read";
			else if(panel_peer_ != generation)
			{
				ScreenReply reply{};
				if(active_generation_ == generation) error = "Agent project owns this session";
				else if(project_->status().preview &&
				    !project_->load_screen(profile_entries_[panel_profile_ == "desk" ? 1 : 0], reply))
					error = reply.error;
				else
				{
					panel_peer_ = generation;
					panel_dirty_ = true;
				}
			}
		}
		else if(panel_peer_ != generation) error = "Read session state first";
		else if(operation == 17)
		{
			const auto *theme = field<std::string>(*payload, "theme");
			if(payload->size() != 2 || !theme) error = "Invalid theme request";
			else (void)select_theme(*theme, error);
		}
		else if(!expected || !profile || *expected != panel_epoch_) error = "Profile generation mismatch";
		else if(operation == 13)
		{
			if(payload->size() != 3) error = "Invalid selection";
			else (void)activate_panel(*profile, error);
		}
		else if(*profile != panel_profile_) error = "Profile mismatch";
		else
		{
			const auto *channel = field<std::string>(*payload, "channel");
			if(channel && *channel == "sources") sources_update(*payload, error);
			else notification_fragment(*payload, error);
		}

		panel_state(generation, *request, error);
	}

	void Dock::poll_panel(uint64_t generation, bool connected)
	{
		if(panel_peer_ && (!connected || panel_peer_ != generation))
		{
			panel_peer_ = 0;
			clear_notifications();
		}

		std::string error;
		if(!pending_profile_.empty())
		{
			const auto before = panel_epoch_;
			(void)activate_panel(pending_profile_, error);
			pending_profile_.clear();
			if(panel_peer_ && (before != panel_epoch_ || !error.empty())) panel_state(panel_peer_, 0, error);
		}

		if(!error.empty()) std::fprintf(stderr, "Panel profile: %s\n", error.c_str());

		publish_panel((pending_notifications_ || pending_sources_) && pointer_down());
	}

}
