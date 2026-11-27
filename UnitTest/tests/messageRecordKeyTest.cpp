#include <UnitTest/stdafx.h>
#include <UnitTest/UnitTest.h>
#include <MrMapi/MMcli.h>
#include <core/mapi/processor/mapiProcessor.h>

// Export of a single message by identity: the exact record-key comparison used to pick the row, and the
// command-line rules for -MessageRecordKey.
namespace messagerecordkeytest
{
	TEST_CLASS(messagerecordkeytest){public : TEST_CLASS_INITIALIZE(initialize){unittest::init();
}

TEST_METHOD_INITIALIZE(clearOptions) { ClearOptions(); }
TEST_METHOD_CLEANUP(restoreOptions) { ClearOptions(); }

TEST_METHOD(Matches_only_identical_bytes)
{
	BYTE same[] = {0x00, 0x00, 0x00, 0x00, 0xAB, 0xCD, 0x01};
	BYTE lastByteDiffers[] = {0x00, 0x00, 0x00, 0x00, 0xAB, 0xCD, 0x02};
	BYTE prefix[] = {0x00, 0x00, 0x00, 0x00, 0xAB, 0xCD};
	const std::vector<BYTE> target = {0x00, 0x00, 0x00, 0x00, 0xAB, 0xCD, 0x01};

	Assert::IsTrue(mapi::processor::RecordKeyMatches(SBinary{sizeof(same), same}, target));
	// A neighbouring message differs somewhere; it must never be selected in the target's place.
	Assert::IsFalse(mapi::processor::RecordKeyMatches(SBinary{sizeof(lastByteDiffers), lastByteDiffers}, target));
	// A shorter value that is a prefix of the target is not the target.
	Assert::IsFalse(mapi::processor::RecordKeyMatches(SBinary{sizeof(prefix), prefix}, target));
}

TEST_METHOD(Empty_or_null_never_matches)
{
	BYTE bytes[] = {0x01, 0x02};
	const std::vector<BYTE> target = {0x01, 0x02};
	Assert::IsFalse(mapi::processor::RecordKeyMatches(SBinary{sizeof(bytes), bytes}, {}));
	Assert::IsFalse(mapi::processor::RecordKeyMatches(SBinary{0, nullptr}, target));
	Assert::IsFalse(mapi::processor::RecordKeyMatches(SBinary{2, nullptr}, target));
	Assert::IsFalse(mapi::processor::RecordKeyMatches(SBinary{0, nullptr}, {}));
}

TEST_METHOD(Accepted_with_contents_hidden_contents_and_query)
{
	Assert::AreEqual(
		static_cast<int>(cli::cmdmodeContents), Parse({L"-Contents", L"-MessageRecordKey", L"00AB12cd"}).mode);
	ClearOptions();
	Assert::AreEqual(
		static_cast<int>(cli::cmdmodeContents), Parse({L"-HiddenContents", L"-MessageRecordKey", L"00AB"}).mode);
	ClearOptions();
	Assert::AreEqual(
		static_cast<int>(cli::cmdmodeSearch),
		Parse({L"-Query", L"-SearchSubject", L"x", L"-MessageRecordKey", L"00AB"}).mode);
	ClearOptions();
	// Output modifiers still combine with it.
	Assert::AreEqual(
		static_cast<int>(cli::cmdmodeContents),
		Parse({L"-Contents", L"-MSG", L"-Skip", L"-MessageRecordKey", L"00AB"}).mode);
	Assert::AreEqual(std::wstring(L"00AB"), cli::switchMessageRecordKey[0]);
}

TEST_METHOD(Rejects_bad_hex)
{
	for (const auto& hex : {L"0", L"00A", L"00XY", L"0x00AB", L"00 AB"})
	{
		ClearOptions();
		Assert::AreEqual(
			static_cast<int>(cli::cmdmodeHelp), Parse({L"-Contents", L"-MessageRecordKey", hex}).mode, hex);
	}
}

TEST_METHOD(Rejects_recent_recurse_and_foreign_modes)
{
	Assert::AreEqual(
		static_cast<int>(cli::cmdmodeHelp),
		Parse({L"-Contents", L"-MessageRecordKey", L"00AB", L"-Recent", L"5"}).mode);
	ClearOptions();
	Assert::AreEqual(
		static_cast<int>(cli::cmdmodeHelp), Parse({L"-Contents", L"-MessageRecordKey", L"00AB", L"-Recurse"}).mode);
	ClearOptions();
	Assert::AreEqual(static_cast<int>(cli::cmdmodeHelp), Parse({L"-Rules", L"-MessageRecordKey", L"00AB"}).mode);
	ClearOptions();
	Assert::AreEqual(static_cast<int>(cli::cmdmodeHelp), Parse({L"-MessageRecordKey", L"00AB"}).mode);
}

TEST_METHOD(Existing_M_prefixes_still_resolve_as_before)
{
	// -Me has always meant -MessageClass; the new switch must not capture it.
	const auto options = Parse({L"-Contents", L"-Me", L"IPM.Note"});
	Assert::AreEqual(static_cast<int>(cli::cmdmodeContents), options.mode);
	Assert::AreEqual(std::wstring(L"IPM.Note"), cli::switchMessageClass[0]);
	Assert::IsFalse(cli::switchMessageRecordKey.isSet());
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
} // namespace messagerecordkeytest
