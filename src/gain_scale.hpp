// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#pragma once

#include <algorithm>
#include <cmath>

namespace naflexdeck
{

	struct GainIntent
	{
		double db;
		bool silence;
	};

	struct GainRange
	{
		double minimum_db{-96.0}, maximum_db{0.0};
		bool silence_at_min{true};
	};

	constexpr int gain_position_max = 1000;

	inline bool gain_range_valid(const GainRange &range)
	{
		return std::isfinite(range.minimum_db) && std::isfinite(range.maximum_db) &&
		       range.minimum_db >= -100.0 && range.maximum_db <= 26.0 && range.minimum_db < range.maximum_db;
	}

	// Continue the OBS logarithmic attenuation taper above unity with the same
	// derivative at 0 dB. This permits a configurable positive-gain range.
	inline double gain_coordinate(double db)
	{
		return db > 0.0 ? 1.0 + db / (6.0 * std::log(17.0)) :
		       std::log(102.0 / (6.0 - db)) / std::log(17.0);
	}

	inline int gain_position(double db, bool silence, const GainRange &requested_range)
	{
		const auto range = gain_range_valid(requested_range) ? requested_range : GainRange{};
		if(silence || std::isnan(db) || db <= range.minimum_db) return 0;

		if(db >= range.maximum_db) return gain_position_max;

		const double low = gain_coordinate(range.minimum_db), high = gain_coordinate(range.maximum_db);
		const double fraction = (gain_coordinate(db) - low) / (high - low);
		return std::clamp(static_cast<int>(std::lround(fraction * gain_position_max)), 0, gain_position_max);
	}

	// Bottom uses a finite diagnostic value, but must be sent as multiplier zero.
	// A finite -100 dB request is attenuation, not exact silence.
	inline GainIntent gain_intent(int position, const GainRange &requested_range)
	{
		const auto range = gain_range_valid(requested_range) ? requested_range : GainRange{};
		if(position <= 0) return {range.silence_at_min ? -100.0 : range.minimum_db, range.silence_at_min};

		if(position >= gain_position_max) return {range.maximum_db, false};

		const double fraction = static_cast<double>(position) / gain_position_max;
		const double low = gain_coordinate(range.minimum_db), high = gain_coordinate(range.maximum_db);
		const double coordinate = low + fraction * (high - low);
		return {coordinate > 1.0 ? (coordinate - 1.0) * 6.0 * std::log(17.0) :
		        6.0 - 102.0 * std::exp(-coordinate * std::log(17.0)), false};
	}

	inline int gain_position(double db, const GainRange &range, bool silence = false)
	{
		return gain_position(db, silence, range);
	}

	inline int gain_position(double db, bool silence = false)
	{
		return gain_position(db, silence, GainRange{});
	}

	inline GainIntent gain_intent(int position)
	{
		return gain_intent(position, GainRange{});
	}

} // namespace naflexdeck
