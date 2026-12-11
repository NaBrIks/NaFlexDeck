// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "audio_meter.hpp"
#include <cmath>
#include <cstdio>
#include <limits>

int main()
{
	using namespace naflexdeck;
	unsigned failures{};
	auto check = [&](bool result, const char *name) {
			std::printf("%s %s\n", result ? "PASS" : "FAIL", name);
			if(!result) ++failures;
		};
	auto near = [](double a, double b) {
			return std::abs(a - b) < 0.000001;
		};

	AudioMeter pulse;
	check(!pulse.current().valid, "initial value is unknown");
	pulse.push(0, -30, -24, -18);
	check(pulse.current().valid && near(pulse.current().peak_db, -24), "timestamp zero is a valid sample");
	pulse.push(10, -20, -3, -1);
	pulse.push(20, -40, -40, -40);
	const auto held = pulse.tick(33);
	check(near(held.peak_hold_db, -3) && near(held.input_peak_hold_db, -1),
	    "brief pulse survives multiple pushes before redraw");
	check(held.peak_db > -4 && held.peak_db < -3, "peak rises immediately and falls by elapsed time");

	auto cadence = [](uint64_t packet_ms, uint64_t redraw_ms) {
			AudioMeter meter;
			meter.push(0, -18, -6, -6);
			meter.push(1, -60, -60, -60);
			for(uint64_t t = 2; t <= 401; ++t)
			{
				if((t - 1) % packet_ms == 0) meter.push(t, -60, -60, -60);

				if((t - 1) % redraw_ms == 0) meter.tick(t);
			}
			return meter.tick(401);
		};
	const auto normal = cadence(50, 33), fast = cadence(25, 11), slow = cadence(100, 80);
	check(normal.valid && near(normal.peak_db, -6 - 23.53 * 0.4),
	    "50 ms packets and 33 ms redraw use physical decay rate");
	check(near(normal.peak_db, fast.peak_db) && near(normal.peak_db, slow.peak_db),
	    "peak decay is independent of receive and redraw cadence");
	check(near(normal.rms_db, fast.rms_db) && near(normal.rms_db, slow.rms_db),
	    "exponential magnitude integration is independent of frame count");
	check(near(normal.rms_db, -60 + 42 * std::exp(-0.4 / 0.3)),
	    "magnitude uses the documented 300 ms time constant");

	AudioMeter silence;
	silence.push(0, -INFINITY, -INFINITY, -INFINITY);
	check(silence.tick(499).valid && near(silence.current().peak_db, -60), "known silence remains valid");
	check(!silence.tick(500).valid, "missing samples become unknown at 500 ms");
	silence.push(501, -32, -21, -16);
	check(silence.current().valid && near(silence.current().peak_db, -21), "new sample recovers without old peak");

	AudioMeter holds;
	holds.push(0, -10, 0.5, 1);
	check(holds.current().clipped && near(holds.current().peak_hold_db, 0), "overload sets clipped and bounded peak");
	for(uint64_t t = 50; t <= 19950; t += 50)
		holds.push(t, -40, -35, -30);

	check(near(holds.current().peak_hold_db, 0), "output peak remains held for 20 seconds");
	check(near(holds.current().input_peak_hold_db, -30), "input peak expires independently after one second");
	holds.push(20000, -40, -35, -30);
	check(near(holds.current().peak_hold_db, -35), "output hold expires at configured duration");
	check(!holds.current().clipped, "clip indication clears with quiet samples");

	AudioMeter clipping;
	clipping.push(0, -10, 0, -1);
	for(uint64_t t = 50; t < 1000; t += 50)
		clipping.push(t, -40, -30, -20);

	check(clipping.tick(999).clipped, "clip remains visible for one second");
	check(!clipping.tick(1000).clipped, "clip timer clears exactly at one second");
	clipping.push(1001, -10, 0, 0);
	check(!clipping.tick(1501).valid && !clipping.current().clipped, "stale source clears clip indication");

	AudioMeter malformed;
	malformed.push(0, -20, -10, -5);
	malformed.push(10, std::numeric_limits<double>::quiet_NaN(), -10, -5);
	check(!malformed.current().valid && std::isfinite(malformed.current().rms_db),
	    "NaN is unknown and never enters display arithmetic");
	malformed.push(20, -20, -10, -5);
	malformed.push(19, 0, 0, 0);
	check(malformed.current().valid && near(malformed.current().peak_db, -10),
	    "late sample cannot rewind the clock or resurrect an old peak");
	malformed.reset();
	check(!malformed.current().valid && !malformed.current().clipped, "reset clears display and time history");

	AudioMeterSettings custom;
	custom.decay_db_per_second = 12;
	custom.stale_ms = 2000;
	AudioMeter configured(custom);
	configured.push(0, -12, -6, -6);
	configured.push(1, -60, -60, -60);
	check(near(configured.tick(1001).peak_db, -18), "decay configuration is applied in dB per second");
	std::printf("Audio meter verification finished: %u failures\n", failures);
	return failures ? 1 : 0;
}
