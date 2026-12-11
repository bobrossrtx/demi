# Development Roadmap — v0.1.1-alpha

> **Status:** proposed scope for the first post-release patch
> **Baseline:** v0.1.0-alpha (tagged 2026-12-11)
> **Versioning policy:** from v0.1.0 onward, releases are patches — the third
> digit increments (`v0.1.*-alpha`). A patch ships defect fixes and hygiene;
> new feature surfaces (demi.toml, stdlib Phase 3, SIMD expansion) wait for
> later patches in the v0.1 series.
> **Sources:** TODO.md (post-alpha work order, item 8), the 2026-12-11
> pre-release analysis (`~/Documents/demi/prerelease-notes/PRE_RELEASE_ANALYSIS.md`),
> and the security review's deferred-risk list (R3/R4/R6).

---

## Goal

One sentence: **fix the defects users will actually hit in the first week with
the alpha, and land the toolchain hygiene that makes the next patches cheap.**

The v0.1.1-alpha release gate: every P0 below done, suites green in debug AND
sanitize builds (unit + asm + all four regression scripts), golden-vector
harness passing, CHANGELOG + VERSION bumped, tag `v0.1.1-alpha` pushed and
published as a GitHub prerelease.

---

## P0 — must ship (release-blocking)

### 1. Dynamic-array grow-on-null defect (R3 / FZ-005-related)

The single most user-visible live defect. `SYS_ARRAY_SET` grow-on-null does
O(n^2) copies, leaks the old array, and OOMs past ~450 interleaved entries in
the 1 MB default VM. Guests reach the cliff trivially; the failure mode is
silent failed writes (-1). Currently worked around in the benchmark kernels
(rep-loops) — the workaround comes OUT when this lands.

- [ ] Geometric growth + correct last-allocation tracking in the array
      syscall path (`src/vm/cpu.cpp` SYS_ARRAY_SET/SYS_ARRAY_NEW)
- [ ] Fix the leak (old backing store released on grow)
- [ ] Regression test: >450 interleaved grow-on-null arrays in the 1 MB
      default config must succeed; copy count must be O(n log n)-bounded
      (assert via tick counters, not wall time)
- [ ] Un-workaround the benchmark kernels (matrix, sort) and re-stamp
      README/CHANGELOG/benchmarks via `benchmarks/stamp_results.py`
- [ ] Golden-vector harness green (array state appears in full-state compares)

### 2. Library resolution is CWD-dependent (§17 tooling bug)

From outside the repo root, the installed stdlib manifest wins
(`find_library_source`, `src/language/codegen/native_compiler.cpp`) and stale
installed copies make `-A x.dem -o out` fail with 0xE501. Any user who
installed via `make install-stdlib` and then builds from a checkout hits this.

- [ ] Prefer the dev tree when the invoking context has one; otherwise sync
      semantics with the installed manifest (explicit precedence, documented)
- [ ] Test: compile the same program from repo root, from `$HOME`, and from
      `/tmp` with a deliberately stale installed stdlib — all three must
      produce identical bytecode
- [ ] Document the resolution order in EMBEDDING_API.md or the usage docs

---

## P1 — should ship (scope for this patch, may slip to v0.1.2 if P0 overruns)

### 3. DEBUG directive migration off 0x42 (§1a)

Assembler-side only now that the fallback 0x42 divergence is fixed. The ISA
version bump (`k_isa_version++`) is the natural vehicle: it forces
reassembly, so the opcode renumbering cannot strand stale artifacts.

- [ ] Pick a free opcode byte, move the DEBUG directive family off 0x42
- [ ] Bump the ISA version; update assembler syntax + docs + tests
      (the 5+1 sites listed in §1a)
- [ ] OPCODE_STATUS.md updated (dead slots shrink by one family)

### 4. Known-failing coverage gaps from the release run

Two pre-existing, stash-verified failures/gaps that should not survive into a
second release:

- [ ] 64-bit interrupt-frame coverage (G2 follow-up: the 64-bit frame path is
      unpinned; 32-bit has 12+ pinned tests via `TestContext::pin_cpu_mode`)
- [ ] `inc64_in_loop` under `-x86` (pre-existing asm failure, verified
      identical on pre-G2 code — fix or file with a documented reason)

### 5. Native CALL runtime for hand-written `.asm` guests

The `.dem` native path works; hand-written `.asm` guests segfault in the
native CALL runtime. The regression suite's call tests are VM-only, so CI
never sees it.

- [ ] Root-cause + fix the `.asm` native CALL path
- [ ] Extend the x64 regression suite with a native-executed call test

### 6. Codacy hygiene (R6)

- [ ] Repo-side: raise Lizard `ccn` 8->12, `nloc` 50->80 per
      `notes/codacy-before-after.md` (the Codacy web UI toggle is 2 minutes
      but needs the maintainer account)
- [ ] Mechanical sweep: ~31 `string::find(...) == 0` -> `starts_with`

---

## P2 — stretch (drop without ceremony if the patch grows)

- **R4 lazy-commit completion** (FZ-005/MEM-003): ~120 eager memory-access
  sites remain; consequence is footprint, not corruption. Good candidate for
  a mechanical `@batch-worker` pass.
- **D4 minimal CFI / D6 PT_DYNAMIC alignment**: native-debugging polish;
  deferred "when gdb-parity matters" per the prerelease analysis.
- **§15 docs truth**: prune contradictory "Current Status" sections in
  roadmap.md to one; status banners for `docs/development/*` dead docs.

---

## Explicit non-goals for v0.1.1-alpha

Deferred to later v0.1.* patches, in the order the work order implies:

| Item | Target |
|---|---|
| stdlib Phase 3 (file.*, float ABI, sys.argc/argv) | v0.1.2-alpha |
| demi.toml project configuration (flagship Phase 4) | v0.1.3+ |
| SIMD gaps (§3c), DASM Stage 2/3, REPL return (§6b) | v0.1.x backlog |
| Sockets, SYS_CREAT, signal handling (§5) | with the threat-model revisit |
| Embedding API review (unified errors, quotas, async) | blocked on threat-model revisit |

---

## Release mechanics

Branching model (from v0.1.1-alpha on): `main` is the stable line — it only
receives gated merges and release tags, and it must stay installable (the
curl entry point fetches install.sh from `main`, and the no-tag fallback
installs `main`). Patch development accumulates on `develop`; users get
updates when a gated merge lands on `main` and the tag is pushed (the
install script's default tracks the newest `v*` tag). Never name a branch
after the release tag — the v0.1.0 release shipped a branch and tag with the
same name, which made the refname ambiguous. Old release branches are not
deleted: once fully merged and tagged they are renamed to
`archive/<name>` (e.g. `archive/v0.1.0-alpha`) as a historical record.

1. `VERSION` -> `0.1.1-alpha`; CHANGELOG gets a `[0.1.1-alpha]` section
   (patch section: fixes + hygiene, no performance claims unless re-measured
   via the stamp pipeline).
2. Merge `develop` -> `main`; tag `v0.1.1-alpha` on main (annotated, tag
   only; pushes use explicit `refs/tags/`).
3. GitHub Release from the tag, `isPrerelease=true`, notes = tag annotation.
4. Gate before tagging: full suites in debug AND sanitize (unit + asm +
   4 regression scripts), golden-vector harness, clean `git status`.
