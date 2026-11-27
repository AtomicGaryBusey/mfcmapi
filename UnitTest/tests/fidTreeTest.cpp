#include <UnitTest/stdafx.h>
#include <UnitTest/UnitTest.h>
#include <MrMapi/MMcli.h>
#include <MrMapi/MMFidTree.h>

// The -FID folder listing built from one deep hierarchy table must come out exactly as the per-folder walk
// prints it: same paths, same breadth-first order. These tests pin the pure tree-building rules and the
// -LegacyWalk command-line rule.
namespace fidtreetest
{
	TEST_CLASS(fidtreetest){public : TEST_CLASS_INITIALIZE(initialize){unittest::init();
}

TEST_METHOD_INITIALIZE(clearOptions) { ClearOptions(); }
TEST_METHOD_CLEANUP(restoreOptions) { ClearOptions(); }

TEST_METHOD(Builds_paths_and_breadth_first_order_from_pre_order_rows)
{
	// Pre-order, as a CONVENIENT_DEPTH table returns it:
	//   A            (1)
	//     A1         (2)
	//       A1x      (3)
	//     A2         (2)
	//   B            (1)
	//     B1         (2)
	const std::vector<fidtree::Row> rows = {
		{1, L"A", L"1-A"}, {2, L"A1", L"1-A1"}, {3, L"A1x", L"1-A1x"}, {2, L"A2", L"1-A2"}, {1, L"B", L"1-B"}, {2, L"B1", L"1-B1"}};
	std::vector<fidtree::Entry> out;
	Assert::IsTrue(fidtree::Build(rows, L"\\", out));
	Assert::AreEqual(size_t{6}, out.size());

	// The walk visits level by level, each level in its parents' order.
	const std::vector<std::pair<std::wstring, std::wstring>> expected = {
		{L"1-A", L"\\A\\"},
		{L"1-B", L"\\B\\"},
		{L"1-A1", L"\\A\\A1\\"},
		{L"1-A2", L"\\A\\A2\\"},
		{L"1-B1", L"\\B\\B1\\"},
		{L"1-A1x", L"\\A\\A1\\A1x\\"}};
	for (size_t i = 0; i < expected.size(); i++)
	{
		Assert::AreEqual(expected[i].first, out[i].fid);
		Assert::AreEqual(expected[i].second, out[i].path);
	}
}

TEST_METHOD(Row_without_fid_still_names_its_children)
{
	const std::vector<fidtree::Row> rows = {{1, L"NoId", L""}, {2, L"Child", L"1-C"}};
	std::vector<fidtree::Entry> out;
	Assert::IsTrue(fidtree::Build(rows, L"\\", out));
	Assert::AreEqual(size_t{2}, out.size());
	Assert::IsTrue(out[0].fid.empty());
	Assert::AreEqual(std::wstring(L"\\NoId\\Child\\"), out[1].path);
}

TEST_METHOD(Empty_table_is_a_valid_empty_tree)
{
	std::vector<fidtree::Entry> out = {{L"stale", L"stale", 1}};
	Assert::IsTrue(fidtree::Build({}, L"\\", out));
	Assert::IsTrue(out.empty());
}

TEST_METHOD(Refuses_depths_that_cannot_describe_a_tree)
{
	std::vector<fidtree::Entry> out;
	// A depth of zero.
	Assert::IsFalse(fidtree::Build({{0, L"A", L"1"}}, L"\\", out));
	Assert::IsTrue(out.empty());
	// First row deeper than a direct child.
	Assert::IsFalse(fidtree::Build({{2, L"A", L"1"}}, L"\\", out));
	// A row two levels below the row before it: its parent is missing.
	Assert::IsFalse(fidtree::Build({{1, L"A", L"1"}, {3, L"A1x", L"2"}}, L"\\", out));
	Assert::IsTrue(out.empty());
}

TEST_METHOD(Same_name_under_different_parents_keeps_separate_paths)
{
	const std::vector<fidtree::Row> rows = {{1, L"A", L"1"}, {2, L"Archive", L"2"}, {1, L"B", L"3"}, {2, L"Archive", L"4"}};
	std::vector<fidtree::Entry> out;
	Assert::IsTrue(fidtree::Build(rows, L"\\", out));
	Assert::AreEqual(std::wstring(L"\\A\\Archive\\"), out[2].path);
	Assert::AreEqual(std::wstring(L"2"), out[2].fid);
	Assert::AreEqual(std::wstring(L"\\B\\Archive\\"), out[3].path);
	Assert::AreEqual(std::wstring(L"4"), out[3].fid);
}

TEST_METHOD(LegacyWalk_is_only_valid_with_FID)
{
	Assert::AreEqual(static_cast<int>(cli::cmdmodeFidMid), Parse({L"-FID", L"-LegacyWalk"}).mode);
	Assert::IsTrue(cli::switchLegacyWalk.isSet());
	ClearOptions();
	Assert::AreEqual(static_cast<int>(cli::cmdmodeFidMid), Parse({L"-FID"}).mode);
	Assert::IsFalse(cli::switchLegacyWalk.isSet());
	ClearOptions();
	Assert::AreEqual(static_cast<int>(cli::cmdmodeHelp), Parse({L"-Contents", L"-LegacyWalk"}).mode);
	ClearOptions();
	// -L has always meant -List; the new switch must not capture it.
	Assert::AreEqual(static_cast<int>(cli::cmdmodeContents), Parse({L"-Contents", L"-L"}).mode);
	Assert::IsTrue(cli::switchList.isSet());
	Assert::IsFalse(cli::switchLegacyWalk.isSet());
}

private:
void ClearOptions()
{
	for (auto option : cli::g_options)
		option->clear();
	cli::switchUnswitched.clear();
}

cli::OPTIONS Parse(const std::vector<std::wstring>& arguments)
{
	auto args = std::deque<std::wstring>{arguments.begin(), arguments.end()};
	cli::OPTIONS options{};
	cli::ParseArgs(options, args, cli::g_options);
	cli::PostParseCheck(options);
	return options;
}
}
;
} // namespace fidtreetest
