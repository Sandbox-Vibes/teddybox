# Release process

TeddyBox is public. Ideas are welcome at any time, but between an idea, its
implementation and its release there is a fixed distance. **A feature is
done when it has passed its test** ([TESTPLAN.md](TESTPLAN.md)).

## Rules

1. **Ideas become issues first.** Every idea is an issue with the label
   `idea`, no code. During a freeze or test phase no idea becomes a PR.
2. **At most two open feature PRs.** A new one starts only when one is
   merged or closed. Bug fixes are not limited.
3. **Features are tested alone, bug fixes in the beta.** A feature PR is
   tested on hardware on its own (L1) before it is merged. A bug fix goes
   straight into the next beta and is tested there; the beta's test report
   names the fixes it contains. A fix that changes behaviour or is risky
   (power, sleep, memory layout and stacks, battery model, NFC timing) is
   treated like a feature: tested alone, or moved to the next minor
   release. The PR says which way and why, in one sentence.
4. **Every test is written down** as a test report issue (`test-report`).
   One report per beta is enough; it may collect several days of use.
5. **Stable is conservative.** New behaviour comes off by default, in the
   beta first, or only in the debug build.

## Cycle (about 4 weeks)

| Phase | Length | Allowed | Done when |
|---|---|---|---|
| Planning | 1 day | pick 1–3 `idea` issues for this cycle | the issues are labelled for the milestone |
| Development | 1–2 weeks | the picked issues, bug fixes; max. 2 feature PRs | each PR passed L0 and L1 (labels `needs-test` → `tested`) |
| Feature freeze + beta | – | bug fixes only | `vX.Y.0-beta.N` published as a pre-release |
| Test phase | at least 1 week from the first beta | bug fixes only, collected into the next beta | full plan T01–T15 passed (see below), at least one test report on the release build, no open `release-blocker` |
| Release | 1 day | – | stable published, release notes with known limitations |
| Review | 1 day | – | what went wrong, what to change in the plan; then the next cycle starts |

The cycle is a frame, not a deadline: if the test phase finds problems it
gets longer, the release does not come earlier.

**What a new beta has to repeat.** Tests T01–T14 that passed on an earlier
beta of the same cycle still count if the later betas did not touch their
area; the new beta repeats the smoke test and the tests of the areas its
fixes touch. The 72 h run (T15) is always done on the last beta's release
build. A fix that comes during that run restarts it, unless it only touches
an area the run does not use (e.g. a setup page text); then its own test is
enough.

**A test the hardware does not allow.** If a test cannot be done because
the hardware for it is missing (e.g. T01/T02 need the serial connection),
its result may be taken over from the last stable release, but only if the
code of its area is unchanged since then. The test report says so
explicitly, with the reason and the evidence (e.g. an empty
`git diff vX.Y.Z -- <files>`). The test is repeated before the next minor
release.

**Release branch.** While a beta is being prepared, bug fixes are merged into
its release branch (one release PR, merged once). Each fix still has its own
PR for review and history; merging the release PR closes them.

## Channels and versions

- **Stable** `vX.Y.Z`: GitHub "Latest" release. Only what went through a
  full cycle. Bug fix releases (`vX.Y.Z+1`) still need the smoke test and the
  tests of the fixed area.
- **Beta** `vX.Y.0-beta.N`: GitHub pre-release, clearly marked
  experimental. For testers.
- **Debug build**: attached to betas (`-debug.bin`), only for diagnosis
  (SD card log, battery test mode); not for the stability verdict.

Every release has the `.bin`, the `.elf` (crash dumps) and release notes:
changes, tested hardware revisions, known limitations, link to the test
reports.

## Labels

| Label | Meaning |
|---|---|
| `idea` | idea, parked until a cycle picks it |
| `needs-test` | PR passed L0, waits for the hardware test (L1) |
| `tested` | PR passed L1, report linked |
| `test-report` | test report |
| `release-blocker` | must be fixed before the next release |
| `debug-tool` | only for diagnosis / the debug build |
| `unconfirmed` | bug reported, not reproduced yet |

## Testers

Two or three testers with different hardware revisions help more than any
number of tests on one box. Testers install betas, run the smoke test or
parts of the plan and file a test report; problems go into `bug` issues.
