// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "chat_snapshot.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iterator>
#include <utility>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#endif

namespace naflexdeck
{
	namespace
	{
		constexpr std::array<const char *, chat_source_count> source_names{{"codex", "antigravity", "claude"}};

		uint32_t id_hash(std::string_view id)
		{
			return static_cast<uint32_t>(std::hash<std::string_view>{}(id));
		}

	}

	bool parse_chat_source(std::string_view name, ChatSource &source)
	{
		const auto found = std::find(source_names.begin(), source_names.end(), name);
		if(found == source_names.end()) return false;

		source = static_cast<ChatSource>(std::distance(source_names.begin(), found));
		return true;
	}

	const char *chat_source_name(ChatSource source)
	{
		return source_names[static_cast<size_t>(source)];
	}

	const char *chat_icon(ChatSource source)
	{
		constexpr const char *icons[] = {"chat.codex", "chat.antigravity", "chat.claude"};
		return icons[static_cast<size_t>(source)];
	}

	ChatSnapshot::~ChatSnapshot()
	{
		clear();
	}

	ChatSnapshot::ChatSnapshot(ChatSnapshot &&other) noexcept
	{
		*this = std::move(other);
	}

	ChatSnapshot &ChatSnapshot::operator=(ChatSnapshot &&other) noexcept
	{
		if(this == &other) return *this;

		clear();
		rows_ = std::exchange(other.rows_, nullptr);
		size_ = std::exchange(other.size_, 0);
		capacity_ = std::exchange(other.capacity_, 0);
		working_ = std::exchange(other.working_, 0);
		unread_ = std::exchange(other.unread_, 0);
		working_by_source_ = other.working_by_source_;
		unread_by_source_ = other.unread_by_source_;
		present_ = other.present_;
		active_icons_ = other.active_icons_;
		other.working_by_source_.fill(0);
		other.unread_by_source_.fill(0);
		other.present_.fill(false);
		return *this;
	}

	void ChatSnapshot::clear()
	{
		std::free(rows_);
		rows_ = nullptr;
		size_ = capacity_ = working_ = unread_ = 0;
		working_by_source_.fill(0);
		unread_by_source_.fill(0);
		present_.fill(false);
	}

	bool ChatSnapshot::append(ChatNotification row)
	{
		if(size_ == capacity_)
		{
			const auto next = capacity_ ? capacity_ + capacity_ / 2 : chat_chunk_rows;
#ifdef ESP_PLATFORM
			auto *memory = heap_caps_realloc(rows_, next * sizeof(row), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
			auto *memory = std::realloc(rows_, next * sizeof(row));
#endif
			if(!memory) return false;

			rows_ = static_cast<ChatNotification *>(memory);
			capacity_ = next;
		}

		row.id_hash = id_hash(row.id);
		std::memcpy(rows_ + size_++, &row, sizeof(row));
		return true;
	}

	size_t ChatSnapshot::find(std::string_view id) const
	{
		const auto hash = id_hash(id);
		for(size_t index = 0; index < size_; ++index)
			if(hash == rows_[index].id_hash && id == rows_[index].id) return index;

		return size_;
	}

	void ChatSnapshot::seal()
	{
		for(size_t index = 0; index < size_; ++index)
		{
			const auto &row = rows_[index];
			const auto source_index = static_cast<size_t>(row.source);
			present_[source_index] = true;
			if(row.state == ChatState::Working)
			{
				if(working_ < active_icons_.size()) active_icons_[working_] = row.source;

				++working_;
				++working_by_source_[source_index];
			}
			else if(row.state != ChatState::Read)
			{
				++unread_;
				++unread_by_source_[source_index];
			}
		}
	}

}
