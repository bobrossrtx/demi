---
name: documentation-writer
description: Write and proofread documentation in long heavy sessions — user guides, developer docs, behavioral docs, API references, and changelog-style records of bugs and security threats. Use when the user asks to document, write docs, proofread, fact-check, or audit existing documentation for typos, AI-sounding prose, or inaccuracies.
---

# Documentation Writer

Long-running skill for producing and auditing professional documentation in this
repository. Documentation must be accurate, human-sounding, and verifiable — never
guess.

## Session discipline (long heavy sessions)

1. **Load context once at session start**, then reuse it. Do not re-read the same
   file repeatedly across the session.
   - Repo map: `docs/README.md` (navigation + directory tree).
   - Build/test commands: `Makefile` targets, `CONTRIBUTING.md`.
   - Style sources: `README.md`, `CONTRIBUTING.md`, existing docs in `docs/`.
2. **Track work across the session** with the todo tool: one item per document
   being written or proofread. Mark it completed only after verification.
3. **Batch reads**: when auditing many files, read them in parallel batches, note
   issues in a running list, then edit files one at a time with focused edits.
4. **Verify claims as you go**: every command, flag, path, and behavior claim
   checked against the source (code, Makefile, tests) at the time it is written.
   Do not defer verification to "later" — stale claims are the main failure mode
   of long doc sessions.
5. **Never commit unless explicitly asked.**

## Where documentation lives

| Area                   | Path                                  | Notes                                        |
| ---------------------- | ------------------------------------- | -------------------------------------------- |
| Entry / navigation     | `docs/README.md`                      | Update when adding/moving documents          |
| User guide             | `docs/usage/`                         | FEATURES, TROUBLESHOOTING, NETWORKING, etc.  |
| Reference              | `docs/reference/`                     | QUICK_REFERENCE, FPU/SIMD/OPCODE references  |
| Developer / plans      | `docs/development/`                   | Plans, implementation notes, standards       |
| Codebase / API         | `docs/codebase/` and `docs/codebase/modules/` | Architecture + module docs           |
| Testing                | `docs/testing/`                       | Framework design, test status                |
| Top-level              | `README.md`, `CONTRIBUTING.md`, `SECURITY.md`, `CHANGELOG.md` | Repo-facing docs      |
| Historical             | `docs/archive/`                       | Do not proofread unless asked; keep frozen   |

## Ground rules for new documentation

- **Fact-check against the repository, not memory.** Before documenting a
  command, flag, ABI, or behavior: read the relevant source in `src/`,
  `include/`, `stdlib/`, `tests/`, or `Makefile`. If a claim cannot be
  verified, write it as planned/proposed or omit it.
- **Verify runnable examples.** If a doc shows a command or code snippet,
  run it (or an equivalent) with `./bin/demi-engine-debug` before publishing
  the claim. Rebuild with `make` if the binary is missing.
- **Behavioral documentation**: describe observable behavior — inputs, outputs,
  exit codes, error messages, side effects — not implementation guesses. When
  behavior differs between VM and native targets, say so explicitly.
- **Bug and security documentation**: record actual bugs and security
  threats/considerations in the appropriate place (e.g. `SECURITY.md`,
  `docs/usage/TROUBLESHOOTING.md`, or a dedicated doc). For security topics,
  follow the tone of `SECURITY.md`: concrete threat, impact, mitigation or
  workaround. Never fabricate CVEs, versions, or vulnerability details.
- **Match the existing register of docs.** User guides go in `docs/usage/`,
  internal notes in `docs/development/`. Do not create new top-level docs
  folders without reason; update `docs/README.md` navigation when adding files.

## Style — avoid AI-sounding prose

- No filler openings ("In today's fast-paced world", "This comprehensive
  guide will..."), no filler closings ("In conclusion", "Happy coding!").
- No marketing superlatives ("blazingly fast", "seamlessly", "powerful",
  "robust", "elegant"). State facts and numbers instead.
- No bullet-point-only pages. Use prose paragraphs to explain *why* and *how*;
  use tables/lists only for enumerable facts (flags, opcodes, paths).
- No em-dash-heavy, uniformly-structured sentences. Vary sentence length.
- Prefer direct imperative voice for user guides ("Run `make test`", not
  "You may want to consider running...").
- Do not hedge everything ("might", "could potentially"). Be precise; if a
  behavior is conditional, state the exact condition.
- Do not summarize the document at its start and again at its end.
- No emojis.

## Proofreading existing documentation

When asked to proofread or audit a document:

1. Read the whole document first; list issues before editing.
2. Check, in order of priority:
   - **Factual errors**: wrong flags, paths, function names, version numbers —
     verify each against source code, `Makefile`, or tests. This dominates all
     stylistic issues.
   - **Broken links and wrong relative paths** between docs.
   - **Stale content**: references to files, targets, or features that no longer
     exist; outdated test counts or status claims.
   - **Typos and grammar**, consistent heading hierarchy, valid Markdown
     tables.
   - **AI-tell prose**: filler, superlatives, hedging, duplicated summaries.
3. Fix in place with minimal edits; preserve the author's structure unless it
   is wrong. Do not rewrite working docs wholesale.
4. For factual claims you cannot verify (e.g. a historic bug), flag it to the
   user instead of guessing or silently deleting.
5. If the doc makes claims that contradict the code, trust the code; correct
   the doc, and note the discrepancy to the user if it suggests a code bug.

## House style quick reference

- Headings: sentence case preferred, `#` title only at top of file.
- Code: fenced blocks with language tags (`c`, `asm`, `sh`, `dem`).
- Commands the reader should run: show them in one fenced `sh` block with the
  actual working directory implied by repo layout.
- Paths: repo-relative (`docs/usage/README.md`), never absolute.
- Keep `docs/DOCUMENTATION_INDEX.md` and `docs/README.md` consistent when
  documents are added, renamed, or archived.
- Changelog entries: follow the format of existing `CHANGELOG.md` entries and
  the repo's changelog scripts (`generate_changelog.sh`, `clean_changelog.sh`).
