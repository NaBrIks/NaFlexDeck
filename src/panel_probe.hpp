// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#pragma once

#include <lvgl_cbor/project_service.hpp>
#include <lvgl_cbor/data_registry.hpp>
#include <cstdint>
#include <memory>
#include <string>

namespace naflexdeck
{
	class ObsController;

	struct UiLoopTimings
	{
		uint64_t network_us{}, dock_us{}, lvgl_us{}, loops{};
	};

	// Accumulate completed loop phases on the serialized UI owner only.
	void record_ui_loop_timing(uint64_t network_us, uint64_t dock_us, uint64_t lvgl_us);

	// Authenticated diagnostics only. The application's serialized display loop
	// owns command(), poll() and destruction, including the virtual input driver.
	// Input rows are global indices 0..5 on both audio tabs and the mixer/meters.
	// Drag and trace target/main/shadow use normalized fader positions 0..1000.
	// Trace confirmed gain remains dB * 10; meter values remain dBFS * 100.
	// Missing trace values use -10000; replies include the trace column names.
	class PanelProbe
	{
	public:
		PanelProbe(lvgl_cbor::ProjectService &project, ObsController *obs);
		~PanelProbe();
		static bool accepts(const std::string &command);
		bool command(const std::string &command, lvgl_cbor::DataValue &reply, std::string &error);
		void poll(bool connected, uint64_t generation);

	private:
		struct State;
		std::unique_ptr<State> state_;
	};

}
