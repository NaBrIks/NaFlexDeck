// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace naflexdeck
{
	inline constexpr size_t chat_view_slots = 12;
	inline constexpr size_t chat_work_slots = 3;
	inline constexpr size_t chat_source_count = 3;
	inline constexpr size_t chat_chunk_rows = 10;
	inline constexpr size_t chat_text_bytes = 96;
	inline constexpr size_t chat_model_bytes = 48;
	inline constexpr size_t chat_effort_bytes = 16;
	inline constexpr size_t chat_context_bytes = 64;
	inline constexpr size_t chat_detail_bytes = 32;

	enum class ChatSource : uint8_t { Codex, Antigravity, Claude };
	enum class ChatState : uint8_t { Working, Ready, Attention, Read };

	struct ChatNotification
	{
		char id[chat_text_bytes + 1]{};
		char title[chat_text_bytes + 1]{};
		char model[chat_model_bytes + 1]{};
		char effort[chat_effort_bytes + 1]{};
		char context[chat_context_bytes + 1]{};
		char detail[chat_detail_bytes + 1]{};
		uint32_t id_hash{};
		ChatSource source{};
		ChatState state{};
	};

	bool parse_chat_source(std::string_view name, ChatSource &source);
	const char *chat_source_name(ChatSource source);
	const char *chat_icon(ChatSource source);

	class ChatSnapshot
	{
	public:
		ChatSnapshot() = default;
		~ChatSnapshot();
		ChatSnapshot(ChatSnapshot &&other) noexcept;
		ChatSnapshot &operator=(ChatSnapshot &&other) noexcept;
		ChatSnapshot(const ChatSnapshot &) = delete;
		ChatSnapshot &operator=(const ChatSnapshot &) = delete;

		bool append(ChatNotification row);
		void seal();
		void clear();
		size_t size() const
		{
			return size_;
		}

		bool empty() const
		{
			return size_ == 0;
		}

		size_t find(std::string_view id) const;
		const ChatNotification &operator[](size_t index) const
		{
			return rows_[index];
		}

		size_t working() const
		{
			return working_;
		}

		size_t working(ChatSource source) const
		{
			return working_by_source_[static_cast<size_t>(source)];
		}

		size_t unread() const
		{
			return unread_;
		}

		size_t unread(ChatSource source) const
		{
			return unread_by_source_[static_cast<size_t>(source)];
		}

		bool has_source(ChatSource source) const
		{
			return present_[static_cast<size_t>(source)];
		}

		ChatSource active_icon(size_t slot) const
		{
			return active_icons_[slot];
		}

	private:
		ChatNotification *rows_{};
		size_t size_{}, capacity_{}, working_{}, unread_{};
		std::array<size_t, chat_source_count> working_by_source_{};
		std::array<size_t, chat_source_count> unread_by_source_{};
		std::array<bool, chat_source_count> present_{};
		std::array<ChatSource, chat_work_slots> active_icons_{};
	};
}
