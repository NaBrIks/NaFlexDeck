// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "obs.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>

int main(int argc, char **argv)
{
	using namespace naflexdeck;
	const bool invalid_contract = argc == 3 && std::string(argv[2]) == "--invalid-contract";
	if(argc != 2 && !invalid_contract) return 1;

	ObsController obs({"127.0.0.1", static_cast<uint16_t>(std::atoi(argv[1])), "test-password"});
	unsigned failures{};
	auto check = [&](bool condition, const char *name) {
			std::printf("%s %s\n", condition ? "PASS" : "FAIL", name);
			if(!condition) ++failures;
		};
	auto wait = [&](auto condition) {
			const auto end = ObsController::milliseconds() + 10000;
			while(ObsController::milliseconds() < end)
			{
				if(condition(obs.snapshot())) return true;

				std::this_thread::sleep_for(std::chrono::milliseconds(10));
			}
			return false;
		};
	if(invalid_contract)
	{
		obs.page(ObsPage::Audio);
		check(obs.start(), "contract-negative worker starts");
		check(wait([](const auto &s) {
			return !s.ready && s.error.compare(0, 10, "OBS input ") == 0 &&
			       s.error.find("contract") != std::string::npos;
		}), "malformed required OBS input fields produce an explicit contract error");
		check(obs.snapshot().inputs.empty(), "malformed snapshot does not publish partial input state");
		obs.stop();
		return failures ? 1 : 0;
	}

	ObsInput evidence;
	check(obs_audio_evidence(evidence) == ObsAudioEvidence::Unconfirmed,
	    "unread input has no audio evidence");
	evidence.known = true;
	check(obs_audio_evidence(evidence) == ObsAudioEvidence::Unconfirmed,
	    "readable input with unavailable capability metadata does not claim declared audio");
	evidence.caps_known = true;
	evidence.caps = 2;
	check(obs_audio_evidence(evidence) == ObsAudioEvidence::Declared,
	    "audio-only input stays declared without meter channels");
	evidence.caps = 3;
	evidence.active_known = evidence.active = evidence.showing = true;
	check(obs_audio_evidence(evidence) == ObsAudioEvidence::Unconfirmed,
	    "mixed source Program visibility does not prove an audio path");
	evidence.audio_enabled_known = evidence.audio_enabled = true;
	check(obs_audio_evidence(evidence) == ObsAudioEvidence::Configured,
	    "explicitly enabled capture is configured without meter channels");
	evidence.audio_observed = true;
	check(obs_audio_evidence(evidence) == ObsAudioEvidence::Observed,
	    "actual channel evidence takes precedence over configuration");
	evidence.known = false;
	check(obs_audio_evidence(evidence) == ObsAudioEvidence::Unconfirmed,
	    "unread input cannot claim retained channel evidence");
	obs.page(ObsPage::Audio);
	check(obs.start(), "worker starts");
	check(wait([](const auto &s) {
		return s.ready && s.meter_events >= 8;
	}),
	    "authenticated snapshot and interleaved meter events");
	const auto original = obs.snapshot();
	check(original.inputs.size() == 4 && original.recording == RecordState::Stopped, "complete initial snapshot");
	if(original.inputs.empty()) return 1;

	check(original.inputs.size() == 4 && original.inputs[0].name == "Audio input" &&
	    original.inputs[1].name == "Camera" && original.inputs[2].name == "Enabled capture" &&
	    original.inputs[3].name == "Third-party audio",
	    "stable source order excludes only known video and disabled built-in capture audio");
	check(original.inputs.front().uuid == "audio-id" && original.inputs.front().kind == "wasapi_input_capture" &&
	    original.inputs.front().caps_known && original.inputs.front().caps == 130,
	    "snapshot retains actual source identity and audio capability metadata");
	check(original.inputs.front().active_known && original.inputs.front().active && original.inputs.front().showing &&
	    original.inputs.size() > 1 && original.inputs[1].active_known && !original.inputs[1].active &&
	    original.inputs[1].showing, "Program source activity is independent from UI showing and meter silence");
	check(original.inputs.size() > 2 && original.inputs[2].audio_enabled_known && original.inputs[2].audio_enabled,
	    "explicit capture audio enables a built-in source despite absent default audio setting");
	check(!original.inputs.front().mixer_visible_known,
	    "standard websocket does not claim knowledge of private frontend mixer visibility");
	check(original.inputs.size() == 4 && !original.inputs[3].active_known && original.ready && original.error.empty(),
	    "unavailable activity remains unknown without hiding the source or failing the snapshot");
	check(original.inputs.size() == 4 && original.inputs[1].audio_observed &&
	    original.inputs[1].channels == 1 && !original.inputs[1].active &&
	    obs_audio_evidence(original.inputs[1]) == ObsAudioEvidence::Observed,
	    "all-zero meter channel proves an audio path independently of Program activity");
	check(original.inputs.size() == 4 && !original.inputs[2].audio_observed &&
	    original.inputs[3].audio_observed && original.inputs[3].uuid == "plugin-id",
	    "malformed channels do not prove audio while a valid UUID source channel does");

	check(original.inputs.front().gain_db == 0 && original.inputs.front().gain_mul == 1,
	    "initial full snapshot includes the actual gain multiplier");
	check(original.inputs.front().channels == 2 && original.inputs.front().meter_db[0] > -3 &&
	    original.inputs.front().magnitude_db[0] < -39, "UI mailbox preserves brief peak separately from RMS");
	(void)obs.display_snapshot();
	check(wait([&](const auto &s) {
		return s.meter_events >= original.meter_events + 2 && s.inputs.front().meter_db[0] < -10;
	}), "consumed peak window starts afresh without retaining stale maximum");

	check(obs.submit(ObsAction::Gain, original.inputs.front().name, -12), "gain queued");
	check(wait([](const auto &s) {
		return !s.busy && !s.error.empty();
	}), "OBS rejection reaches UI state");
	check(obs.snapshot().ready && obs.snapshot().inputs.front().gain_db == 0,
	    "rejected setter preserves confirmed gain");
	check(obs.submit(ObsAction::Gain, original.inputs.front().name, -6), "continuous gain begins");
	std::this_thread::sleep_for(std::chrono::milliseconds(60));
	check(obs.submit(ObsAction::Gain, original.inputs.front().name, -8) &&
	    obs.submit(ObsAction::Gain, original.inputs.front().name, -10) &&
	    obs.submit(ObsAction::Gain, original.inputs.front().name, -14),
	    "new gain target remains accepted during pending");
	check(wait([](const auto &s) {
		return !s.busy && s.inputs.front().gain_db == -14;
	}), "only latest waiting gain is confirmed after delayed response");
	auto volume_is = [](const auto &state, double db, double multiplier) {
			return !state.busy && !state.inputs.empty() && std::abs(state.inputs.front().gain_db - db) < 0.000001 &&
			       std::abs(state.inputs.front().gain_mul - multiplier) < 0.000000000001;
		};
	check(obs.submit(ObsAction::Gain, original.inputs.front().name, -100), "finite minus-100 dB queued");
	check(wait([&](const auto &s) {
		return volume_is(s, -100, 0.00001);
	}), "snapshot preserves a finite minus-100 dB multiplier");
	check(obs.submit(ObsAction::Gain, original.inputs.front().name, -100, true), "exact silence queued");
	check(wait([&](const auto &s) {
		return volume_is(s, -100, 0);
	}), "snapshot distinguishes exact silence from finite minus-100 dB");
	check(obs.submit(ObsAction::Gain, original.inputs.front().name, 6), "positive source gain queued");
	check(wait([&](const auto &s) {
		return volume_is(s, 6, std::pow(10.0, 0.3));
	}), "snapshot keeps confirmed positive gain and its multiplier");

	check(obs.submit(ObsAction::Gain, original.inputs.front().name, -4), "delayed gain starts before silence");
	std::this_thread::sleep_for(std::chrono::milliseconds(60));
	check(obs.submit(ObsAction::Gain, original.inputs.front().name, -100, true) &&
	    obs.submit(ObsAction::Gain, original.inputs.front().name, -100, false) &&
	    obs.submit(ObsAction::Gain, original.inputs.front().name, -100, true),
	    "latest waiting target can replace attenuation with exact silence");
	check(wait([&](const auto &s) {
		return volume_is(s, -100, 0);
	}), "coalesced gain queue preserves the final silence flag");
	check(obs.submit(ObsAction::Gain, original.inputs.front().name, -2), "delayed gain starts before attenuation");
	std::this_thread::sleep_for(std::chrono::milliseconds(60));
	check(obs.submit(ObsAction::Gain, original.inputs.front().name, -100, true) &&
	    obs.submit(ObsAction::Gain, original.inputs.front().name, -100, false),
	    "latest waiting target can replace silence with finite attenuation");
	check(wait([&](const auto &s) {
		return volume_is(s, -100, 0.00001);
	}), "coalesced gain queue clears an obsolete silence flag");

	const auto audio_events = obs.snapshot().meter_events;
	obs.page(ObsPage::Console);
	check(wait([&](const auto &s) {
		return volume_is(s, -100, 0) && s.meter_events > audio_events && s.inputs.size() == 4 &&
		       s.inputs[1].active_known && s.inputs[1].active && !s.inputs[1].showing;
	}), "console receives meters and an external exact-silence event");
	check(obs.snapshot().inputs[1].name == "Camera",
	    "UUID source events update activity without reordering or requiring a current event name");
	const auto console_silence_events = obs.snapshot().meter_events;
	obs.page(ObsPage::Audio);
	check(wait([&](const auto &s) {
		return volume_is(s, -100, 0.00001) && s.meter_events > console_silence_events && s.inputs.size() == 4 &&
		       !s.inputs[1].active && s.inputs[1].showing;
	}), "audio page receives meters and distinguishes an external finite-floor event");
	obs.page(ObsPage::Fonts);
	check(wait([&](const auto &s) {
		return volume_is(s, 6, std::pow(10.0, 0.3)) && s.inputs.front().meter_at == 0;
	}), "fonts page unsubscribes meters and preserves an external positive-gain event");
	obs.page(ObsPage::Console);
	check(wait([&](const auto &s) {
		return volume_is(s, 6, std::pow(10.0, 0.3)) && s.inputs.size() == 5 &&
		       s.inputs[1].name == "Disabled window" && s.inputs[1].audio_enabled_known &&
		       s.inputs[1].audio_enabled && s.inputs[2].name == "Camera";
	}), "console subscribes to meters and settings event refreshes newly enabled source in stable list order");
	const auto console_events = obs.snapshot().meter_events;
	check(wait([&](const auto &s) {
		return s.meter_events > console_events && s.inputs[1].channels == 0;
	}), "freshly enabled source preserves its own empty-channel meter state");
	obs.page(ObsPage::Details);
	check(wait([&](const auto &s) {
		return volume_is(s, 0, 1) && s.inputs.size() == 4 && s.inputs[1].name == "Camera";
	}), "details keeps ordinary input-volume events after unsubscribing meters");
	const auto details_events = obs.snapshot().meter_events;
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	check(obs.snapshot().meter_events == details_events, "details receives no high-volume meter events");
	obs.page(ObsPage::Audio);
	check(wait([&](const auto &s) {
		return volume_is(s, -14, std::pow(10.0, -0.7)) && s.meter_events > details_events;
	}), "audio page restores its meter subscription and ordinary volume events");
	check(wait([](const auto &s) {
		return s.inputs.size() == 4 && s.inputs[1].muted && !s.inputs[1].active &&
		       s.inputs[1].channels == 0 && s.inputs[1].audio_observed && s.inputs[3].audio_observed;
	}), "mute, inactive Program state and later empty channels preserve observed audio");
	obs.page(ObsPage::Details);
	check(wait([](const auto &s) {
		return s.inputs.size() == 4 && s.inputs[1].meter_at == 0 && s.inputs[1].audio_observed;
	}), "unsubscribing stale meters preserves channel evidence");
	auto refresh = [&](unsigned phase) {
			if(!obs.submit(ObsAction::Refresh)) return false;

			return wait([&](const auto &s) {
			return s.ready && !s.busy && s.version == "latch-" + std::to_string(phase);
		});
		};
	check(refresh(1) && obs.snapshot().inputs.size() == 4 &&
	    obs.snapshot().inputs[1].audio_observed && obs.snapshot().inputs[3].audio_observed,
	    "ordinary refresh preserves source UUID evidence without new meters");
	check(refresh(2) && obs.snapshot().inputs.size() == 4 &&
	    obs.snapshot().inputs[1].name == "Renamed camera" && obs.snapshot().inputs[1].audio_observed &&
	    !obs.snapshot().inputs[3].audio_observed,
	    "refresh preserves renamed UUID identity but does not transfer evidence to a replacement UUID");
	check(refresh(3) && obs.snapshot().inputs.size() == 4 &&
	    !obs.snapshot().inputs[1].audio_observed && obs.snapshot().inputs[0].audio_observed,
	    "settings event during snapshot resets only its UUID source and cannot resurrect the old latch");
	obs.page(ObsPage::Audio);
	check(wait([](const auto &s) {
		return s.inputs.size() == 4 && s.inputs[1].audio_observed && s.inputs[1].channels == 1 &&
		       s.inputs[1].muted && !s.inputs[1].active;
	}), "new all-zero channel can confirm reconfigured audio while muted and Program-inactive");
	check(refresh(4) && wait([](const auto &s) {
		return s.inputs.size() == 4 && s.inputs[1].channels == 0 && s.inputs[1].audio_observed;
	}), "refreshed inventory retains observation when the source stops supplying channels");
	const auto traffic = obs.snapshot().traffic;
	check(traffic.sent_messages > 0 && traffic.received_messages > 0 && traffic.sent_bytes > 0 &&
	    traffic.received_bytes > 0, "network counters distinguish messages and payload bytes");
	check(obs.submit(ObsAction::Start), "start queued once");
	check(!obs.submit(ObsAction::Start), "duplicate start suppressed during pending");
	check(wait([](const auto &s) {
		return !s.ready && s.recording == RecordState::Unknown;
	}),
	    "disconnect clears REC and readiness");
	check(wait([&](const auto &s) {
		return s.ready && s.epoch > original.epoch;
	}), "reconnect takes a new snapshot");
	check(obs.snapshot().recording == RecordState::Recording && !obs.snapshot().busy,
	    "server outcome is recovered without replaying commands");
	check(volume_is(obs.snapshot(), -14, std::pow(10.0, -0.7)),
	    "reconnect full snapshot restores confirmed gain and multiplier");
	check(obs.snapshot().inputs.size() == 4 && !obs.snapshot().inputs[1].audio_observed &&
	    obs.snapshot().inputs[1].name == "Renamed camera",
	    "reconnect starts fresh channel evidence instead of carrying a previous connection latch");
	check(obs.submit(ObsAction::Stop), "explicit new stop accepted");
	check(wait([](const auto &s) {
		return !s.busy && s.recording == RecordState::Stopped && !s.path.empty();
	}),
	    "stop response and output file confirmed");
	obs.stop();
	return failures ? 1 : 0;
}
