#include <UnitTest/stdafx.h>
#include <UnitTest/UnitTest.h>
#include <core/mapi/searchRestriction.h>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace searchRestrictionTest
{
	// PR_MESSAGE_RECIPIENTS is commented out in MAPIDefS.h; recompute for the subrestriction assertion.
	constexpr ULONG PR_MESSAGE_RECIPIENTS_TAG = PROP_TAG(PT_OBJECT, 0x0E12);

	TEST_CLASS(searchRestrictionTest)
	{
	public:
		// Without this, clang gets weird
		static const bool dummy_var = true;

		// BuildSearchRestriction allocates via MAPIAllocateBuffer/More — initialize the subsystem.
		TEST_CLASS_INITIALIZE(initialize)
		{
			unittest::init();
			static_cast<void>(MAPIInitialize(nullptr));
		}

		TEST_CLASS_CLEANUP(cleanup) { MAPIUninitialize(); }

		TEST_METHOD(Empty_criteria_returns_null)
		{
			const mapi::SearchCriteria c;
			Assert::IsNull(mapi::BuildSearchRestriction(c));
		}

		TEST_METHOD(Subject_builds_exist_and_substring_content)
		{
			mapi::SearchCriteria c;
			c.subject = L"wire";
			const auto lpRes = mapi::BuildSearchRestriction(c);
			Assert::IsNotNull(lpRes);
			Assert::AreEqual<ULONG>(RES_AND, lpRes->rt); // top
			Assert::AreEqual<ULONG>(1, lpRes->res.resAnd.cRes);
			const auto& clause = lpRes->res.resAnd.lpRes[0];
			Assert::AreEqual<ULONG>(RES_AND, clause.rt); // EXIST + CONTENT
			Assert::AreEqual<ULONG>(2, clause.res.resAnd.cRes);
			Assert::AreEqual<ULONG>(RES_EXIST, clause.res.resAnd.lpRes[0].rt);
			Assert::AreEqual<ULONG>(PR_SUBJECT_W, clause.res.resAnd.lpRes[0].res.resExist.ulPropTag);
			const auto& content = clause.res.resAnd.lpRes[1];
			Assert::AreEqual<ULONG>(RES_CONTENT, content.rt);
			Assert::AreEqual<ULONG>(PR_SUBJECT_W, content.res.resContent.ulPropTag);
			Assert::AreEqual<ULONG>(FL_SUBSTRING | FL_IGNORECASE, content.res.resContent.ulFuzzyLevel);
			Assert::AreEqual(L"wire", content.res.resContent.lpProp->Value.lpszW);
			MAPIFreeBuffer(lpRes);
		}

		TEST_METHOD(From_builds_or_over_name_and_email)
		{
			mapi::SearchCriteria c;
			c.from = L"alice";
			const auto lpRes = mapi::BuildSearchRestriction(c);
			Assert::IsNotNull(lpRes);
			const auto& clause = lpRes->res.resAnd.lpRes[0];
			Assert::AreEqual<ULONG>(RES_OR, clause.rt);
			Assert::AreEqual<ULONG>(2, clause.res.resOr.cRes);
			Assert::AreEqual<ULONG>(PR_SENDER_NAME_W, clause.res.resOr.lpRes[0].res.resContent.ulPropTag);
			Assert::AreEqual<ULONG>(PR_SENDER_EMAIL_ADDRESS_W, clause.res.resOr.lpRes[1].res.resContent.ulPropTag);
			MAPIFreeBuffer(lpRes);
		}

		TEST_METHOD(To_builds_display_or_with_recipient_subrestriction)
		{
			mapi::SearchCriteria c;
			c.to = L"bob";
			const auto lpRes = mapi::BuildSearchRestriction(c);
			Assert::IsNotNull(lpRes);
			const auto& clause = lpRes->res.resAnd.lpRes[0];
			Assert::AreEqual<ULONG>(RES_OR, clause.rt);
			Assert::AreEqual<ULONG>(3, clause.res.resOr.cRes);
			Assert::AreEqual<ULONG>(PR_DISPLAY_TO_W, clause.res.resOr.lpRes[0].res.resContent.ulPropTag);
			Assert::AreEqual<ULONG>(PR_DISPLAY_CC_W, clause.res.resOr.lpRes[1].res.resContent.ulPropTag);
			const auto& sub = clause.res.resOr.lpRes[2];
			Assert::AreEqual<ULONG>(RES_SUBRESTRICTION, sub.rt);
			Assert::AreEqual<ULONG>(PR_MESSAGE_RECIPIENTS_TAG, sub.res.resSub.ulSubObject);
			const auto& inner = *sub.res.resSub.lpRes;
			Assert::AreEqual<ULONG>(RES_OR, inner.rt);
			Assert::AreEqual<ULONG>(3, inner.res.resOr.cRes);
			Assert::AreEqual<ULONG>(PR_SMTP_ADDRESS_W, inner.res.resOr.lpRes[0].res.resContent.ulPropTag);
			Assert::AreEqual<ULONG>(PR_EMAIL_ADDRESS_W, inner.res.resOr.lpRes[1].res.resContent.ulPropTag);
			Assert::AreEqual<ULONG>(PR_DISPLAY_NAME_W, inner.res.resOr.lpRes[2].res.resContent.ulPropTag);
			MAPIFreeBuffer(lpRes);
		}

		TEST_METHOD(Date_range_builds_exist_ge_le_inclusive)
		{
			mapi::SearchCriteria c;
			c.hasDateFrom = true;
			c.dateFrom.dwLowDateTime = 0x11111111;
			c.dateFrom.dwHighDateTime = 0x22222222;
			c.hasDateTo = true;
			c.dateTo.dwLowDateTime = 0x33333333;
			c.dateTo.dwHighDateTime = 0x44444444;
			const auto lpRes = mapi::BuildSearchRestriction(c);
			Assert::IsNotNull(lpRes);
			const auto& clause = lpRes->res.resAnd.lpRes[0];
			Assert::AreEqual<ULONG>(RES_AND, clause.rt);
			Assert::AreEqual<ULONG>(3, clause.res.resAnd.cRes); // EXIST + GE + LE
			Assert::AreEqual<ULONG>(RES_EXIST, clause.res.resAnd.lpRes[0].rt);
			const auto& ge = clause.res.resAnd.lpRes[1];
			Assert::AreEqual<ULONG>(RES_PROPERTY, ge.rt);
			Assert::AreEqual<ULONG>(RELOP_GE, ge.res.resProperty.relop);
			Assert::AreEqual<ULONG>(PR_MESSAGE_DELIVERY_TIME, ge.res.resProperty.ulPropTag);
			Assert::AreEqual<DWORD>(0x11111111, ge.res.resProperty.lpProp->Value.ft.dwLowDateTime);
			const auto& le = clause.res.resAnd.lpRes[2];
			Assert::AreEqual<ULONG>(RELOP_LE, le.res.resProperty.relop);
			Assert::AreEqual<DWORD>(0x44444444, le.res.resProperty.lpProp->Value.ft.dwHighDateTime);
			MAPIFreeBuffer(lpRes);
		}

		TEST_METHOD(HasAttachments_uses_bitmask_nez)
		{
			mapi::SearchCriteria c;
			c.attachments = mapi::AttachFilter::Has;
			const auto lpRes = mapi::BuildSearchRestriction(c);
			Assert::IsNotNull(lpRes);
			const auto& clause = lpRes->res.resAnd.lpRes[0];
			Assert::AreEqual<ULONG>(RES_BITMASK, clause.rt);
			Assert::AreEqual<ULONG>(BMR_NEZ, clause.res.resBitMask.relBMR);
			Assert::AreEqual<ULONG>(PR_MESSAGE_FLAGS, clause.res.resBitMask.ulPropTag);
			Assert::AreEqual<ULONG>(MSGFLAG_HASATTACH, clause.res.resBitMask.ulMask);
			MAPIFreeBuffer(lpRes);
		}

		TEST_METHOD(NoAttachments_uses_bitmask_eqz)
		{
			mapi::SearchCriteria c;
			c.attachments = mapi::AttachFilter::None;
			const auto lpRes = mapi::BuildSearchRestriction(c);
			Assert::IsNotNull(lpRes);
			Assert::AreEqual<ULONG>(BMR_EQZ, lpRes->res.resAnd.lpRes[0].res.resBitMask.relBMR);
			MAPIFreeBuffer(lpRes);
		}

		TEST_METHOD(MatchAny_makes_top_node_or_and_counts_clauses)
		{
			mapi::SearchCriteria c;
			c.subject = L"x";
			c.from = L"y";
			c.attachments = mapi::AttachFilter::Has;
			c.matchAny = true;
			const auto lpRes = mapi::BuildSearchRestriction(c);
			Assert::IsNotNull(lpRes);
			Assert::AreEqual<ULONG>(RES_OR, lpRes->rt);
			Assert::AreEqual<ULONG>(3, lpRes->res.resOr.cRes); // subject + from + attach
			MAPIFreeBuffer(lpRes);
		}
	};
} // namespace searchRestrictionTest
