#pragma once
// Native server-side SRestriction search for MrMAPI (Phase 2b).
// Builds an SRestriction from the -Search* switches and applies it against the
// folder contents table, reusing the existing DumpContentsTable output pipeline.

void DoSearch(LPMDB lpMDB, LPMAPIFOLDER lpFolder);
