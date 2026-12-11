// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace naflexdeck
{
	struct AudioMeterSettings
	{
		double minimum_db{-60}, warning_db{-20}, error_db{-9}, clip_db{0};
		double decay_db_per_second{23.53};
		// Exponential integration time constant, not a 99-percent settling time.
		double magnitude_integration_seconds{0.3};
		uint64_t peak_hold_ms{20000}, input_peak_hold_ms{1000}, clip_hold_ms{1000}, stale_ms{500};
	};

	struct AudioMeterValue
	{
		bool valid{}, clipped{};
		double rms_db{-60}, peak_db{-60}, peak_hold_db{-60};
		double input_peak_db{-60}, input_peak_hold_db{-60};
		uint64_t sample_at{};
	};

	// One channel, no renderer or transport ownership. All timestamps share one
	// monotonic millisecond clock. push() preserves peaks between UI redraws;
	// tick() advances decay/integration without requiring another network packet.
	class AudioMeter
	{
	public:
		explicit AudioMeter(AudioMeterSettings settings = {})
		  : settings_(settings)
		{
			if(!std::isfinite(settings_.clip_db)) settings_.clip_db = 0;

			if(!std::isfinite(settings_.minimum_db) || settings_.minimum_db >= settings_.clip_db)
				settings_.minimum_db = settings_.clip_db - 60;

			if(!std::isfinite(settings_.warning_db)) settings_.warning_db = -20;

			settings_.warning_db = std::clamp(settings_.warning_db, settings_.minimum_db, settings_.clip_db);
			if(!std::isfinite(settings_.error_db)) settings_.error_db = -9;

			settings_.error_db = std::clamp(settings_.error_db, settings_.warning_db, settings_.clip_db);
			if(!std::isfinite(settings_.decay_db_per_second) || settings_.decay_db_per_second <= 0)
				settings_.decay_db_per_second = 23.53;

			if(!std::isfinite(settings_.magnitude_integration_seconds) ||
			    settings_.magnitude_integration_seconds <= 0) settings_.magnitude_integration_seconds = 0.3;

			reset();
		}

		void reset()
		{
			has_sample_ = clock_started_ = clip_seen_ = false;
			last_clock_ = last_sample_ = peak_hold_at_ = input_peak_hold_at_ = clip_at_ = 0;
			invalidate();
		}

		void push(uint64_t timestamp_ms, double rms_db, double peak_db, double input_peak_db)
		{
			if((has_sample_ && timestamp_ms < last_sample_) || (clock_started_ && timestamp_ms < last_clock_))
				return;

			advance(timestamp_ms);
			has_sample_ = true;
			last_sample_ = timestamp_ms;
			value_.sample_at = timestamp_ms;
			if(std::isnan(rms_db) || std::isnan(peak_db) || std::isnan(input_peak_db))
			{
				invalidate();
				return;
			}

			const bool fresh = !value_.valid;
			raw_rms_ = bounded(rms_db);
			raw_peak_ = bounded(peak_db);
			value_.input_peak_db = bounded(input_peak_db);
			if(fresh)
			{
				value_.rms_db = raw_rms_;
				value_.peak_db = raw_peak_;
			}

			value_.valid = true;
			value_.peak_db = std::max(value_.peak_db, raw_peak_);
			if(fresh || raw_peak_ >= value_.peak_hold_db)
			{
				value_.peak_hold_db = raw_peak_;
				peak_hold_at_ = timestamp_ms;
			}

			if(fresh || value_.input_peak_db >= value_.input_peak_hold_db)
			{
				value_.input_peak_hold_db = value_.input_peak_db;
				input_peak_hold_at_ = timestamp_ms;
			}

			if(peak_db >= settings_.clip_db)
			{
				clip_seen_ = value_.clipped = true;
				clip_at_ = timestamp_ms;
			}
		}

		const AudioMeterValue &tick(uint64_t now_ms)
		{
			advance(now_ms);
			return value_;
		}

		const AudioMeterValue &current() const
		{
			return value_;
		}

		const AudioMeterSettings &settings() const
		{
			return settings_;
		}

	private:
		double bounded(double value) const
		{
			return std::clamp(value, settings_.minimum_db, settings_.clip_db);
		}

		void invalidate()
		{
			value_.valid = value_.clipped = clip_seen_ = false;
			value_.rms_db = value_.peak_db = value_.peak_hold_db = settings_.minimum_db;
			value_.input_peak_db = value_.input_peak_hold_db = settings_.minimum_db;
			raw_rms_ = raw_peak_ = settings_.minimum_db;
		}

		void advance(uint64_t now_ms)
		{
			if(!clock_started_)
			{
				clock_started_ = true;
				last_clock_ = now_ms;
				return;
			}

			if(now_ms <= last_clock_) return;

			const double seconds = static_cast<double>(now_ms - last_clock_) / 1000;
			last_clock_ = now_ms;
			if(!value_.valid) return;

			if(now_ms - last_sample_ >= settings_.stale_ms)
			{
				invalidate();
				return;
			}

			value_.peak_db = std::max(raw_peak_, value_.peak_db - settings_.decay_db_per_second * seconds);
			const double blend = -std::expm1(-seconds / settings_.magnitude_integration_seconds);
			value_.rms_db += (raw_rms_ - value_.rms_db) * blend;
			if(now_ms - peak_hold_at_ >= settings_.peak_hold_ms)
			{
				value_.peak_hold_db = raw_peak_;
				peak_hold_at_ = now_ms;
			}

			if(now_ms - input_peak_hold_at_ >= settings_.input_peak_hold_ms)
			{
				value_.input_peak_hold_db = value_.input_peak_db;
				input_peak_hold_at_ = now_ms;
			}

			value_.clipped = clip_seen_ && now_ms - clip_at_ < settings_.clip_hold_ms;
		}

		AudioMeterSettings settings_;
		AudioMeterValue value_;
		double raw_rms_{}, raw_peak_{};
		bool has_sample_{}, clock_started_{}, clip_seen_{};
		uint64_t last_clock_{}, last_sample_{}, peak_hold_at_{}, input_peak_hold_at_{}, clip_at_{};
	};
}
