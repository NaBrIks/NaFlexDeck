// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "panel_palette.hpp"
#include "dock.hpp"
#include "ui/palette.generated.hpp"

#include <algorithm>
#include <iterator>

#if !LV_USE_COLOR_FILTER
#error NaFlexDeck requires LV_USE_COLOR_FILTER for its panel palette
#endif

#ifdef ESP_PLATFORM
#include <nvs.h>
#endif

namespace naflexdeck
{
	namespace
	{
		using palette_detail::role_colors;
		using palette_detail::scheme_names;

#ifdef ESP_PLATFORM
		bool storage_error(esp_err_t result, std::string &error)
		{
			if(result == ESP_OK) return false;

			error = esp_err_to_name(result);
			return true;
		}

#endif
	}

	PanelPalette::PanelPalette()
	  : colors_(std::begin(role_colors), std::end(role_colors))
	{
		lv_color_filter_dsc_init(&filter_, color);
		filter_.user_data = this;
		lv_style_init(&style_);
		lv_style_set_color_filter_dsc(&style_, &filter_);
		lv_style_set_color_filter_opa(&style_, LV_OPA_COVER);
	}

	PanelPalette::~PanelPalette()
	{
		lv_style_reset(&style_);
	}

	lv_color_t PanelPalette::color(const lv_color_filter_dsc_t *filter, lv_color_t original, lv_opa_t)
	{
		const auto &palette = *static_cast<const PanelPalette *>(filter->user_data);
		const auto rgb = lv_color_to_int(original);
		const auto found = std::lower_bound(palette.colors_.begin(), palette.colors_.end(), rgb,
		        [](const auto &role, uint32_t target) {
			return role[0] < target;
		});
		if(found == palette.colors_.end() || (*found)[0] != rgb) return original;

		return lv_color_hex((*found)[palette.scheme_ + 1]);
	}

	void PanelPalette::replace(Table colors)
	{
		colors_ = std::move(colors);
		lv_obj_report_style_change(&style_);
	}

	std::string_view PanelPalette::name() const
	{
		return scheme_names[scheme_];
	}

	bool PanelPalette::restore(std::string &error)
	{
#ifdef ESP_PLATFORM
		nvs_handle_t handle;
		auto result = nvs_open("naflexdeck", NVS_READONLY, &handle);
		if(result == ESP_ERR_NVS_NOT_FOUND) return true;

		if(storage_error(result, error)) return false;

		char value[16]{};
		size_t size = sizeof(value);
		result = nvs_get_str(handle, "theme", value, &size);
		nvs_close(handle);
		if(result == ESP_ERR_NVS_NOT_FOUND) return true;

		if(storage_error(result, error)) return false;

		const auto *found = std::find(std::begin(scheme_names), std::end(scheme_names), value);
		if(found == std::end(scheme_names))
		{
			error = "Invalid stored theme";
			return false;
		}

		scheme_ = static_cast<uint8_t>(found - std::begin(scheme_names));
#else
		(void)error;
#endif
		return true;
	}

	bool PanelPalette::select(std::string_view name, std::string &error)
	{
		const auto *found = std::find(std::begin(scheme_names), std::end(scheme_names), name);
		if(found == std::end(scheme_names))
		{
			error = "Unknown theme";
			return false;
		}

		const auto next = static_cast<uint8_t>(found - std::begin(scheme_names));
		if(next == scheme_) return true;

#ifdef ESP_PLATFORM
		nvs_handle_t handle;
		auto result = nvs_open("naflexdeck", NVS_READWRITE, &handle);
		if(storage_error(result, error)) return false;

		result = nvs_set_str(handle, "theme", found->data());
		if(result == ESP_OK) result = nvs_commit(handle);

		char actual[16]{};
		size_t size = sizeof(actual);
		if(result == ESP_OK) result = nvs_get_str(handle, "theme", actual, &size);

		nvs_close(handle);
		if(storage_error(result, error)) return false;

		if(std::string_view(actual) != name)
		{
			error = "Theme readback mismatch";
			return false;
		}

#endif
		scheme_ = next;
		lv_obj_report_style_change(&style_);
		return true;
	}

	bool Dock::begin_theme(std::string &error)
	{
		return palette_.restore(error) && data_.add_source({"panel.theme", lvgl_cbor::DataSchema::text(16)},
		           error) && data_.publish("panel.theme", std::string(palette_.name()), error) &&
		       data_.add_action({"panel.theme", lvgl_cbor::DataSchema::text(16),
		                         [this](const auto &value, std::string &message) {
									 const auto old = palette_.name();
									 const auto ok = select_theme(std::get<std::string>(value.value), message);
									 if(panel_peer_ && (old != palette_.name() || !ok))
										 panel_state(panel_peer_, 0, message);

									 return ok;
								 }}, error);
	}

	bool Dock::select_theme(const std::string &name, std::string &error)
	{
		const auto old = palette_.name();
		return palette_.select(name, error) &&
		       (old == palette_.name() || data_.publish("panel.theme", std::string(palette_.name()), error));
	}

}
