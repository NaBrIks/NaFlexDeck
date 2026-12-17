# Source code style

## Automatic formatting

Use Uncrustify 0.83.0_f with the root `uncrustify.cfg`.
It uses tabs with width 4, preserves existing single-line `if` statements,
does not join multiline `if` statements and adds a blank line between checks.
Leave one blank line between method and function definitions
(`nl_after_func_body = 2`: two newline characters).
Definitions inside classes and single-line bodies also use
`nl_after_func_body_class = 2` and `nl_after_func_body_one_liner = 2`.
Checked on a copy of `MemoryExchange`: methods are separated by blank lines.
Uncrustify 0.83.0_f limitation: when expanding the nested single-line `Reset`
destructor in `memory.cpp`, the blank line after it may appear only on a second pass.
The single-line, multiline and mixed `digit()` samples and both examples below
were checked; a second pass leaves the output unchanged.

From the repository root in PowerShell using Uncrustify 0.83.0_f on PATH:

```powershell
$cpp = git ls-files '*.cpp' '*.hpp' '*.c' '*.h' | Where-Object { $_ -notlike 'src/ui/fonts/*' -and $_ -ne 'src/ui/palette.generated.hpp' }
uncrustify -c uncrustify.cfg --check $cpp
```

To apply formatting only when explicitly requested by the owner:

```powershell
uncrustify -c uncrustify.cfg --replace --no-backup $cpp
```

Neither command creates a commit or backup files; `uncrustify.cfg` is checked in at the repository root.
Only Git-tracked C/C++ files should be processed, excluding generated `src/ui/fonts` and generated headers.
Install the official Uncrustify 0.83.0_f executable and add its directory to PATH.
Open a new terminal after changing PATH; restart the editor for its integrated terminal.
Do not run `--replace` unless the owner requests source formatting.

This profile and these owner-edited examples are shared with NaWServer,
NaBTools and NaCBORUIforLVGL. Do not use a competing clang-format profile.
Generated `src/ui/fonts` and `src/ui/palette.generated.hpp` are excluded from formatting. Logs and trial outputs belong outside the repository
in `../local/builds/NaFlexDeck`.

Read this file before writing or formatting source code. Examples and notes
define the formatting style for the indicated language and scope. The initial
examples are an editable starting point for the owner; follow owner edits here.
Formatting alone must not change logic or identifiers.
Do not reformat the whole repository unless explicitly requested.

## Example 1: declarations, classes and headers

Scope: C++ declarations in project headers.

```cpp
#pragma once

#include <cstddef>
#include <cstdint>

namespace NaWServer
{

	// The buffer is borrowed and must outlive this object.
	class MessageBuffer
	{
	public:
		MessageBuffer(std::uint8_t *storage, std::size_t capacity);

		bool append(const std::uint8_t *data, std::size_t size);
		std::size_t size() const;

	private:
		std::uint8_t *storage_;
		std::size_t capacity_;
		std::size_t size_ = 0;
	};

} // namespace NaWServer
```

Notes (edit these together with the example):

- Use tabs for indentation, displayed as 4 spaces. Spaces may be used for alignment within a line.
- Put opening braces on a new line. Align public/private with the class braces.
- Put pointer and reference symbols next to the name: `const Request &request`, `std::uint8_t *data`.
- Do not add extra spaces to align declarations in columns.

## Example 2: functions, conditions and line breaks

Scope: C++ function definitions and control flow.

```cpp
MessageBuffer::MessageBuffer(std::uint8_t *storage, std::size_t capacity)
  : storage_(storage), capacity_(capacity)
{
}

bool MessageBuffer::append(const std::uint8_t *data, std::size_t size)
{
	if(data == nullptr)
		return false;

	if(data == nullptr || storage_ == nullptr || size > capacity_ - size_)
	{
		return false;
	}

	for(std::size_t index = 0; index < size; ++index)
	{
		storage_[size_ + index] = data[index];
	}

	size_ += size;
	return true;
}

std::size_t MessageBuffer::size() const
{
	return size_;
}

// For a long call, put each argument on its own line.
const bool published = publish_device_status(
	device_identifier,
	current_connection_count,
	available_memory_bytes,
	last_rejection_reason);
```

Notes:

- Do not add a space after if/for/while or inside parentheses.
- Put spaces around operators.
- Put a space after each semicolon inside parentheses.
- Use braces for if/else/for/while blocks, even with one statement. You may omit braces for a simple condition with a simple action, as shown above.
- Put one statement on each line, except existing single-line `if` statements with
  a simple action: preserve them. Do not join multiline `if` statements.
  Use multiple lines even for short functions.
- Keep lines within 120 characters. Split long calls as shown above.
- Separate logical steps with one blank line. Put comments before the related code.

These examples define formatting only. They do not introduce APIs or naming rules.
Keep existing names and required SDK identifiers.
For other languages, follow their local rules. Do not apply this C++ style automatically.
