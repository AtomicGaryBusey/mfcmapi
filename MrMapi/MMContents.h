#pragma once
// Contents table output for MrMAPI

// Shared by MMContents.cpp (-Contents) and MMSearch.cpp (-Query). Applies an
// optional restriction against the folder contents table and dumps the results.
void DumpContentsTable(
	_In_z_ LPCWSTR lpszProfile,
	_In_ LPMDB lpMDB,
	_In_ LPMAPIFOLDER lpFolder,
	_In_z_ LPCWSTR lpszDir,
	_In_z_ LPCWSTR lpszFolder,
	_In_ ULONG ulCount,
	_In_opt_ LPSRestriction lpRes);

void DoContents(LPMDB lpMDB, LPMAPIFOLDER lpFolder);
void DoMSG();