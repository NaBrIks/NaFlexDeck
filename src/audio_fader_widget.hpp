// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#pragma once

#include "gain_scale.hpp"
#include "lvgl_cbor/widget_registry.hpp"

namespace naflexdeck
{
	void register_audio_fader(lvgl_cbor::WidgetRegistry &registry);
	const char *audio_fader_catalog();

	// These functions belong to the serialized LVGL owner. A programmatic
	// lv_slider_set_value() must be followed by audio_fader_sync().
	GainRange audio_fader_range(lv_obj_t *object);
	void audio_fader_sync(lv_obj_t *object);

	struct AudioFaderWidgetSnapshot
	{
		GainRange range;
		GainIntent intent{};
		lv_area_t axis{};
		int position{}, zero_position{}, zero_coordinate{};
		bool zero_visible{}, vertical{};
	};

	bool audio_fader_widget_snapshot(lv_obj_t *object, AudioFaderWidgetSnapshot &snapshot);
}
