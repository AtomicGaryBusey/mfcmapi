#include <StdAfx.h>
#include <MrMapi/MMSearch.h>
#include <MrMapi/MMContents.h>
#include <MrMapi/mmcli.h>
#include <core/mapi/mapiOutput.h>
#include <core/utility/output.h>

// Native server-side search (Phase 2b).
//
// Builds a single SRestriction from the -Search* switches and hands it to the
// existing DumpContentsTable pipeline, which calls IMAPITable::Restrict against
// the folder contents table. Unlike the MCP's prior client-side filtering, this
// evaluates the predicates server-side over the WHOLE folder, so a non-match is
// genuine proof of absence for the server-expressible predicates -- UNLESS the
// caller also passes -Recent, which caps the OUTPUT to the N most-recent matches
// (a window; absence is then no longer provable).
//
// Memory: the whole restriction tree, the SPropValue array, and the needle
// strings live as locals here. DumpContentsTable runs synchronously, so they
// outlive the Restrict()/QueryRows() calls. This mirrors DoContents exactly and
// needs no MAPIAllocateBuffer/More bookkeeping.

namespace
{
	// Parse an ISO-8601 UTC instant ("yyyy-MM-ddTHH:mm:ssZ" or date-only
	// "yyyy-MM-dd") into a FILETIME. The trailing 'Z' is ignored; the MCP
	// normalizes everything to UTC before passing it on the command line.
	// PR_MESSAGE_DELIVERY_TIME is PT_SYSTIME (100-ns ticks since 1601 UTC),
	// which is what SystemTimeToFileTime produces.
	bool ParseIso8601ToFileTime(const std::wstring& str, FILETIME& ft)
	{
		auto y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0;
		// Field widths bound each component (no overflow from absurd input); 'T' (and the space
		// fallback) are literal-matched. Only the leading date[/time] prefix is honored; any trailing
		// 'Z'/garbage is ignored (the MCP normalizes to canonical UTC before calling).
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

	// PT_OBJECT recipient sub-table, for RES_SUBRESTRICTION (commented out in MAPIDefS.h).
	constexpr ULONG PR_MESSAGE_RECIPIENTS_TAG = PROP_TAG(PT_OBJECT, 0x0E12);
} // namespace

void DoSearch(LPMDB lpMDB, LPMAPIFOLDER lpFolder)
{
	// Read predicate switches. Value switches expose [0]/empty(); flag switches isSet().
	const auto szSubject = cli::switchSearchSubject.empty() ? std::wstring{} : cli::switchSearchSubject[0];
	const auto szBody = cli::switchSearchBody.empty() ? std::wstring{} : cli::switchSearchBody[0];
	const auto szFrom = cli::switchSearchFrom.empty() ? std::wstring{} : cli::switchSearchFrom[0];
	const auto szTo = cli::switchSearchTo.empty() ? std::wstring{} : cli::switchSearchTo[0];
	const auto szDateFrom = cli::switchSearchDateFrom.empty() ? std::wstring{} : cli::switchSearchDateFrom[0];
	const auto szDateTo = cli::switchSearchDateTo.empty() ? std::wstring{} : cli::switchSearchDateTo[0];
	const auto bHasAttach = cli::switchSearchHasAttachments.isSet();
	const auto bNoAttach = cli::switchSearchNoAttachments.isSet();
	const auto bUseOr = cli::switchSearchOr.isSet();

	FILETIME ftFrom = {};
	FILETIME ftTo = {};
	const auto bDateFrom = !szDateFrom.empty() && ParseIso8601ToFileTime(szDateFrom, ftFrom);
	const auto bDateTo = !szDateTo.empty() && ParseIso8601ToFileTime(szDateTo, ftTo);
	if (!szDateFrom.empty() && !bDateFrom)
	{
		wprintf(L"Could not parse -SearchDateFrom value as ISO-8601: %ws\n", szDateFrom.c_str());
		return;
	}

	if (!szDateTo.empty() && !bDateTo)
	{
		wprintf(L"Could not parse -SearchDateTo value as ISO-8601: %ws\n", szDateTo.c_str());
		return;
	}

	// Restriction tree, all stack-allocated. Sub-arrays are dedicated per clause
	// so pointers between nodes stay valid for the whole DumpContentsTable call.
	SRestriction sResTop = {};
	SRestriction sResMiddle[7] = {}; // subject, body, from, to, date, hasAttach/noAttach
	SRestriction sResSubject[2] = {}; // RES_EXIST + RES_CONTENT
	SRestriction sResBody[2] = {}; // RES_EXIST + RES_CONTENT
	SRestriction sResFrom[2] = {}; // RES_CONTENT (name) OR RES_CONTENT (email)
	SRestriction sResTo[3] = {}; // RES_CONTENT (To) OR RES_CONTENT (Cc) OR RES_SUBRESTRICTION (recipients)
	SRestriction sResRecipOr = {}; // RES_OR applied per recipient row
	SRestriction sResRecipInner[3] = {}; // RES_CONTENT on PR_SMTP_ADDRESS / PR_EMAIL_ADDRESS / PR_DISPLAY_NAME
	SRestriction sResDate[3] = {}; // RES_EXIST + RES_PROPERTY (GE) + RES_PROPERTY (LE)
	// Needles: subject, body, from-name, from-email, to, cc, dateFrom, dateTo.
	SPropValue sProp[8] = {};
	SPropValue sPropRecip[3] = {}; // recipient smtp / email / display-name needles

	// Substring, case-insensitive - matches the MCP's OrdinalIgnoreCase Contains().
	// (Deliberately NOT FL_FULLSTRING, which is what the exact -Subject path uses.)
	const auto fuzzy = static_cast<ULONG>(FL_SUBSTRING | FL_IGNORECASE);

	auto i = 0; // count of top-level middle clauses

	if (!szSubject.empty())
	{
		sResMiddle[i].rt = RES_AND;
		sResMiddle[i].res.resAnd.cRes = 2;
		sResMiddle[i].res.resAnd.lpRes = &sResSubject[0];
		sResSubject[0].rt = RES_EXIST;
		sResSubject[0].res.resExist.ulPropTag = PR_SUBJECT_W;
		sResSubject[1].rt = RES_CONTENT;
		sResSubject[1].res.resContent.ulFuzzyLevel = fuzzy;
		sResSubject[1].res.resContent.ulPropTag = PR_SUBJECT_W;
		sResSubject[1].res.resContent.lpProp = &sProp[0];
		sProp[0].ulPropTag = PR_SUBJECT_W;
		sProp[0].Value.lpszW = const_cast<LPWSTR>(szSubject.c_str());
		i++;
	}

	if (!szBody.empty())
	{
		sResMiddle[i].rt = RES_AND;
		sResMiddle[i].res.resAnd.cRes = 2;
		sResMiddle[i].res.resAnd.lpRes = &sResBody[0];
		sResBody[0].rt = RES_EXIST;
		sResBody[0].res.resExist.ulPropTag = PR_BODY_W;
		sResBody[1].rt = RES_CONTENT;
		sResBody[1].res.resContent.ulFuzzyLevel = fuzzy;
		sResBody[1].res.resContent.ulPropTag = PR_BODY_W;
		sResBody[1].res.resContent.lpProp = &sProp[1];
		sProp[1].ulPropTag = PR_BODY_W;
		sProp[1].Value.lpszW = const_cast<LPWSTR>(szBody.c_str());
		i++;
	}

	if (!szFrom.empty())
	{
		// Sender can match on display name OR SMTP/EX address.
		sResMiddle[i].rt = RES_OR;
		sResMiddle[i].res.resOr.cRes = 2;
		sResMiddle[i].res.resOr.lpRes = &sResFrom[0];
		sResFrom[0].rt = RES_CONTENT;
		sResFrom[0].res.resContent.ulFuzzyLevel = fuzzy;
		sResFrom[0].res.resContent.ulPropTag = PR_SENDER_NAME_W;
		sResFrom[0].res.resContent.lpProp = &sProp[2];
		sProp[2].ulPropTag = PR_SENDER_NAME_W;
		sProp[2].Value.lpszW = const_cast<LPWSTR>(szFrom.c_str());
		sResFrom[1].rt = RES_CONTENT;
		sResFrom[1].res.resContent.ulFuzzyLevel = fuzzy;
		sResFrom[1].res.resContent.ulPropTag = PR_SENDER_EMAIL_ADDRESS_W;
		sResFrom[1].res.resContent.lpProp = &sProp[3];
		sProp[3].ulPropTag = PR_SENDER_EMAIL_ADDRESS_W;
		sProp[3].Value.lpszW = const_cast<LPWSTR>(szFrom.c_str());
		i++;
	}

	if (!szTo.empty())
	{
		// Match the rendered To/Cc display lines OR an actual recipient row via a
		// RES_SUBRESTRICTION over PR_MESSAGE_RECIPIENTS (PR_SMTP_ADDRESS / PR_EMAIL_ADDRESS /
		// PR_DISPLAY_NAME). The subrestriction catches SMTP-only matches the display line
		// misses; the display-line disjuncts keep it working if the store can't subrestrict.
		auto* const toNeedle = const_cast<LPWSTR>(szTo.c_str());
		sResMiddle[i].rt = RES_OR;
		sResMiddle[i].res.resOr.cRes = 3;
		sResMiddle[i].res.resOr.lpRes = &sResTo[0];
		sResTo[0].rt = RES_CONTENT;
		sResTo[0].res.resContent.ulFuzzyLevel = fuzzy;
		sResTo[0].res.resContent.ulPropTag = PR_DISPLAY_TO_W;
		sResTo[0].res.resContent.lpProp = &sProp[4];
		sProp[4].ulPropTag = PR_DISPLAY_TO_W;
		sProp[4].Value.lpszW = toNeedle;
		sResTo[1].rt = RES_CONTENT;
		sResTo[1].res.resContent.ulFuzzyLevel = fuzzy;
		sResTo[1].res.resContent.ulPropTag = PR_DISPLAY_CC_W;
		sResTo[1].res.resContent.lpProp = &sProp[5];
		sProp[5].ulPropTag = PR_DISPLAY_CC_W;
		sProp[5].Value.lpszW = toNeedle;
		// RES_SUBRESTRICTION: apply an inner RES_OR to each row of the recipient table.
		sResTo[2].rt = RES_SUBRESTRICTION;
		sResTo[2].res.resSub.ulSubObject = PR_MESSAGE_RECIPIENTS_TAG;
		sResTo[2].res.resSub.lpRes = &sResRecipOr;
		sResRecipOr.rt = RES_OR;
		sResRecipOr.res.resOr.cRes = 3;
		sResRecipOr.res.resOr.lpRes = &sResRecipInner[0];
		const ULONG recipTags[3] = {PR_SMTP_ADDRESS_W, PR_EMAIL_ADDRESS_W, PR_DISPLAY_NAME_W};
		for (auto r = 0; r < 3; r++)
		{
			sResRecipInner[r].rt = RES_CONTENT;
			sResRecipInner[r].res.resContent.ulFuzzyLevel = fuzzy;
			sResRecipInner[r].res.resContent.ulPropTag = recipTags[r];
			sResRecipInner[r].res.resContent.lpProp = &sPropRecip[r];
			sPropRecip[r].ulPropTag = recipTags[r];
			sPropRecip[r].Value.lpszW = toNeedle;
		}

		i++;
	}

	if (bDateFrom || bDateTo)
	{
		// RES_EXIST guard so a message with no delivery time is excluded under a
		// date filter (mirrors the MCP's datelessExcluded rule). RELOP_GE/LE are
		// inclusive.
		auto d = 0;
		sResDate[d].rt = RES_EXIST;
		sResDate[d].res.resExist.ulPropTag = PR_MESSAGE_DELIVERY_TIME;
		d++;
		if (bDateFrom)
		{
			sResDate[d].rt = RES_PROPERTY;
			sResDate[d].res.resProperty.relop = RELOP_GE;
			sResDate[d].res.resProperty.ulPropTag = PR_MESSAGE_DELIVERY_TIME;
			sResDate[d].res.resProperty.lpProp = &sProp[6];
			sProp[6].ulPropTag = PR_MESSAGE_DELIVERY_TIME;
			sProp[6].Value.ft = ftFrom;
			d++;
		}

		if (bDateTo)
		{
			sResDate[d].rt = RES_PROPERTY;
			sResDate[d].res.resProperty.relop = RELOP_LE;
			sResDate[d].res.resProperty.ulPropTag = PR_MESSAGE_DELIVERY_TIME;
			sResDate[d].res.resProperty.lpProp = &sProp[7];
			sProp[7].ulPropTag = PR_MESSAGE_DELIVERY_TIME;
			sProp[7].Value.ft = ftTo;
			d++;
		}

		sResMiddle[i].rt = RES_AND;
		sResMiddle[i].res.resAnd.cRes = d;
		sResMiddle[i].res.resAnd.lpRes = &sResDate[0];
		i++;
	}

	if (bHasAttach)
	{
		sResMiddle[i].rt = RES_BITMASK;
		sResMiddle[i].res.resBitMask.relBMR = BMR_NEZ;
		sResMiddle[i].res.resBitMask.ulPropTag = PR_MESSAGE_FLAGS;
		sResMiddle[i].res.resBitMask.ulMask = MSGFLAG_HASATTACH;
		i++;
	}

	if (bNoAttach)
	{
		// BMR_EQZ: the MSGFLAG_HASATTACH bit is zero (no attachments).
		sResMiddle[i].rt = RES_BITMASK;
		sResMiddle[i].res.resBitMask.relBMR = BMR_EQZ;
		sResMiddle[i].res.resBitMask.ulPropTag = PR_MESSAGE_FLAGS;
		sResMiddle[i].res.resBitMask.ulMask = MSGFLAG_HASATTACH;
		i++;
	}

	LPSRestriction lpRes = nullptr;
	if (i > 0)
	{
		// resAnd and resOr share the SAndRestriction/SOrRestriction layout.
		if (bUseOr)
		{
			sResTop.rt = RES_OR;
			sResTop.res.resOr.cRes = i;
			sResTop.res.resOr.lpRes = &sResMiddle[0];
		}
		else
		{
			sResTop.rt = RES_AND;
			sResTop.res.resAnd.cRes = i;
			sResTop.res.resAnd.lpRes = &sResMiddle[0];
		}

		lpRes = &sResTop;
		output::outputRestriction(output::dbgLevel::Generic, nullptr, lpRes, nullptr);
	}

	// -Recent (if set) caps the OUTPUT to the N most-recent matches AFTER the
	// whole-folder restriction + descending delivery-time sort. Omit it for an
	// unbounded, proof-of-absence search. Warn when it's set so a windowed result
	// is never mistaken for whole-folder coverage.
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
}
