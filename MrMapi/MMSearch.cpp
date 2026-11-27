#include <StdAfx.h>
#include <MrMapi/MMSearch.h>
#include <MrMapi/MMContents.h>
#include <MrMapi/mmcli.h>
#include <core/mapi/searchRestriction.h>
#include <core/utility/output.h>

// Native server-side search (Phase 2b).
//
// Parses the -Search* switches into a mapi::SearchCriteria, asks core to build a heap-allocated
// SRestriction, and hands it to the existing DumpContentsTable pipeline (which calls
// IMAPITable::Restrict over the folder contents table). Unlike the MCP's prior client-side filtering,
// this evaluates the predicates server-side over the WHOLE folder, so a non-match is genuine proof of
// absence for the server-expressible predicates -- UNLESS the caller also passes -Recent, which caps the
// OUTPUT to the N most-recent matches (a window; absence is then no longer provable).

namespace
{
	// Parse an ISO-8601 UTC instant ("yyyy-MM-ddTHH:mm:ssZ" or date-only "yyyy-MM-dd") into a FILETIME.
	// Field widths bound each component; only the leading date[/time] prefix is honored (trailing 'Z'/
	// garbage is ignored — the MCP normalizes to canonical UTC before calling). PR_MESSAGE_DELIVERY_TIME
	// is PT_SYSTIME (100-ns ticks since 1601 UTC), which is what SystemTimeToFileTime produces.
	bool ParseIso8601ToFileTime(const std::wstring& str, FILETIME& ft)
	{
		auto y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0;
		auto n = swscanf_s(str.c_str(), L"%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &se);
		if (n < 3) n = swscanf_s(str.c_str(), L"%4d-%2d-%2d %2d:%2d:%2d", &y, &mo, &d, &h, &mi, &se);
		if (n < 3) return false;

		auto st = SYSTEMTIME{};
		st.wYear = static_cast<WORD>(y);
		st.wMonth = static_cast<WORD>(mo);
		st.wDay = static_cast<WORD>(d);
		st.wHour = static_cast<WORD>(h);
		st.wMinute = static_cast<WORD>(mi);
		st.wSecond = static_cast<WORD>(se);
		return SystemTimeToFileTime(&st, &ft) != 0;
	}
} // namespace

void DoSearch(LPMDB lpMDB, LPMAPIFOLDER lpFolder)
{
	// Read predicate switches into search criteria. Value switches expose [0]/empty(); flags isSet().
	mapi::SearchCriteria criteria;
	if (!cli::switchSearchSubject.empty()) criteria.subject = cli::switchSearchSubject[0];
	if (!cli::switchSearchBody.empty()) criteria.body = cli::switchSearchBody[0];
	if (!cli::switchSearchFrom.empty()) criteria.from = cli::switchSearchFrom[0];
	if (!cli::switchSearchTo.empty()) criteria.to = cli::switchSearchTo[0];
	criteria.matchAny = cli::switchSearchOr.isSet();
	if (cli::switchSearchHasAttachments.isSet())
		criteria.attachments = mapi::AttachFilter::Has;
	else if (cli::switchSearchNoAttachments.isSet())
		criteria.attachments = mapi::AttachFilter::None;

	if (!cli::switchSearchDateFrom.empty())
	{
		const auto szDateFrom = cli::switchSearchDateFrom[0];
		if (!ParseIso8601ToFileTime(szDateFrom, criteria.dateFrom))
		{
			wprintf_s(L"Could not parse -SearchDateFrom value as ISO-8601: %ws\n", szDateFrom.c_str());
			return;
		}

		criteria.hasDateFrom = true;
	}

	if (!cli::switchSearchDateTo.empty())
	{
		const auto szDateTo = cli::switchSearchDateTo[0];
		if (!ParseIso8601ToFileTime(szDateTo, criteria.dateTo))
		{
			wprintf_s(L"Could not parse -SearchDateTo value as ISO-8601: %ws\n", szDateTo.c_str());
			return;
		}

		criteria.hasDateTo = true;
	}

	const auto lpRes = mapi::BuildSearchRestriction(criteria);

	// -Recent (if set) caps the OUTPUT to the N most-recent matches AFTER the whole-folder restriction +
	// descending delivery-time sort. Omit it for an unbounded, proof-of-absence search. Warn when set so a
	// windowed result is never mistaken for whole-folder coverage.
	if (cli::switchRecent.isSet())
		output::DebugPrint(
			output::dbgLevel::Console,
			L"Note: -Recent caps -Query output to the %u most-recent matches; this is a window, not whole-folder.\n",
			cli::switchRecent.atULONG(0));

	DumpContentsTable(
		cli::switchProfile[0].c_str(),
		lpMDB,
		lpFolder,
		cli::switchOutput.empty() ? L"." : cli::switchOutput[0].c_str(),
		cli::switchFolder[0].c_str(),
		cli::switchRecent.atULONG(0),
		lpRes);

	if (lpRes) MAPIFreeBuffer(lpRes);
}
