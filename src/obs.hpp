// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#pragma once

#include <NaWServer/backends/tcp_transport.h>
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace naflexdeck
{
	enum class ObsPage { Console, Audio, Details, Fonts };
	inline bool audio_page(ObsPage page)
	{
		return page == ObsPage::Audio || page == ObsPage::Console;
	}

	enum class RecordState { Unknown, Stopped, Recording, Paused, Starting, Stopping, Pausing, Resuming };
	enum class ObsAction { Start, Stop, Pause, Resume, Scene, Transition, Mute, Gain, Refresh, Verify };

	struct ObsSettings
	{
		std::string address;
		uint16_t port{4455};
		std::string password;
		unsigned stop_confirmation_ms{4000};
	};

	struct ObsInput
	{
		std::string name;
		std::string uuid, kind, unversioned_kind;
		uint32_t caps{};
		bool caps_known{};
		// These are OBS Program/UI source states, not audio activity or signal level.
		bool active_known{}, active{}, showing{};
		bool audio_enabled_known{}, audio_enabled{};
		// Channel evidence survives silence; source reconfiguration/reconnect resets it.
		bool audio_observed{};
		// Standard obs-websocket does not expose frontend private mixer visibility.
		bool mixer_visible_known{}, mixer_visible{};
		bool known{}, muted{};
		double gain_db{-100};
		double gain_mul{1};
		std::array<double, 2> meter_db{{-100, -100}};
		std::array<double, 2> magnitude_db{{-100, -100}}, input_peak_db{{-100, -100}};
		unsigned channels{};
		uint64_t meter_at{};
	};

	enum class ObsAudioEvidence { Unconfirmed = 0, Declared = 1, Configured = 2, Observed = 3 };
	inline ObsAudioEvidence obs_audio_evidence(const ObsInput &input)
	{
		if(!input.known) return ObsAudioEvidence::Unconfirmed;

		if(input.audio_observed) return ObsAudioEvidence::Observed;

		if(input.audio_enabled_known && input.audio_enabled) return ObsAudioEvidence::Configured;

		if(input.caps_known && (input.caps & 2u) && !(input.caps & 1u)) return ObsAudioEvidence::Declared;

		return ObsAudioEvidence::Unconfirmed;
	}

	struct ObsTraffic
	{
		uint64_t sent_messages{}, received_messages{}, sent_bytes{}, received_bytes{};
		unsigned request_rtt_ms{};
	};

	struct ObsState
	{
		bool connected{}, ready{}, busy{}, studio{}, can_pause{}, streaming{}, transitioning{};
		RecordState recording{RecordState::Unknown};
		uint64_t duration_ms{}, revision{}, epoch{};
		unsigned reconnects{}, event_count{}, meter_events{}, request_count{};
		ObsTraffic traffic;
		std::string version, program, preview, path, pending, error;
		std::vector<std::string> scenes;
		std::vector<ObsInput> inputs;
	};

	struct ObsCommand
	{
		ObsAction action{};
		std::string target;
		double value{};
		uint64_t epoch{};
		bool silence{};
	};

	// UI only copies state and submits owned commands. run() owns the socket.
	class ObsController
	{
	public:
		explicit ObsController(ObsSettings settings);
		~ObsController();
		bool start();
		void stop();
		void enable(bool enabled);
		bool submit(ObsAction action, std::string target = {}, double value = 0, bool silence = false);
		void page(ObsPage page);
		ObsState snapshot() const;
		ObsState display_snapshot();
		const ObsSettings &settings() const;
		static uint64_t milliseconds();

	private:
		friend class ObsUiFixture;
		void run();
		ObsSettings settings_;
		mutable std::mutex mutex_;
		ObsState state_;
		std::vector<ObsCommand> commands_;
		ObsPage page_{ObsPage::Console};
		std::atomic<bool> stopping_{};
		std::atomic<bool> running_{};
		std::atomic<bool> enabled_{true};
		std::atomic<bool> reconnect_{};
		std::atomic<unsigned> displayed_meter_{};
		struct Worker;
		std::unique_ptr<Worker> worker_;
	};
}
