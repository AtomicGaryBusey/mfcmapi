#pragma once
#include <string>

// Server-side message search restriction builder (Phase 2b).
//
// Builds a single heap-allocated SRestriction tree from a set of search criteria, suitable for
// IMAPITable::Restrict against a folder contents table. Extracted from MrMAPI's DoSearch so it can be
// reused and unit-tested. The whole tree is one MAPI allocation chain — free it with a single
// MAPIFreeBuffer(returned-pointer).

namespace mapi
{
	// Which way to test PR_MESSAGE_FLAGS / MSGFLAG_HASATTACH.
	enum class AttachFilter
	{
		Ignore, // no attachment predicate
		Has, // BMR_NEZ — has attachments
		None, // BMR_EQZ — no attachments
	};

	// Criteria for BuildSearchRestriction. Empty strings are skipped; substring matches are
	// case-insensitive (FL_SUBSTRING | FL_IGNORECASE).
	struct SearchCriteria
	{
		std::wstring subject; // substring on PR_SUBJECT_W
		std::wstring body; // substring on PR_BODY_W
		std::wstring from; // substring on PR_SENDER_NAME_W OR PR_SENDER_EMAIL_ADDRESS_W
		std::wstring to; // display To/Cc line OR a recipient row (SMTP/email/name)
		bool hasDateFrom = false;
		FILETIME dateFrom = {}; // PR_MESSAGE_DELIVERY_TIME >= (inclusive)
		bool hasDateTo = false;
		FILETIME dateTo = {}; // PR_MESSAGE_DELIVERY_TIME <= (inclusive)
		AttachFilter attachments = AttachFilter::Ignore;
		bool matchAny = false; // compose clauses with RES_OR instead of RES_AND
	};

	// Returns a heap-allocated restriction tree, or nullptr if no criteria are set. The caller owns the
	// result and must release it with MAPIFreeBuffer().
	_Check_return_ LPSRestriction BuildSearchRestriction(_In_ const SearchCriteria& criteria);
} // namespace mapi
