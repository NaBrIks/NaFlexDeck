// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "obs.hpp"
#include <NaWServer/json.h>
#include <NaWServer/ws_client.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>

#ifdef ESP_PLATFORM
#include <NaWServer/backends/esp_idf_tcp.h>
#include <esp_timer.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mbedtls/base64.h>
#include <psa/crypto.h>
#else
#include <NaWServer/backends/windows_tcp.h>
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <chrono>
#include <thread>
#endif

namespace naflexdeck
{
	using namespace NaWServer;
	namespace
	{
		constexpr uint32_t normal_events = 2 | 4 | 8 | 16 | 64 | 1024 | (1 << 17) | (1 << 18);
		constexpr size_t max_scenes = 64, max_inputs = 16;
		constexpr size_t max_message = 65535;

		void sleep_ms(unsigned value)
		{
#ifdef ESP_PLATFORM
			vTaskDelay(pdMS_TO_TICKS(value));
#else
			std::this_thread::sleep_for(std::chrono::milliseconds(value));
#endif
		}

		bool hash_base64(std::string input, std::string &result)
		{
			unsigned char hash[32]{};
			unsigned char encoded[48]{};
#ifdef ESP_PLATFORM
			size_t hash_size{};
			if(psa_crypto_init() != PSA_SUCCESS || psa_hash_compute(PSA_ALG_SHA_256,
			    reinterpret_cast<const unsigned char *>(input.data()), input.size(), hash, sizeof(hash),
			    &hash_size) != PSA_SUCCESS || hash_size != sizeof(hash)) return false;

			size_t size{};
			if(mbedtls_base64_encode(encoded, sizeof(encoded), &size, hash, sizeof(hash))) return false;

			result.assign(reinterpret_cast<char *>(encoded), size);
#else
			BCRYPT_ALG_HANDLE algorithm{};
			if(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;

			const auto status = BCryptHash(algorithm, nullptr, 0,
			        reinterpret_cast<unsigned char *>(input.data()), static_cast<ULONG>(input.size()), hash,
			        sizeof(hash));
			BCryptCloseAlgorithmProvider(algorithm, 0);
			if(status < 0) return false;

			DWORD size = sizeof(encoded);
			if(!CryptBinaryToStringA(hash, sizeof(hash), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
			    reinterpret_cast<char *>(encoded), &size)) return false;

			result.assign(reinterpret_cast<char *>(encoded));
#endif
			std::fill(input.begin(), input.end(), 0);
			return true;
		}

		double db(double multiplier)
		{
			return multiplier > 0 ? std::clamp(20 * std::log10(multiplier), -100.0, 26.0) : -100;
		}

		class Session
		{
		public:
			Session(tcp::Transport &transport, const ObsSettings &settings, ObsState &state,
			    std::atomic<unsigned> &displayed_meter)
			  : settings_(settings), state_(state), displayed_meter_(displayed_meter),
			    json_(json_memory_.data(), json_memory_.size(), json::Limits{max_message, 4096, 2048, 12, 4096}),
			    client_(transport, {rx_.data(), rx_.size(), handshake_.data(), handshake_.size(),
			                        tx_.data(), tx_.size()}, options())
			{
			}

			bool open(ObsPage page)
			{
				const auto result = client_.connect({settings_.address.c_str(), settings_.port, nullptr, "/",
				                                     "obswebsocket.json"});
				if(!result)
					return fail("OBS connect: code=" + std::to_string(static_cast<int>(result.error)) +
					           " native=" + std::to_string(result.native_error) + " HTTP=" +
					           std::to_string(result.http_status));

				if(!expect(0, "OBS Hello missing")) return false;

				auto hello = data();
				std::string authentication;
				const auto auth = member(hello, "authentication");
				if(auth)
				{
					std::string secret;
					if(settings_.password.empty()) return fail("OBS password required");

					if(!hash_base64(settings_.password + text(member(auth, "salt")), secret) ||
					    !hash_base64(secret + text(member(auth, "challenge")), authentication))
						return fail("OBS authentication failed");
				}

				std::array<char, 1024> bytes{};
				json::Writer w(bytes.data(), bytes.size());
				w.append("{\"op\":1,\"d\":{\"rpcVersion\":1,\"eventSubscriptions\":");
				w.integer(uint64_t(subscription(page)));
				if(!authentication.empty())
				{
					w.append(",\"authentication\":");
					w.string(authentication);
				}

				w.append("}}");
				if(!send(w) || !expect(2, "OBS Identify failed")) return false;

				state_.connected = true;
				page_ = page;
				return snapshot();
			}

			bool alive() const
			{
				return client_.connected();
			}

			void close()
			{
				(void)client_.close();
			}

			bool set_page(ObsPage page)
			{
				if(page_ == page) return true;

				const auto request = "{\"op\":3,\"d\":{\"eventSubscriptions\":" +
				    std::to_string(subscription(page)) + "}}";
				if(!send_text(request)) return false;

				page_ = page;
				if(!audio_page(page))
					for(auto &input : state_.inputs)
						input.meter_at = 0;

				return true;
			}

			bool poll(unsigned timeout)
			{
				const auto op = receive(timeout);
				if(op == -2) return true;

				if(op == 5) return event();

				return op >= 0;
			}

			bool snapshot()
			{
				if(!request("GetVersion")) return false;

				const auto version = response();
				state_.version = text(member(version, "obsVersion"));
				const auto supported = member(version, "availableRequests");
				bool pause{}, resume{};
				for(size_t index = 0; index < json_.size(supported); ++index)
				{
					pause |= json_.equals(json_.element(supported, index), "PauseRecord");
					resume |= json_.equals(json_.element(supported, index), "ResumeRecord");
				}
				state_.can_pause = pause && resume;
				if(!request("GetStreamStatus")) return false;

				state_.streaming = flag(member(response(), "outputActive"));
				if(!record() || !scenes() || !inputs()) return false;

				state_.ready = true;
				return true;
			}

			bool record()
			{
				if(!request("GetRecordStatus")) return false;

				const auto value = response();
				state_.recording = flag(member(value, "outputActive")) ?
				    (flag(member(value, "outputPaused")) ? RecordState::Paused : RecordState::Recording) :
				    RecordState::Stopped;
				state_.duration_ms = static_cast<uint64_t>(number(member(value, "outputDuration")));
				return true;
			}

			bool scenes()
			{
				if(!request("GetStudioModeEnabled")) return false;

				state_.studio = flag(member(response(), "studioModeEnabled"));
				if(!request("GetSceneList")) return false;

				const auto value = response();
				state_.program = text(member(value, "currentProgramSceneName"));
				state_.preview = text(member(value, "currentPreviewSceneName"));
				const auto list = member(value, "scenes");
				if(json_.size(list) > max_scenes) return fail("OBS scene limit exceeded (64)");

				state_.scenes.clear();
				for(size_t index = 0; index < json_.size(list); ++index)
					state_.scenes.push_back(text(member(json_.element(list, index), "sceneName")));
				return true;
			}

			bool inputs()
			{
				if(!request("GetInputList")) return false;

				const auto list = member(response(), "inputs");
				if(list.type() != json::Type::Array)
					return fail("OBS input metadata contract: inputs must be an array");

				std::vector<ObsInput> candidates;
				if(json_.size(list) > 256) return fail("OBS source limit exceeded (256)");

				for(size_t index = 0; index < json_.size(list); ++index)
				{
					const auto item = json_.element(list, index);
					ObsInput input;
					input.name = text(member(item, "inputName"));
					input.uuid = text(member(item, "inputUuid"));
					input.kind = text(member(item, "inputKind"));
					input.unversioned_kind = text(member(item, "unversionedInputKind"));

					uint64_t caps{};
					input.caps_known = json_.unsignedInteger(member(item, "inputKindCaps"), caps);
					if(input.name.empty() || input.uuid.empty() || input.kind.empty() ||
					    input.unversioned_kind.empty() || !input.caps_known ||
					    caps > std::numeric_limits<uint32_t>::max())
						return fail("OBS input metadata contract: name, UUID, kinds and uint32 capabilities "
						           "are required");

					input.caps = static_cast<uint32_t>(caps);
					if((input.caps & 2) != 0)
						candidates.push_back(std::move(input));
				}
				std::vector<ObsInput> refreshed;
				for(auto &input : candidates)
				{
					if(!read_audio_enabled(input)) return false;

					if(input.audio_enabled_known && !input.audio_enabled) continue;

					if(!request("GetInputVolume", field("inputName", input.name)))
					{
						if(!alive()) return false;

						state_.error.clear();
						continue; // Video-only sources have no audio capability.
					}

					input.gain_db = number(member(response(), "inputVolumeDb"), -100);
					input.gain_mul = number(member(response(), "inputVolumeMul"), std::pow(10, input.gain_db / 20));
					if(!request("GetInputMute", field("inputName", input.name))) return false;

					input.muted = flag(member(response(), "inputMuted"));
					input.known = true;
					if(request("GetSourceActive", field("sourceName", input.name)))
					{
						input.active_known = json_.boolean(member(response(), "videoActive"), input.active);
						(void)json_.boolean(member(response(), "videoShowing"), input.showing);
					}
					else if(!alive()) return false;
					else state_.error.clear();

					if(refreshed.size() == max_inputs) return fail("OBS audio input limit exceeded (16)");

					refreshed.push_back(std::move(input));
				}
				// Requests can receive meter/settings events. Merge their latest evidence only
				// after all reads, so an interleaved settings reset cannot resurrect a latch.
				for(auto &input : refreshed)
					for(const auto &previous : state_.inputs)
						if(same_input(input, previous))
						{
							input.audio_observed = previous.audio_observed;
							break;
						}

				state_.inputs = std::move(refreshed);
				return true;
			}

			bool execute(const ObsCommand &command)
			{
				std::string type, args;
				switch(command.action)
				{
				case ObsAction::Start: type = "StartRecord"; break;
				case ObsAction::Stop: type = "StopRecord"; break;
				case ObsAction::Pause: type = "PauseRecord"; break;
				case ObsAction::Resume: type = "ResumeRecord"; break;
				case ObsAction::Transition: type = "TriggerStudioModeTransition"; break;
				case ObsAction::Scene:
					type = state_.studio ? "SetCurrentPreviewScene" : "SetCurrentProgramScene";
					args = field("sceneName", command.target);
					break;
				case ObsAction::Mute:
					type = "SetInputMute";
					args = field("inputName", command.target, "\"inputMuted\":" +
					        std::string(command.value != 0 ? "true" : "false"));
					break;
				case ObsAction::Gain:
					type = "SetInputVolume";
					args = field("inputName", command.target, command.silence ? "\"inputVolumeMul\":0" :
					        "\"inputVolumeDb\":" + std::to_string(std::clamp(command.value, -100.0, 26.0)));
					break;
				case ObsAction::Refresh: return snapshot();
				case ObsAction::Verify:
					if(!request("GetStudioModeEnabled")) return false;

					type = "SetStudioModeEnabled";
					args = flag(member(response(), "studioModeEnabled")) ?
					    "{\"studioModeEnabled\":true}" : "{\"studioModeEnabled\":false}";
					break;
				}
				const bool ok = request(type, args);
				const auto rejection = state_.error;
				if(!ok && (command.action == ObsAction::Pause || command.action == ObsAction::Resume))
					state_.can_pause = false;

				if(ok && command.action == ObsAction::Stop)
					state_.path = text(member(response(), "outputPath"), 1024);

				if(!alive()) return false;

				// A request result is followed by a fresh read. No optimistic REC/mute/gain.
				if(command.action == ObsAction::Start || command.action == ObsAction::Stop ||
				    command.action == ObsAction::Pause || command.action == ObsAction::Resume)
					(void)record();
				else if(command.action == ObsAction::Scene || command.action == ObsAction::Transition)
					(void)scenes();
				else if(command.action == ObsAction::Mute || command.action == ObsAction::Gain)
					(void)read_input(command.target, command.action == ObsAction::Gain);
				else if(command.action == ObsAction::Verify)
					(void)request("GetStudioModeEnabled");

				if(!ok) state_.error = rejection;

				return ok;
			}

		private:
			static bool same_input(const ObsInput &left, const ObsInput &right)
			{
				return !left.uuid.empty() && left.uuid == right.uuid;
			}

			bool matches_input(json::Value value, const ObsInput &input) const
			{
				return !input.uuid.empty() && json_.equals(member(value, "inputUuid"), input.uuid);
			}

			bool has_audio_channels(json::Value channels) const
			{
				if(!channels || channels.type() != json::Type::Array) return false;

				for(size_t channel = 0; channel < json_.size(channels); ++channel)
				{
					const auto levels = json_.element(channels, channel);
					if(levels.type() != json::Type::Array || json_.size(levels) < 3) continue;

					if(number(json_.element(levels, 0), -1) >= 0 &&
					    number(json_.element(levels, 1), -1) >= 0 &&
					    number(json_.element(levels, 2), -1) >= 0) return true;
				}
				return false;
			}

			bool read_audio_enabled(ObsInput &input)
			{
				// Only these built-in capture kinds have the documented capture_audio switch.
				// Other audio-capable inputs remain eligible, including silent/inactive inputs.
				const auto &kind = input.unversioned_kind;
				if(kind != "window_capture" && kind != "game_capture") return true;

				if(!request("GetInputSettings", field("inputName", input.name)))
				{
					if(!alive()) return false;

					state_.error.clear();
					return true;
				}

				const auto settings = member(response(), "inputSettings");
				if(json_.boolean(member(settings, "capture_audio"), input.audio_enabled))
				{
					input.audio_enabled_known = true;
					return true;
				}

				if(!request("GetInputDefaultSettings", field("inputKind", input.kind)))
				{
					if(!alive()) return false;

					state_.error.clear();
					return true;
				}

				const auto defaults = member(response(), "defaultInputSettings");
				if(!defaults || defaults.type() != json::Type::Object) return true;

				const auto enabled = member(defaults, "capture_audio");
				// OBS obs_data_get_bool returns false for an absent built-in setting.
				input.audio_enabled_known = !enabled || json_.boolean(enabled, input.audio_enabled);
				return true;
			}

			static WSClientOptions options()
			{
				WSClientOptions result;
				result.message_limit = max_message;
				return result;
			}

			uint32_t subscription(ObsPage page) const
			{
				return normal_events | (audio_page(page) ? (1 << 16) : 0);
			}

			json::Value member(json::Value v, const char *name) const
			{
				return json_.member(v, name);
			}

			json::Value data() const
			{
				return member(json_.root(), "d");
			}

			json::Value response() const
			{
				return member(data(), "responseData");
			}

			bool flag(json::Value v) const
			{
				bool b{}; (void)json_.boolean(v, b); return b;
			}

			double number(json::Value v, double missing = 0) const
			{
				double real{};
				int64_t integer{};
				if(json_.real(v, real)) return std::isfinite(real) ? real : missing;

				if(json_.signedInteger(v, integer)) return static_cast<double>(integer);

				return missing;
			}

			std::string text(json::Value v, size_t maximum = 256) const
			{
				std::array<char, 1025> out{};
				size_t size{};
				if(!v || v.type() == json::Type::Null) return {};

				if(!json_.decode(v, out.data(), std::min(maximum + 1, out.size()), size)) return {};

				return {out.data(), size};
			}

			std::string field(const char *key, const std::string &value, const std::string &extra = {})
			{
				std::array<char, 2048> out{};
				json::Writer w(out.data(), out.size());
				w.append("{");
				w.string(key);
				w.append(":");
				w.string(value);
				if(!extra.empty()) { w.append(","); w.append(extra); }

				w.append("}");
				return std::string(w.fragment());
			}

			bool fail(const std::string &reason)
			{
				state_.error = reason;
				state_.ready = false;
				(void)client_.abort();
				return false;
			}

			bool send(json::Writer &w)
			{
				if(!w.finish(json_memory_.data(), json_memory_.size(), json::Limits{2048, 1024, 32, 8, 128}) ||
				    !send_text(w.view())) return fail("OBS send failed");

				return true;
			}

			bool send_text(std::string_view bytes)
			{
				if(!client_.sendText(bytes)) return fail("OBS send failed");

				++state_.traffic.sent_messages;
				state_.traffic.sent_bytes += bytes.size();
				return true;
			}

			bool expect(int expected, const char *reason)
			{
				const auto deadline = ObsController::milliseconds() + 3000;
				while(ObsController::milliseconds() < deadline)
				{
					const auto op = receive(50);
					if(op == -2) continue;

					if(op < 0) return false;

					return op == expected || fail(reason);
				}
				return fail(reason);
			}

			int receive(unsigned timeout)
			{
				const auto incoming = client_.receive(timeout);
				if(incoming.type == WSClientEventType::Idle || incoming.type == WSClientEventType::Pong) return -2;

				if(incoming.type != WSClientEventType::Text)
				{
					fail(incoming.error == WSClientError::MessageTooLarge ? "OBS message exceeds 64 KiB" :
					    "OBS disconnected");
					return -1;
				}

				const std::string_view bytes(reinterpret_cast<const char *>(incoming.payload.data()),
				    incoming.payload.size());
				++state_.traffic.received_messages;
				state_.traffic.received_bytes += bytes.size();
				const auto parsed = json_.parse(bytes);
				if(parsed != json::Error::None)
				{
#ifdef ESP_PLATFORM
					ESP_LOGW("NaFlexDeckOBS", "JSON error=%u bytes=%u workspace_valid=%u alignment=%u",
					    static_cast<unsigned>(parsed), static_cast<unsigned>(bytes.size()),
					    static_cast<unsigned>(json::validWorkspace(json_memory_.data(), json_memory_.size())),
					    static_cast<unsigned>(reinterpret_cast<uintptr_t>(json_memory_.data()) %
					    alignof(std::max_align_t)));
#endif
					fail("Invalid or oversized OBS JSON"); return -1;
				}

				uint64_t opcode{};
				if(!json_.unsignedInteger(member(json_.root(), "op"), opcode))
				{
					fail("Invalid OBS opcode"); return -1;
				}

				return static_cast<int>(opcode);
			}

			bool request(const std::string &type, const std::string &args = {})
			{
				const auto id = std::to_string(++request_id_);
				std::array<char, 2048> out{};
				json::Writer w(out.data(), out.size());
				w.append("{\"op\":6,\"d\":{\"requestType\":");
				w.string(type);
				w.append(",\"requestId\":");
				w.string(id);
				if(!args.empty()) { w.append(",\"requestData\":"); w.append(args); }

				w.append("}}");
				const auto sent_at = ObsController::milliseconds();
				if(!send(w)) return false;

				++state_.request_count;
				const auto deadline = ObsController::milliseconds() + 3000;
				while(ObsController::milliseconds() < deadline)
				{
					const auto op = receive(50);
					if(op == -2) continue;

					if(op < 0) return false;

					if(op == 5)
					{
						if(!event())
							return false;

						continue;
					}

					if(op != 7 || !json_.equals(member(data(), "requestId"), id) ||
					    !json_.equals(member(data(), "requestType"), type)) return fail("Unexpected OBS response");

					const auto status = member(data(), "requestStatus");
					state_.traffic.request_rtt_ms = static_cast<unsigned>(ObsController::milliseconds() - sent_at);
					if(flag(member(status, "result"))) return true;

					state_.error = type + " (" + std::to_string(static_cast<int>(number(member(status, "code")))) +
					    ") " + text(member(status, "comment"));
					return false;
				}
				return fail("OBS " + type + " timed out; outcome unknown");
			}

			bool read_input(const std::string &name, bool gain)
			{
				auto found = std::find_if(state_.inputs.begin(), state_.inputs.end(),
				        [&](const auto &input) {
					return input.name == name;
				});
				if(found == state_.inputs.end()) return true;

				if(gain)
				{
					if(!request("GetInputVolume", field("inputName", name))) return false;

					found->gain_db = number(member(response(), "inputVolumeDb"), -100);
					found->gain_mul = number(member(response(), "inputVolumeMul"), std::pow(10, found->gain_db / 20));
				}
				else
				{
					if(!request("GetInputMute", field("inputName", name))) return false;

					found->muted = flag(member(response(), "inputMuted"));
				}

				return true;
			}

			bool event()
			{
				++state_.event_count;
				const auto type = text(member(data(), "eventType"));
				const auto value = member(data(), "eventData");
				if((type == "InputCreated" || type == "InputRemoved" || type == "InputNameChanged" ||
				    type == "InputSettingsChanged" || type == "InputActiveStateChanged" ||
				    type == "InputShowStateChanged" || type == "InputMuteStateChanged" ||
				    type == "InputVolumeChanged") &&
				    text(member(value, "inputUuid")).empty())
					return fail("OBS input event contract: UUID is required");

				if(type == "RecordStateChanged")
				{
					const auto status = text(member(value, "outputState"));
					if(status == "OBS_WEBSOCKET_OUTPUT_STARTED" || status == "OBS_WEBSOCKET_OUTPUT_RESUMED")
						state_.recording = RecordState::Recording;
					else if(status == "OBS_WEBSOCKET_OUTPUT_PAUSED") state_.recording = RecordState::Paused;
					else if(status == "OBS_WEBSOCKET_OUTPUT_STARTING") state_.recording = RecordState::Starting;
					else if(status == "OBS_WEBSOCKET_OUTPUT_STOPPING") state_.recording = RecordState::Stopping;
					else if(status == "OBS_WEBSOCKET_OUTPUT_STOPPED")
					{
						state_.recording = RecordState::Stopped;
						const auto path = text(member(value, "outputPath"), 1024);
						if(!path.empty()) state_.path = path;
					}

					return true;
				}

				if(type == "CurrentProgramSceneChanged") state_.program = text(member(value, "sceneName"));

				if(type == "SceneTransitionStarted") state_.transitioning = true;

				if(type == "SceneTransitionEnded") state_.transitioning = false;

				if(type == "StreamStateChanged") state_.streaming = flag(member(value, "outputActive"));

				if(type == "CurrentPreviewSceneChanged") state_.preview = text(member(value, "sceneName"));

				if(type == "StudioModeStateChanged")
				{
					state_.studio = flag(member(value, "studioModeEnabled"));
					refresh_needed_ = true;
				}

				if(type == "SceneListChanged" || type == "InputCreated" || type == "InputRemoved" ||
				    type == "SceneNameChanged" || type == "InputNameChanged" ||
				    type == "CurrentSceneCollectionChanged" ||
				    type == "InputSettingsChanged")
					refresh_needed_ = true;

				if(type == "InputSettingsChanged" || type == "InputRemoved")
					for(auto &input : state_.inputs)
						if(matches_input(value, input)) input.audio_observed = false;

				if(type == "InputActiveStateChanged" || type == "InputShowStateChanged")
				{
					for(auto &input : state_.inputs)
						if(matches_input(value, input))
						{
							if(type == "InputActiveStateChanged")
								input.active_known = json_.boolean(member(value, "videoActive"), input.active);
							else (void)json_.boolean(member(value, "videoShowing"), input.showing);
						}
				}

				if(type == "InputMuteStateChanged" || type == "InputVolumeChanged")
				{
					for(auto &input : state_.inputs)
						if(matches_input(value, input))
						{
							if(type == "InputMuteStateChanged") input.muted = flag(member(value, "inputMuted"));
							else
							{
								input.gain_db = number(member(value, "inputVolumeDb"), -100);
								input.gain_mul = number(member(value, "inputVolumeMul"),
								        std::pow(10, input.gain_db / 20));
							}
						}
				}

				if(type == "InputVolumeMeters")
				{
					const auto inputs = member(value, "inputs");
					if(inputs.type() != json::Type::Array)
						return fail("OBS input meter contract: inputs must be an array");

					for(size_t index = 0; index < json_.size(inputs); ++index)
						if(text(member(json_.element(inputs, index), "inputUuid")).empty())
							return fail("OBS input meter contract: UUID is required");

					const bool consumed = displayed_meter_.load(std::memory_order_relaxed) == state_.meter_events;
					++state_.meter_events;
					for(auto &input : state_.inputs)
					{
						if(consumed)
						{
							input.meter_db = {{-100, -100}};
							input.input_peak_db = {{-100, -100}};
						}

						input.meter_at = 0;
						for(size_t index = 0; index < json_.size(inputs); ++index)
						{
							const auto item = json_.element(inputs, index);
							if(!matches_input(item, input)) continue;

							input.meter_at = ObsController::milliseconds();
							const auto channels = member(item, "inputLevelsMul");
							input.audio_observed = input.audio_observed || has_audio_channels(channels);
							input.channels = static_cast<unsigned>(std::min(size_t{2}, json_.size(channels)));
							for(size_t channel = 0; channel < input.channels; ++channel)
							{
								const auto levels = json_.element(channels, channel);
								input.magnitude_db[channel] = db(number(json_.element(levels, 0)));
								input.meter_db[channel] = std::max(input.meter_db[channel],
								        db(number(json_.element(levels, 1))));
								input.input_peak_db[channel] = std::max(input.input_peak_db[channel],
								        db(number(json_.element(levels, 2))));
							}
						}
					}
				}

				return true;
			}

		public:
			bool refresh_needed_{};
		private:
			const ObsSettings &settings_;
			ObsState &state_;
			std::atomic<unsigned> &displayed_meter_;
			ObsPage page_{ObsPage::Console};
			std::array<uint8_t, max_message> rx_{};
			std::array<char, 2048> handshake_{};
			std::array<uint8_t, 2048> tx_{};
			alignas(std::max_align_t) std::array<uint8_t, 32768> json_memory_{};
			json::Document json_;
			WSClient client_;
			uint64_t request_id_{};
		};
	}

	struct ObsController::Worker
	{
#ifndef ESP_PLATFORM
		std::thread thread;
#endif
	};

	uint64_t ObsController::milliseconds()
	{
#ifdef ESP_PLATFORM
		return static_cast<uint64_t>(esp_timer_get_time() / 1000);
#else
		return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
				   std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
	}

	ObsController::ObsController(ObsSettings settings)
	  : settings_(std::move(settings)), worker_(new Worker)
	{
	}

	ObsController::~ObsController()
	{
		stop();
	}

	const ObsSettings &ObsController::settings() const
	{
		return settings_;
	}

	ObsState ObsController::snapshot() const
	{
		std::lock_guard<std::mutex> lock(mutex_); return state_;
	}

	void ObsController::enable(bool enabled)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(enabled_.exchange(enabled) == enabled) return;

		commands_.clear();
		state_ = {};
		state_.error = enabled ? "Connecting" : "Disabled";
		reconnect_ = true;
	}

	ObsState ObsController::display_snapshot()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		displayed_meter_.store(state_.meter_events, std::memory_order_relaxed);
		return state_;
	}

	void ObsController::page(ObsPage page)
	{
		std::lock_guard<std::mutex> lock(mutex_); page_ = page;
	}

	bool ObsController::submit(ObsAction action, std::string target, double value, bool silence)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(!enabled_ || !state_.ready || (state_.busy && action != ObsAction::Gain)) return false;

		if(action == ObsAction::Gain)
		{
			if(!std::isfinite(value) || value < -100 || value > 26) return false;

			for(auto &pending : commands_)
				if(pending.action == action && pending.target == target)
				{
					pending.value = value;
					pending.silence = silence;
					return true;
				}
		}

		if(commands_.size() >= 4) return false;

		if(action == ObsAction::Start && state_.recording != RecordState::Stopped) return false;

		if(action == ObsAction::Stop && state_.recording != RecordState::Recording &&
		    state_.recording != RecordState::Paused) return false;

		if(action == ObsAction::Pause && (!state_.can_pause || state_.recording != RecordState::Recording))
			return false;

		if(action == ObsAction::Resume && (!state_.can_pause || state_.recording != RecordState::Paused)) return false;

		if(action == ObsAction::Transition && !state_.studio) return false;

		if(state_.transitioning && (action == ObsAction::Transition || action == ObsAction::Scene)) return false;

		commands_.push_back({action, std::move(target), value, state_.epoch, silence});
		state_.busy = true;
		state_.pending = "Pending";
		state_.error.clear();
		return true;
	}

	bool ObsController::start()
	{
		if(settings_.address.empty() || running_.exchange(true)) return false;

		stopping_ = false;
#ifdef ESP_PLATFORM
		const auto result = xTaskCreate([](void *self) {
			static_cast<ObsController *>(self)->run();
			vTaskDelete(nullptr);
		}, "naflexdeck_obs", 16384, this, 4, nullptr);
		if(result != pdPASS) { running_ = false; return false; }

#else
		worker_->thread = std::thread([this] {
			run();
		});
#endif
		return true;
	}

	void ObsController::stop()
	{
		stopping_ = true;
#ifdef ESP_PLATFORM
		while(running_)
			sleep_ms(10);
#else
		if(worker_->thread.joinable()) worker_->thread.join();

#endif
	}

	void ObsController::run()
	{
#ifdef ESP_PLATFORM
		tcp::IdfTransport transport;
#else
		tcp::WindowsTransport transport;
#endif
		ObsState current;
		current.error = "Connecting";
		auto publish = [&] {
				std::lock_guard<std::mutex> lock(mutex_);
#ifdef ESP_PLATFORM
				if(current.ready && !state_.ready)
					ESP_LOGI("NaFlexDeckOBS", "Snapshot ready: scenes=%u inputs=%u internal_free=%u",
					    static_cast<unsigned>(current.scenes.size()), static_cast<unsigned>(current.inputs.size()),
					    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));

				if(!current.ready && current.error != state_.error)
					ESP_LOGW("NaFlexDeckOBS", "%s", current.error.c_str());

#endif
				++current.revision;
				// Preserve a just-enqueued command until the socket owner takes it.
				if(!enabled_ || reconnect_) return;

				const bool queued = !commands_.empty();
				state_ = current;
				if(queued) { state_.busy = true; state_.pending = "Pending"; }
			};
		if(transport.start().status != tcp::Status::Ok)
		{
			current.error = "OBS transport unavailable";
			publish();
			running_ = false;
			return;
		}

#ifdef ESP_PLATFORM
		// The bounded JSON reader requires max_align_t even in dynamically
		// allocated sessions. Request that alignment explicitly from IDF.
		auto *storage = heap_caps_aligned_alloc(alignof(Session), sizeof(Session), MALLOC_CAP_8BIT);
		auto destroy = [](Session *value) {
				if(value) { value->~Session(); heap_caps_free(value); }
			};
		std::unique_ptr<Session, decltype(destroy)> session(
			storage ? new(storage) Session(transport, settings_, current, displayed_meter_) : nullptr, destroy);
#else
		auto session = std::make_unique<Session>(transport, settings_, current, displayed_meter_);
#endif
		if(!session)
		{
			current.error = "OBS workspace unavailable";
			publish();
			(void)transport.stop();
			running_ = false;
			return;
		}

		uint64_t retry_at{}, last_record{};
		unsigned backoff = 500;
		while(!stopping_)
		{
			if(reconnect_.exchange(false))
			{
				session->close();
				current.connected = current.ready = current.busy = false;
				retry_at = 0;
				backoff = 500;
			}

			if(!enabled_)
			{
				sleep_ms(50);
				continue;
			}

			ObsPage page;
			{ std::lock_guard<std::mutex> lock(mutex_); page = page_; }
			if(!session->alive())
			{
				if(milliseconds() < retry_at) { sleep_ms(50); continue; }

				const auto path = current.path;
				const auto epoch = current.epoch + 1;
				const auto reconnects = current.reconnects + 1;
				const auto traffic = current.traffic;
				current = {};
				current.traffic = traffic;
				current.path = path;
				current.epoch = epoch;
				current.reconnects = reconnects;
				current.error = "Connecting";
				publish();
				if(!session->open(page))
				{
					current.connected = current.ready = false;
					current.recording = RecordState::Unknown;
					publish();
					retry_at = milliseconds() + backoff;
					backoff = std::min(backoff * 2, 8000u);
					continue;
				}

				current.error.clear();
				backoff = 500;
				last_record = milliseconds();
				publish();
			}

			ObsCommand command;
			bool have_command{};
			{
				std::lock_guard<std::mutex> lock(mutex_);
				if(!commands_.empty())
				{
					command = std::move(commands_.front());
					commands_.erase(commands_.begin());
					have_command = command.epoch == current.epoch;
				}
			}
			if(have_command)
			{
				current.busy = true;
				current.pending = command.action == ObsAction::Stop ? "Stopping" : "Pending";
				current.error.clear();
				publish();
				(void)session->execute(command);
				current.busy = false;
				current.pending.clear();
			}

			(void)session->set_page(page);
			if(!have_command) (void)session->poll(25);

			if(session->alive() && session->refresh_needed_)
			{
				session->refresh_needed_ = false;
				(void)session->snapshot();
			}

			if(session->alive() && milliseconds() - last_record >= 1000)
			{
				last_record = milliseconds();
				(void)session->record();
			}

			if(!session->alive())
			{
				current.connected = current.ready = current.busy = false;
				current.recording = RecordState::Unknown;
				current.pending.clear();
				std::lock_guard<std::mutex> lock(mutex_);
				commands_.clear(); // Connection epochs never replay start/stop.
			}

			publish();
		}
		session->close();
		session.reset();
		(void)transport.stop();
		running_ = false;
	}

}
