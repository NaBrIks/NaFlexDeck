// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#pragma once

#include "audio_meter.hpp"
#include "lvgl_cbor/widget_registry.hpp"
#include <array>

namespace naflexdeck
{
	// Local native-widget extension. It has no audio-device or network owner.
	void register_audio_meter(lvgl_cbor::WidgetRegistry &registry);
	const char *audio_meter_catalog();

	struct AudioMeterWidgetSnapshot
	{
		std::array<AudioMeterValue, 2> channels;
		int count{};
		bool vertical{}, labels{};
		uint32_t draws{};
		lv_area_t bars{};
		int numbers_mode{}, bitmap_scale{}, scale_side{}, scale_reserve{}, axis_inset{};
		int tick_count{}, number_count{};
		bool bars_visible{};
	};

	// Call only on the serialized LVGL owner. This reads the last calculated
	// display state, without advancing its clock or requesting a redraw.
	bool audio_meter_widget_snapshot(lv_obj_t *object, AudioMeterWidgetSnapshot &snapshot);
}
