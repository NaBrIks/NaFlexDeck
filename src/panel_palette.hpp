// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#pragma once

#include <lvgl.h>
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace naflexdeck
{
	class PanelPalette
	{
	public:
		using Table = std::vector<std::array<uint32_t, 5> >;
		PanelPalette();
		~PanelPalette();
		PanelPalette(const PanelPalette &) = delete;
		PanelPalette &operator=(const PanelPalette &) = delete;
		bool restore(std::string &error);
		bool select(std::string_view name, std::string &error);
		void replace(Table colors);
		std::string_view name() const;
		const lv_style_t &style() const
		{
			return style_;
		}

	private:
		static lv_color_t color(const lv_color_filter_dsc_t *filter, lv_color_t original, lv_opa_t opacity);
		lv_style_t style_{};
		lv_color_filter_dsc_t filter_{};
		Table colors_;
		uint8_t scheme_{};
	};
}
