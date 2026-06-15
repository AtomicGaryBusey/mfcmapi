#include <core/stdafx.h>
#include <core/mapi/searchRestriction.h>
#include <core/mapi/mapiMemory.h>
#include <core/mapi/mapiFunctions.h>
#include <core/mapi/mapiOutput.h>
#include <core/utility/output.h>

namespace mapi
{
	namespace
	{
		// PT_OBJECT recipient sub-table tag (commented out in MAPIDefS.h), for RES_SUBRESTRICTION.
		constexpr ULONG PR_MESSAGE_RECIPIENTS_TAG = PROP_TAG(PT_OBJECT, 0x0E12);
		constexpr ULONG SEARCH_FUZZY = FL_SUBSTRING | FL_IGNORECASE;

		// Fill an already-allocated node as a case-insensitive substring RES_CONTENT on ulPropTag.
		// The needle string and the SPropValue are allocated under lpParent.
		void fillContent(LPSRestriction lpNode, ULONG ulPropTag, _In_ const std::wstring& szValue, _In_ const VOID* lpParent)
		{
			lpNode->rt = RES_CONTENT;
			lpNode->res.resContent.ulFuzzyLevel = SEARCH_FUZZY;
			lpNode->res.resContent.ulPropTag = ulPropTag;
			const auto lpProp = allocate<LPSPropValue>(sizeof(SPropValue), lpParent);
			lpNode->res.resContent.lpProp = lpProp;
			if (lpProp)
			{
				lpProp->ulPropTag = ulPropTag;
				lpProp->Value.lpszW = CopyStringW(szValue.c_str(), lpParent);
			}
		}

		void fillExist(LPSRestriction lpNode, ULONG ulPropTag) noexcept
		{
			lpNode->rt = RES_EXIST;
			lpNode->res.resExist.ulPropTag = ulPropTag;
			lpNode->res.resExist.ulReserved1 = 0;
			lpNode->res.resExist.ulReserved2 = 0;
		}

		// RES_AND { RES_EXIST(ulPropTag), RES_CONTENT(ulPropTag, substring) } — subject/body.
		void fillExistAndContent(LPSRestriction lpNode, ULONG ulPropTag, _In_ const std::wstring& szValue, _In_ const VOID* lpParent)
		{
			const auto lpChildren = allocate<LPSRestriction>(sizeof(SRestriction) * 2, lpParent);
			lpNode->rt = RES_AND;
			lpNode->res.resAnd.cRes = 2;
			lpNode->res.resAnd.lpRes = lpChildren;
			if (!lpChildren) return;
			fillExist(&lpChildren[0], ulPropTag);
			fillContent(&lpChildren[1], ulPropTag, szValue, lpParent);
		}

		// RES_OR over two content props (sender name/email).
		void fillOrContent2(LPSRestriction lpNode, ULONG ulTagA, ULONG ulTagB, _In_ const std::wstring& szValue, _In_ const VOID* lpParent)
		{
			const auto lpChildren = allocate<LPSRestriction>(sizeof(SRestriction) * 2, lpParent);
			lpNode->rt = RES_OR;
			lpNode->res.resOr.cRes = 2;
			lpNode->res.resOr.lpRes = lpChildren;
			if (!lpChildren) return;
			fillContent(&lpChildren[0], ulTagA, szValue, lpParent);
			fillContent(&lpChildren[1], ulTagB, szValue, lpParent);
		}

		// RES_OR { content(PR_DISPLAY_TO_W), content(PR_DISPLAY_CC_W),
		//          RES_SUBRESTRICTION(recipients, RES_OR{ smtp, email, name }) }.
		void fillToClause(LPSRestriction lpNode, _In_ const std::wstring& szValue, _In_ const VOID* lpParent)
		{
			const auto lpChildren = allocate<LPSRestriction>(sizeof(SRestriction) * 3, lpParent);
			lpNode->rt = RES_OR;
			lpNode->res.resOr.cRes = 3;
			lpNode->res.resOr.lpRes = lpChildren;
			if (!lpChildren) return;
			fillContent(&lpChildren[0], PR_DISPLAY_TO_W, szValue, lpParent);
			fillContent(&lpChildren[1], PR_DISPLAY_CC_W, szValue, lpParent);

			// Subrestriction applied to each recipient row.
			const auto lpInner = allocate<LPSRestriction>(sizeof(SRestriction), lpParent);
			lpChildren[2].rt = RES_SUBRESTRICTION;
			lpChildren[2].res.resSub.ulSubObject = PR_MESSAGE_RECIPIENTS_TAG;
			lpChildren[2].res.resSub.lpRes = lpInner;
			if (!lpInner) return;
			const auto lpRecip = allocate<LPSRestriction>(sizeof(SRestriction) * 3, lpParent);
			lpInner->rt = RES_OR;
			lpInner->res.resOr.cRes = 3;
			lpInner->res.resOr.lpRes = lpRecip;
			if (!lpRecip) return;
			fillContent(&lpRecip[0], PR_SMTP_ADDRESS_W, szValue, lpParent);
			fillContent(&lpRecip[1], PR_EMAIL_ADDRESS_W, szValue, lpParent);
			fillContent(&lpRecip[2], PR_DISPLAY_NAME_W, szValue, lpParent);
		}

		// RES_AND { RES_EXIST(delivery), [RES_PROPERTY GE ft], [RES_PROPERTY LE ft] }.
		void fillDateClause(LPSRestriction lpNode, _In_ const SearchCriteria& c, _In_ const VOID* lpParent)
		{
			ULONG cChildren = 1; // EXIST
			if (c.hasDateFrom) cChildren++;
			if (c.hasDateTo) cChildren++;
			const auto lpChildren = allocate<LPSRestriction>(sizeof(SRestriction) * cChildren, lpParent);
			lpNode->rt = RES_AND;
			lpNode->res.resAnd.cRes = cChildren;
			lpNode->res.resAnd.lpRes = lpChildren;
			if (!lpChildren) return;

			ULONG i = 0;
			fillExist(&lpChildren[i++], PR_MESSAGE_DELIVERY_TIME);
			if (c.hasDateFrom)
			{
				const auto lpProp = allocate<LPSPropValue>(sizeof(SPropValue), lpParent);
				lpChildren[i].rt = RES_PROPERTY;
				lpChildren[i].res.resProperty.relop = RELOP_GE;
				lpChildren[i].res.resProperty.ulPropTag = PR_MESSAGE_DELIVERY_TIME;
				lpChildren[i].res.resProperty.lpProp = lpProp;
				if (lpProp)
				{
					lpProp->ulPropTag = PR_MESSAGE_DELIVERY_TIME;
					lpProp->Value.ft = c.dateFrom;
				}
				i++;
			}

			if (c.hasDateTo)
			{
				const auto lpProp = allocate<LPSPropValue>(sizeof(SPropValue), lpParent);
				lpChildren[i].rt = RES_PROPERTY;
				lpChildren[i].res.resProperty.relop = RELOP_LE;
				lpChildren[i].res.resProperty.ulPropTag = PR_MESSAGE_DELIVERY_TIME;
				lpChildren[i].res.resProperty.lpProp = lpProp;
				if (lpProp)
				{
					lpProp->ulPropTag = PR_MESSAGE_DELIVERY_TIME;
					lpProp->Value.ft = c.dateTo;
				}
				i++;
			}
		}

		void fillBitmask(LPSRestriction lpNode, ULONG relBMR) noexcept
		{
			lpNode->rt = RES_BITMASK;
			lpNode->res.resBitMask.relBMR = relBMR;
			lpNode->res.resBitMask.ulPropTag = PR_MESSAGE_FLAGS;
			lpNode->res.resBitMask.ulMask = MSGFLAG_HASATTACH;
		}
	} // namespace

	_Check_return_ LPSRestriction BuildSearchRestriction(_In_ const SearchCriteria& criteria)
	{
		// Count active clauses.
		ULONG cClauses = 0;
		if (!criteria.subject.empty()) cClauses++;
		if (!criteria.body.empty()) cClauses++;
		if (!criteria.from.empty()) cClauses++;
		if (!criteria.to.empty()) cClauses++;
		if (criteria.hasDateFrom || criteria.hasDateTo) cClauses++;
		if (criteria.attachments != AttachFilter::Ignore) cClauses++;
		if (cClauses == 0) return nullptr;

		const auto lpRes = allocate<LPSRestriction>(sizeof(SRestriction), nullptr);
		if (!lpRes) return nullptr;
		const auto lpParent = lpRes; // every descendant is allocated under the root

		const auto lpMiddle = allocate<LPSRestriction>(sizeof(SRestriction) * cClauses, lpParent);
		lpRes->rt = criteria.matchAny ? RES_OR : RES_AND;
		lpRes->res.resAnd.cRes = cClauses; // resAnd/resOr share layout
		lpRes->res.resAnd.lpRes = lpMiddle;
		if (!lpMiddle) return lpRes;

		ULONG i = 0;
		if (!criteria.subject.empty()) fillExistAndContent(&lpMiddle[i++], PR_SUBJECT_W, criteria.subject, lpParent);
		if (!criteria.body.empty()) fillExistAndContent(&lpMiddle[i++], PR_BODY_W, criteria.body, lpParent);
		if (!criteria.from.empty())
			fillOrContent2(&lpMiddle[i++], PR_SENDER_NAME_W, PR_SENDER_EMAIL_ADDRESS_W, criteria.from, lpParent);
		if (!criteria.to.empty()) fillToClause(&lpMiddle[i++], criteria.to, lpParent);
		if (criteria.hasDateFrom || criteria.hasDateTo) fillDateClause(&lpMiddle[i++], criteria, lpParent);
		if (criteria.attachments != AttachFilter::Ignore)
			fillBitmask(&lpMiddle[i++], criteria.attachments == AttachFilter::Has ? BMR_NEZ : BMR_EQZ);

		output::DebugPrint(output::dbgLevel::Generic, L"BuildSearchRestriction built restriction:\n");
		output::outputRestriction(output::dbgLevel::Generic, nullptr, lpRes, nullptr);
		return lpRes;
	}
} // namespace mapi
