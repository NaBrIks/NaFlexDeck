// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "obs.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

namespace
{
	template<class Condition>
	bool wait(naflexdeck::ObsController &obs, Condition condition, unsigned timeout = 10000)
	{
		const auto deadline = naflexdeck::ObsController::milliseconds() + timeout;
		while(naflexdeck::ObsController::milliseconds() < deadline)
		{
			if(condition(obs.snapshot())) return true;

			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		}
		return false;
	}

}

// Explicit diagnostic entry point. --obs-test performs a short recording and
// restores the scene, mute and gain snapshots. Its caller must authorize this.
int verify_obs(naflexdeck::ObsController &obs, bool exercise)
{
	using namespace naflexdeck;
	if(!wait(obs, [](const auto &s) {
		return s.ready;
	}))
	{
		std::fprintf(stderr, "OBS connection failed: %s\n", obs.snapshot().error.c_str());
		return 1;
	}

	const auto original = obs.snapshot();
	std::printf("OBS %s snapshot: scenes=%zu audio=%zu state=%u studio=%u streaming=%u\n",
	    original.version.c_str(), original.scenes.size(), original.inputs.size(),
	    static_cast<unsigned>(original.recording), original.studio, original.streaming);
	auto command = [&](ObsAction action, const std::string &target = std::string{}, double value = 0) {
			if(!obs.submit(action, target, value)) return false;

			if(!wait(obs, [](const auto &state) {
			return !state.busy;
		})) return false;

			const auto state = obs.snapshot();
			if(!state.ready || !state.error.empty())
			{
				std::fprintf(stderr, "Command %u failed: %s\n", static_cast<unsigned>(action), state.error.c_str());
				return false;
			}

			return true;
		};
	bool ok = command(ObsAction::Verify);
	std::puts(ok ? "PASS same-value studio setter" : "FAIL same-value studio setter");
	obs.page(ObsPage::Audio);
	const bool meters = wait(obs, [&](const auto &s) {
		return s.meter_events > original.meter_events + 3;
	}, 5000);
	std::printf("%s InputVolumeMeters subscribed\n", meters ? "PASS" : "FAIL");
	ok &= meters;
	if(!exercise) return ok ? 0 : 1;

	if(original.recording != RecordState::Stopped || original.streaming)
	{
		std::puts("OBS is in use; live control exercise skipped");
		return 2;
	}

	// Print the restorable snapshot to the caller's local log before mutations.
	std::printf("RESTORE studio=%u program=%s preview=%s\n", original.studio,
	    original.program.c_str(), original.preview.c_str());
	for(const auto &input : original.inputs)
		std::printf("RESTORE input=%s mute=%u gain=%.6f\n", input.name.c_str(), input.muted, input.gain_db);
	std::fflush(stdout);
	bool created_recording{};
	auto record_is = [&](RecordState desired) {
			return wait(obs, [&](const auto &state) {
			return state.ready && !state.busy && state.recording == desired;
		}, 6000);
		};
	if(ok)
	{
		created_recording = command(ObsAction::Start);
		ok &= created_recording && record_is(RecordState::Recording);
		std::printf("%s StartRecord confirmed\n", ok ? "PASS" : "FAIL");
	}

	if(created_recording)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(1200));
		if(original.can_pause)
		{
			const bool paused = command(ObsAction::Pause);
			if(paused)
			{
				ok &= record_is(RecordState::Paused);
				ok &= command(ObsAction::Resume) && record_is(RecordState::Recording);
				std::printf("%s PauseRecord/ResumeRecord confirmed\n", ok ? "PASS" : "FAIL");
			}
			else std::puts("Pause unsupported by current recording output; command rejection shown");
		}

		ok &= command(ObsAction::Stop) && record_is(RecordState::Stopped);
		std::printf("%s StopRecord confirmed; file=%s\n", ok ? "PASS" : "FAIL", obs.snapshot().path.c_str());
	}

	auto alternative = std::find_if(original.scenes.begin(), original.scenes.end(),
	        [&](const auto &name) {
		return name != (original.studio ? original.preview : original.program);
	});
	if(ok && alternative != original.scenes.end())
	{
		ok &= command(ObsAction::Scene, *alternative);
		const auto changed = obs.snapshot();
		ok &= wait(obs, [&](const auto &s) {
			return !s.transitioning &&
			       (original.studio ? s.preview : s.program) == *alternative;
		});
		std::printf("%s scene selection confirmed\n", ok ? "PASS" : "FAIL");
		if(original.studio)
		{
			ok &= command(ObsAction::Transition);
			ok &= wait(obs, [&](const auto &s) {
				return !s.transitioning && s.program == *alternative;
			});
			std::printf("%s studio transition confirmed\n", ok ? "PASS" : "FAIL");
		}
	}

	if(ok && !original.inputs.empty())
	{
		const auto &input = original.inputs.front();
		ok &= command(ObsAction::Mute, input.name, !input.muted);
		auto check = obs.snapshot();
		ok &= !check.inputs.empty() && check.inputs.front().muted != input.muted;
		ok &= command(ObsAction::Gain, input.name, std::max(-99.0, input.gain_db - 3));
		check = obs.snapshot();
		ok &= !check.inputs.empty() && std::abs(check.inputs.front().gain_db - std::max(-99.0,
		        input.gain_db - 3)) < 0.1;
		std::printf("%s mute and gain confirmed\n", ok ? "PASS" : "FAIL");
	}

	bool restored = true;
	// Always attempt restoration, including a command timeout or rejection.
	if(created_recording && obs.snapshot().recording != RecordState::Stopped)
		restored &= command(ObsAction::Stop);

	if(original.studio && obs.snapshot().program != original.program)
	{
		restored &= command(ObsAction::Scene, original.program);
		restored &= command(ObsAction::Transition);
		restored &= wait(obs, [&](const auto &s) {
			return !s.transitioning && s.program == original.program;
		});
	}

	restored &= command(ObsAction::Scene, original.studio ? original.preview : original.program);
	restored &= wait(obs, [&](const auto &s) {
		return !s.transitioning &&
		       (original.studio ? s.preview == original.preview : s.program == original.program);
	});
	for(const auto &input : original.inputs)
	{
		restored &= command(ObsAction::Mute, input.name, input.muted);
		restored &= command(ObsAction::Gain, input.name, input.gain_db);
	}
	restored &= command(ObsAction::Refresh);
	restored &= record_is(RecordState::Stopped);
	const auto final = obs.snapshot();
	restored &= final.studio == original.studio && final.program == original.program &&
	    (!original.studio || final.preview == original.preview) && final.recording == RecordState::Stopped &&
	    final.streaming == original.streaming && final.inputs.size() == original.inputs.size();
	for(size_t i = 0; i < std::min(final.inputs.size(), original.inputs.size()); ++i)
		restored &= final.inputs[i].name == original.inputs[i].name &&
		    final.inputs[i].muted == original.inputs[i].muted &&
		    std::abs(final.inputs[i].gain_db - original.inputs[i].gain_db) < 0.1;
	std::printf("%s original scene/mute/gain/record/stream state restored; events=%u meters=%u requests=%u\n",
	    restored ? "PASS" : "FAIL", final .event_count, final .meter_events, final .request_count);
	std::fflush(stdout);
	return ok && restored ? 0 : 1;
}
