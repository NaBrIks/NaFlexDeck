// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "gain_scale.hpp"

#include <cmath>
#include <cstdio>
#include <limits>

int main()
{
	using namespace naflexdeck;
	unsigned failures{}, checks{};
	auto check = [&](bool result, const char *name) {
			++checks;
			std::printf("%s %s\n", result ? "PASS" : "FAIL", name);
			if(!result) ++failures;
		};
	auto every_step = [&](bool result, const char *name) {
			++checks;
			if(!result) { ++failures; std::printf("FAIL %s\n", name); }
		};
	auto near = [](double actual, double expected) {
			return std::abs(actual - expected) < 0.00000001;
		};

	const auto bottom = gain_intent(0), top = gain_intent(gain_position_max);
	check(bottom.silence && near(bottom.db, -100.0), "bottom explicitly requests multiplier zero");
	check(!top.silence && near(top.db, 0.0), "top requests unity gain");
	check(gain_intent(-1).silence && gain_intent(std::numeric_limits<int>::min()).silence,
	    "positions below bottom clamp to silence");
	check(near(gain_intent(1001).db, 0.0) && !gain_intent(std::numeric_limits<int>::max()).silence,
	    "positions above top clamp to unity gain");
	check(near(gain_intent(500).db, -18.73863375370596), "middle follows the logarithmic taper");
	check(near(gain_intent(250).db, -44.23286417155614), "quarter position matches the reference value");
	check(near(gain_intent(750).db, -6.183259109213585), "three-quarter position matches the reference value");
	check(gain_position(-6.0) == 755 && gain_position(-12.0) == 612 && gain_position(-24.0) == 432,
	    "decibel ticks use logarithmic positions");

	bool ordered = true, finite = true, roundtrip = true;
	double previous = -100.0;
	for(int position = 1; position < gain_position_max; ++position)
	{
		const auto intent = gain_intent(position);
		ordered = ordered && intent.db > previous;
		finite = finite && std::isfinite(intent.db) && intent.db > -96.0 && intent.db < 0.0 && !intent.silence;
		roundtrip = roundtrip && gain_position(intent.db, intent.silence) == position;
		previous = intent.db;
	}
	check(ordered, "every finite fader step increases gain strictly");
	check(finite, "interior steps are finite attenuation and never exact silence");
	check(roundtrip, "every interior step survives an inverse projection");
	check(gain_position(bottom.db, bottom.silence) == 0 && gain_position(top.db, top.silence) == 1000,
	    "both endpoint intents project to their endpoint positions");

	const double confirmed_positive = 6.0;
	check(gain_position(confirmed_positive) == 1000 && near(confirmed_positive, 6.0),
	    "positive confirmed gain projects to top without changing the source value");
	check(gain_position(-100.0) == 0 && gain_position(-96.0) == 0 && gain_position(-200.0) == 0,
	    "finite gain below the visual range projects to bottom");
	const GainIntent finite_floor{-100.0, false};
	check(finite_floor.db == bottom.db && finite_floor.silence != bottom.silence,
	    "finite minus-100 dB remains distinct from exact silence");
	check(gain_position(6.0, true) == 0, "explicit silence overrides a stale gain value");
	check(gain_position(std::numeric_limits<double>::quiet_NaN()) == 0,
	    "NaN cannot enter integer projection arithmetic");
	check(gain_position(-std::numeric_limits<double>::infinity()) == 0 &&
	    gain_position(std::numeric_limits<double>::infinity()) == 1000,
	    "infinite values project stably to their respective limits");
	check(gain_position(-std::numeric_limits<double>::max()) == 0 &&
	    gain_position(std::numeric_limits<double>::max()) == 1000,
	    "extreme finite gain projects without overflow");

	const GainRange ranges[]{{-96, 0, true}, {-96, 26, true}, {-100, 26, false}, {-60, 12, false},
		{-20, -3, false}, {3, 15, false}, {-50, 0, false}, {-5, 5, true}};
	for(const auto &range : ranges)
	{
		every_step(gain_range_valid(range), "custom range is valid");
		previous = range.minimum_db;
		for(int position = 1; position < gain_position_max; ++position)
		{
			const auto intent = gain_intent(position, range);
			every_step(!intent.silence && std::isfinite(intent.db) && intent.db > previous &&
			    intent.db < range.maximum_db, "custom interior steps are finite and increase strictly");
			every_step(gain_position(intent.db, intent.silence, range) == position,
			    "each custom interior step survives inverse projection");
			previous = intent.db;
		}

		every_step(gain_position(range.minimum_db, false, range) == 0 &&
		    gain_position(range.maximum_db, false, range) == gain_position_max,
		    "custom bounds project to their exact endpoints");
		every_step(gain_intent(0, range).silence == range.silence_at_min,
		    "custom minimum distinguishes exact silence from finite gain");
		every_step(gain_intent(gain_position_max, range).db == range.maximum_db,
		    "custom upper endpoint retains its exact configured gain");
	}
	check(gain_position(0.0, ranges[1]) > 0 && gain_position(0.0, ranges[1]) < gain_position_max,
	    "unity marker lies inside a range with positive headroom");
	check(gain_intent(0, ranges[2]).db == -100.0 && !gain_intent(0, ranges[2]).silence,
	    "finite configured minus-100 dB is not exact silence");

	const GainRange invalid_ranges[]{{0, 0, true}, {10, -10, false}, {-101, 2, true}, {-5, 27, true},
		{-5, std::numeric_limits<double>::infinity(), true}};
	for(const auto &range : invalid_ranges)
	{
		every_step(!gain_range_valid(range), "invalid or non-finite range is rejected");
		every_step(gain_position(-6.0, range) == gain_position(-6.0),
		    "invalid range projection falls back safely");
		every_step(near(gain_intent(500, range).db, gain_intent(500).db),
		    "invalid range inverse falls back safely");
	}
	const double epsilon = 0.00001;
	const double left_slope = (gain_coordinate(0.0) - gain_coordinate(-epsilon)) / epsilon;
	const double right_slope = (gain_coordinate(epsilon) - gain_coordinate(0.0)) / epsilon;
	check(std::abs(left_slope - right_slope) < 0.0000001,
	    "extended logarithmic taper has a continuous derivative at unity");
	check(gain_position(std::numeric_limits<double>::quiet_NaN(), ranges[1]) == 0,
	    "custom projection rejects NaN before integer arithmetic");

	std::printf("Gain scale verification finished: %u checks, %u failures\n", checks, failures);
	return failures ? 1 : 0;
}
