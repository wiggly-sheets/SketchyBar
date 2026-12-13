# Handoff: adversarial review + fixer loop on this branch

Written mid-run (round 23 complete, round 24 not started). Everything below is how the
current work on this branch was produced, so it can be picked up later without replaying
the history.

## Goal and bar

A thermo-nuclear code-quality review of the whole branch diff
(`git diff 6284ee816601486ace33ca48a0271832eec6de35` against the working tree; the
merge-base of the long-lived feature branch). The standing acceptance bar, set by the
user: **two consecutive full rounds in which every partition comes back CLEAN** from
fresh adversarial reviewers. One clean round is not enough. No commit unless asked.

## Partitions

Each review round runs three reviewers in parallel, split by file ownership:

- **bar / platform**: bar, bar_manager, bar_mouse, bar_geometry, popup, popup_subdomain,
  tooltip, event, group, hover, display_selection, display_layout, device_events,
  display*, window, animation, context, surface, layer, tests/side_bar_rotation_test.c,
  tests/display_selector_test.c.
- **text / rendering**: text, badge, text_markup, text_line, image, ring, slider, font,
  symbol.m, tests/markup_test.c.
- **item / misc / build**: bar_item, bar_item_subdomain, bar_property, background,
  message, defines, helpers, power, alias, source_pid, menubar_agent, shapes, graph,
  mach, env_vars, sketchybar.c, makefiles, test stubs, tests/lazy_item_windows_test.c.

## Reviewer subagents

- Agent type: `reviewer` (read-only; it never edits).
- **Always a fresh session per round** - never reuse a reviewer session, or it stops
  being adversarial and starts defending its own earlier verdicts.
- Model: whatever the user currently specifies for subagents
  (`meta/muse-ember-1.1#max` as of this handoff).
- Each prompt: load the `thermo-nuclear-code-quality-review` skill first; name the
  partition files; list the previous round's fixes to verify (with file:line); list the
  accepted deltas it must not re-report; require the output format
  `VERDICT: CLEAN or NOT CLEAN` followed by ranked findings with file:line, evidence
  and a suggested fix.
- Reviewers run in the background; verdicts arrive as messages and are handled one by
  one.

## Fixer subagents

- Agent type: `general`, one **persistent owner session per partition** (W-TEXT,
  W-ITEM, bar worker), so each worker keeps its partition's history across rounds.
  Sessions can expire or hit provider usage limits - then start a fresh `general`
  session and give it the full context again.
- Each verdict is dispatched as a follow-up with the numbered findings, plus:
  verify each against the source first (the reviewer may be wrong); fix valid ones;
  reply one line per finding, `fixed (how)` or `rejected (evidence)`; **edit only, no
  builds or tests** (builds are central to avoid parallel build collisions); stay
  inside the owned file set.
- Workers may reject with evidence - reviewer claims are not blindly accepted. Several
  rounds had findings rejected after source verification (e.g. a "dropped per-item
  mouse.exited" claim that was already delivered through the global path).
- Disjoint file sets per worker; when a fix needs a file another worker owns, either
  route it to that owner or note the deviation.

## Central verification (orchestrator)

After every round's fixes land:

1. Build: `make -j8 arm64`, then
   `make -j8 -C tests bin/markup-test bin/display-selector-test bin/side-bar-rotation-test bin/lazy-item-windows-test`
   (explicit targets - the tests default goal RUNS the binaries and stops at
   lazy-item-windows).
2. Run `tests/bin/markup-test`, `display-selector-test`, `side-bar-rotation-test`
   and check exit codes. Then the same three ASan binaries
   (`make -C tests test-asan`, run from `tests/bin-asan/`).
3. `lazy-item-windows-test` cannot run in this environment: it needs a real SLS/GUI
   session and fails with `no SLS connection`. Environmental, stated in every report,
   never "fixed".
4. Only a clean central build + green tests lets the next round start.

Practical environment quirks: long compound commands in the PTY tool time out - run
long builds detached in tmux writing to a log file (`/tmp/centralN.log`, ending with
ALLDONE and per-binary exit codes), then poll the log with short commands. A timed-out
PTY command may still have executed (check before retrying).

## Round history

R1-R23: every full round was NOT CLEAN. Individual partitions came back CLEAN a few
times (text in R11 and R12), but the bar needs all three in the same round, twice in a
row. Each round's findings were fixed (or rejected with evidence) before the next
round started. Accepted, documented deltas (display serialize format, rotation
restricted to 0/90/270, popup chin at top, markup SGR scope, slider foreground sync
semantics, ...) are carried in the round prompts and must not be re-litigated unless a
reviewer proves something is strictly worse.

## Current state at handoff

- All R23 fixes are central-verified: build clean (0 compiler errors/warnings), the
  three runnable test binaries pass normal and ASan.
- Commits on the branch, oldest relevant first: `18c643a`, `424e6f2` (R7-era),
  `58f6320`, `49a0f11`, `a19da63`, `d039da8`, `5e2f0b4`, `e8ad6cf` (mid-run batching and
  the common.mk build change), then the final batches `6b8bd41` (text), `cc3a0b6`
  (bar/platform) and `c44efa5` (items/misc/build). This document is committed last; the
  working tree is otherwise clean.
- Next step when resuming: launch round 24 with three fresh reviewers, same
  partitions, verify the R23 fixes in the prompts, and keep going until two
  consecutive full CLEAN rounds.
- Final deliverable after the loop: a report with `git diff --stat`, test results
  (including the lazy-item-windows environmental caveat), the intentional behavior
  deltas, and the runtime visual checks that remain unverifiable headless (side-bar
  tooltip/popup/bracket placement, rotated slider drags, image loading).
