#pragma once
// Commands for a person or an assistant to paste into PowerShell: the guide of a new project (engine/runtime/project_templates.h)
// and the answers of the MCP tool `guide` (engine/remote/guide.h).
#include <string>
#include <string_view>

namespace engine {

// How PowerShell starts a program, its path in UTF-8: & 'D:/a folder/it''s here/program.exe'. It ends a text in single quotes at a
// curly one too (U+2018 to U+201B, in UTF-8 E2 80 98 to 9B), so those are written twice like the straight one.
inline std::string powershell_command(std::string_view path)
{
	std::string command = "& '";
	for (std::size_t at = 0; at < path.size();) {
		const bool curly = path.compare(at, 2, "\xe2\x80") == 0 && at + 2 < path.size() && path[at + 2] >= '\x98' && path[at + 2] <= '\x9b';
		const std::string_view piece = path.substr(at, curly ? 3 : 1);
		command += piece;
		if (curly || piece == "'") command += piece;
		at += piece.size();
	}
	return command + "'";
}

} // namespace engine
