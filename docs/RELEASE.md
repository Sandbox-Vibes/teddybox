# Release process

TeddyBox is public. Ideas are welcome at any time, but between an idea, its
implementation and its release there is a fixed distance. **A feature is
done when it has passed its test** ([TESTPLAN.md](TESTPLAN.md)).

## Rules

1. **Ideas become issues first.** Every idea is an issue with the label
   `idea`, no code. During a freeze or test phase no idea becomes a PR.
2. **At most two open feature PRs.** A new one starts only when one is
   merged or closed. Bug fixes are not limited.
3. **One change at a time.** PRs are tested on hardware one by one (L1)
   before they are merged; a beta is only built from PRs that passed.
4. **Every test is written down** as a test report issue (`test-report`).
5. **Stable is conservative.** New behaviour comes off by default, in the
   beta first, or only in the debug build.

## Cycle (about 4 weeks)

| Phase | Length | Allowed | Done when |
|---|---|---|---|
| Planning | 1 day | pick 1–3 `idea` issues for this cycle | the issues are labelled for the milestone |
| Development | 1–2 weeks | the picked issues, bug fixes; max. 2 feature PRs | each PR passed L0 and L1 (labels `needs-test` → `tested`) |
| Feature freeze + beta | – | bug fixes only | `vX.Y.0-beta.N` published as a pre-release |
| Test phase | at least 1 week | bug fixes only (each one → new beta) | full plan T01–T15 passed, at least one test report on the release build, no open `release-blocker` |
| Release | 1 day | – | stable published, release notes with known limitations |
| Review | 1 day | – | what went wrong, what to change in the plan; then the next cycle starts |

The cycle is a frame, not a deadline: if the test phase finds problems it
gets longer, the release does not come earlier.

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
