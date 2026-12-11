// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "chat_snapshot.hpp"
#include <cstdlib>
#include <cstring>
#include <functional>
#include <utility>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#endif

namespace naflexdeck
{
	namespace
	{
		uint32_t id_hash(std::string_view id)
		{
			return static_cast<uint32_t>(std::hash<std::string_view>{}(id));
		}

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
		active_icons_ = other.active_icons_;
		return *this;
	}

	void ChatSnapshot::clear()
	{
		std::free(rows_);
		rows_ = nullptr;
		size_ = capacity_ = working_ = unread_ = 0;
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
		size_t visible = 0;
		for(size_t index = 0; index < size_; ++index)
		{
			const auto &row = rows_[index];
			if(row.state == ChatState::Working)
			{
				if(working_ < active_icons_.size()) active_icons_[working_] = row.source;

				++working_;
			}
			else
			{
				unread_ += row.state != ChatState::Read;
				if(visible != index) rows_[visible] = row;

				++visible;
			}
		}

		size_ = visible;
	}

}
