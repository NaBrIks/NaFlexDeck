// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "dock.hpp"
#include "panel_probe.hpp"
#include <algorithm>
#include <cbor.h>
#include <cstring>
#ifdef ESP_PLATFORM
#include <nvs.h>
#endif

namespace naflexdeck
{
	using namespace lvgl_cbor;

	namespace
	{
		bool array(const CborValue &value, CborValue &item, size_t expected)
		{
			size_t size{};
			return cbor_value_is_array(&value) && cbor_value_is_length_known(&value) &&
			       cbor_value_get_array_length(&value, &size) == CborNoError && size == expected &&
			       cbor_value_enter_container(&value, &item) == CborNoError;
		}

		bool integer(CborValue &item, uint32_t &out)
		{
			uint64_t value{};
			if(!cbor_value_is_unsigned_integer(&item) || cbor_value_get_uint64(&item, &value) != CborNoError ||
			    value > 0xffffff) return false;

			out = value;
			return cbor_value_advance_fixed(&item) == CborNoError;
		}

		bool screen_name(CborValue &item, std::string &name)
		{
			char text[64];
			size_t size = sizeof(text);
			if(!cbor_value_is_text_string(&item) || !cbor_value_is_length_known(&item) ||
			    cbor_value_copy_text_string(&item, text, &size,
			    &item) != CborNoError || !size || size >= sizeof(text) ||
			    std::memchr(text, 0, size)) return false;

			name.assign(text, size);
			return true;
		}

		bool palette_table(CborValue &item, PanelPalette::Table &table)
		{
			size_t size{};
			CborValue rows;
			if(!cbor_value_is_array(&item) || !cbor_value_is_length_known(&item) ||
			    cbor_value_get_array_length(&item, &size) != CborNoError || !size || size > 128 ||
			    cbor_value_enter_container(&item, &rows) != CborNoError) return false;

			table.reserve(size);
			for(size_t index = 0; index < size; ++index)
			{
				std::array<uint32_t, 5> row{};
				CborValue field;
				if(!array(rows, field, row.size())) return false;

				for(auto &value : row)
					if(!integer(field, value)) return false;

				if(cbor_value_leave_container(&rows, &field) != CborNoError || row[0] < 0x010000 ||
				    row[0] > 0x01ffff || (!table.empty() && table.back()[0] >= row[0])) return false;

				table.push_back(row);
			}

			return cbor_value_leave_container(&item, &rows) == CborNoError;
		}

		bool project_package(const std::vector<uint8_t> &bytes, const uint8_t *&project, size_t &length,
		    PanelPalette::Table &table, std::array<std::string, 2> &entries)
		{
			CborParser parser;
			CborValue root, item;
			uint32_t version{};
			if(bytes.empty() || bytes.size() > max_project_package ||
			    cbor_parser_init(bytes.data(), bytes.size(), 0, &parser, &root) != CborNoError || !array(root, item,
			    5) ||
			    !integer(item, version) || version != 1 || !cbor_value_is_byte_string(&item) ||
			    !cbor_value_is_length_known(&item) || cbor_value_begin_string_iteration(&item) != CborNoError)
				return false;

			CborValue next;
			if(cbor_value_get_byte_string_chunk(&item, &project, &length, &next) != CborNoError ||
			    !length || length > max_project_bytes || cbor_value_finish_string_iteration(&next) != CborNoError)
				return false;

			return palette_table(next, table) && screen_name(next, entries[0]) && screen_name(next, entries[1]) &&
			       cbor_value_at_end(&next) && cbor_value_get_next_byte(&next) == bytes.data() + bytes.size();
		}

	}

	bool Dock::apply_project(const std::shared_ptr<const std::vector<uint8_t> > &package, std::string &error)
	{
		const uint8_t *bytes{};
		size_t length{};
		PanelPalette::Table palette;
		std::array<std::string, 2> entries;
		if(!project_package(*package, bytes, length, palette, entries))
		{
			error = "Invalid panel package";
			return false;
		}

		auto source = std::make_unique<ConstProjectSource>(bytes, length,
		        ProjectStorageInfo{"RAM", "uploaded panel project", false, false, "available"});
		const auto make_project = [&] {
				return std::make_unique<ProjectService>(*source, nullptr, ProjectPolicy{},
				           ProjectLimits{max_project_bytes},
				           project_resources_.data(), project_resources_.size(), &widgets_,
				           std::vector<ProjectStorageInfo>{}, &data_,
				           ScreenViewport::Display);
			};
		auto candidate = make_project();
		if(!candidate->begin(error)) return false;

		const auto screens = candidate->status().screens;
		const auto exists = [&](const auto &name) {
				return std::find(screens.begin(), screens.end(), name) != screens.end();
			};
		if(!exists(entries[0]) || !exists(entries[1]))
		{
			error = "Profile entry screen missing";
			return false;
		}

		const auto shown = project_->status().displayed_screen;
		const auto target = exists(shown) ? shown : entries[panel_profile_ == "desk" ? 1 : 0];
		auto *display = lv_display_get_default();
		auto *preview = lv_display_create(lv_display_get_horizontal_resolution(display),
		        lv_display_get_vertical_resolution(display));
		if(!preview)
		{
			error = "Cannot allocate project validation display";
			return false;
		}

		lv_display_set_default(preview);
		ScreenReply reply{};
		for(const auto &screen : screens)
		{
			if(candidate->load_screen(screen, reply)) continue;

			error = screen + ": " + reply.error;
			break;
		}
		candidate.reset();
		lv_display_set_default(display);
		lv_display_delete(preview);
		if(!error.empty()) return false;

		candidate = make_project();
		if(!candidate->begin(error)) return false;

		const auto scroll = chat_list_ ? lv_obj_get_scroll_y(chat_list_) : 0;
		const auto previous_pitch = chat_row_pitch_;
		if(!candidate->load_screen(target, reply))
		{
			error = reply.error;
			return false;
		}

		probe_.reset();
		project_ = std::move(candidate);
		base_ = std::move(source);
		active_package_ = package;
		profile_entries_ = std::move(entries);
		panel_has_desk_ = true;
		palette_.replace(std::move(palette));
		probe_ = std::make_unique<PanelProbe>(*project_, obs_);
		chat_list_ = nullptr;
		panel_dirty_ = true;
		publish_panel(false);
		if(chat_list_ && previous_pitch > 0 && chat_row_pitch_ > 0 && scroll > 0)
		{
			const auto target_scroll = static_cast<int64_t>(scroll) * chat_row_pitch_ / previous_pitch;
			lv_obj_scroll_to_y(chat_list_, target_scroll, LV_ANIM_OFF);
			publish_panel(false);
		}

		update_obs_page(target);
		return true;
	}

	bool Dock::begin_settings(std::string &error)
	{
#ifdef ESP_PLATFORM
		nvs_handle_t storage;
		const auto opened = nvs_open("naflexdeck", NVS_READONLY, &storage);
		if(opened == ESP_OK)
		{
			uint8_t enabled{};
			const auto stored = nvs_get_u8(storage, "obs_enabled", &enabled);
			nvs_close(storage);
			if(stored == ESP_OK && enabled <= 1) obs_enabled_ = enabled != 0;
			else if(stored != ESP_ERR_NVS_NOT_FOUND)
			{
				error = stored == ESP_OK ? "Invalid OBS switch" : esp_err_to_name(stored);
				return false;
			}
		}
		else if(opened != ESP_ERR_NVS_NOT_FOUND)
		{
			error = esp_err_to_name(opened);
			return false;
		}

#endif
		if(obs_) obs_->enable(obs_enabled_);

		return data_.add_action({"ui.screen", DataSchema::text(63), [this](const auto &value, std::string &detail) {
									 return queue_screen(std::get<std::string>(value.value), detail);
								 }}, error) && data_.add_source({"panel.manage_url", DataSchema::text(96)}, error) &&
		       data_.publish("panel.manage_url", "—", error) &&
		       data_.add_source({"panel.obs_enabled", DataSchema::boolean(),
		                         [this](const DataPath &path, const DataValue &value, std::string &detail) {
									 if(!path.empty()) { detail = "Invalid OBS switch path"; return false; }

									 return set_obs_enabled(std::get<bool>(value.value), detail);
								 }}, error) && data_.publish("panel.obs_enabled", obs_enabled_, error);
	}

	bool Dock::set_obs_enabled(bool enabled, std::string &error)
	{
		if(enabled == obs_enabled_) return true;

#ifdef ESP_PLATFORM
		nvs_handle_t storage;
		auto result = nvs_open("naflexdeck", NVS_READWRITE, &storage);
		if(result == ESP_OK)
		{
			result = nvs_set_u8(storage, "obs_enabled", enabled);
			if(result == ESP_OK) result = nvs_commit(storage);

			nvs_close(storage);
		}

		if(result != ESP_OK)
		{
			error = esp_err_to_name(result);
			return false;
		}

#endif
		obs_enabled_ = enabled;
		if(obs_) obs_->enable(enabled);

		last_obs_publish_ = lv_tick_get() - 100;
		return data_.publish("panel.obs_enabled", enabled, error);
	}

}
