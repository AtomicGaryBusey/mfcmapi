#pragma once
// Pure helpers for building the -FID folder listing from one deep (CONVENIENT_DEPTH) hierarchy table.
// Header-only and free of MAPI calls so the ordering and path rules can be unit tested.
#include <algorithm>
#include <string>
#include <vector>

namespace fidtree
{
	// One row of a CONVENIENT_DEPTH hierarchy table, in the order the table returned it (pre-order).
	struct Row
	{
		unsigned long depth{}; // PR_DEPTH: 1 for a direct child of the table's folder
		std::wstring name; // Already sanitised the way the folder walk sanitises it
		std::wstring fid; // Empty when the row carried no folder ID
	};

	struct Entry
	{
		std::wstring fid;
		std::wstring path; // Root offset + names + trailing backslash, e.g. \Inbox\Child\ (STRING_OK)
		unsigned long depth{};
	};

	// Turns pre-order rows into (fid, path) entries in the SAME order the per-folder walk prints them:
	// breadth-first, each level in its parents' order. A stable sort by depth gives exactly that, because
	// pre-order already lists the nodes of any one level in their parents' order.
	//
	// Returns false, leaving out empty, when the depths cannot describe a tree (a depth of 0, or a row
	// more than one level below the row before it). The caller must then fall back to the walk: a tree
	// that cannot be rebuilt must never be printed as if it were complete.
	inline bool Build(const std::vector<Row>& rows, const std::wstring& rootOffset, std::vector<Entry>& out)
	{
		out.clear();
		std::vector<Entry> entries;
		entries.reserve(rows.size());
		std::vector<std::wstring> stack; // names of the current row's ancestors, then the row itself
		for (const auto& row : rows)
		{
			if (row.depth == 0 || row.depth > stack.size() + 1) return false;
			stack.resize(row.depth - 1);
			stack.push_back(row.name);

			auto path = rootOffset;
			for (const auto& name : stack)
			{
				path += name;
				path += L"\\"; // STRING_OK
			}

			entries.push_back(Entry{row.fid, path, row.depth});
		}

		std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) noexcept {
			return a.depth < b.depth;
		});
		out = std::move(entries);
		return true;
	}
} // namespace fidtree
