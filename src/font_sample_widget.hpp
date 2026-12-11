// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#pragma once

#include "lvgl_cbor/widget_registry.hpp"
#include <cstddef>
#include <cstdint>

extern "C"
{
// Immutable font bytes are supplied by the application's resource unit.
extern const uint8_t naflexdeck_roboto_mono_ttf[];
extern const size_t naflexdeck_roboto_mono_ttf_size;
}

namespace naflexdeck
{
	void register_font_sample(lvgl_cbor::WidgetRegistry &registry);
	const char *font_sample_catalog();

	struct FontSampleWidgetSnapshot
	{
		int family{}, size{}, bitmap_scale{}, height{};
		bool runtime_ttf{};
		size_t text_bytes{};
	};

	// Serialized LVGL owner only; this never creates or resizes a font.
	bool font_sample_widget_snapshot(lv_obj_t *object, FontSampleWidgetSnapshot &snapshot);
}
