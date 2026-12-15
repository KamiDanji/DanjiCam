# Integration Guide

| Field | Value |
|---|---|
| Status | Active |
| Established | 2026-12-15 |
| Integration lead | Claude (review and merge preparation). The owner approves merges into `develop` and `main`. |
| Related | [GIT_WORKFLOW.md](GIT_WORKFLOW.md), [AGENT_OWNERSHIP.md](AGENT_OWNERSHIP.md) |

This guide covers how work moves from an agent branch into `develop`, and from `develop` into `main`.

## 1. Before opening a PR (author checklist)

- [ ] Branch is up to date: `git fetch origin && git merge origin/develop`, with conflicts resolved (§4).
- [ ] Builds from clean with the presets on the author's own branch (see [BUILDING.md](BUILDING.md)).
- [ ] `ctest --preset <preset>` passes (unit, gpu, lint), and new code has tests (ADR-0013).
- [ ] The PR description states the local `ctest --preset windows-msvc-debug` result. CI is currently disabled (BUILDING.md §4), so this is the merge evidence.
- [ ] No new compiler warnings (`/W4 /WX`).
- [ ] Documentation is updated: `docs/api/*` for interface changes, an ADR for decisions, `docs/DEVELOPMENT_STATUS.md` for milestone progress.
- [ ] Any interface or build-graph change is called out in the PR description (AGENT_OWNERSHIP §3).
- [ ] No secrets, build output, model weights over 50 MB, or personal paths are committed.

## 2. PR description template

```markdown
## Summary
What and why, in 1–3 sentences.

## Scope
- Subsystems touched:
- Shared interfaces changed: none | <headers> (ADR / API doc link)
- Build or dependency changes: none | <details>

## Verification
- Build: <preset> ✅
- Tests: <counts, labels>
- Manual: <what was run, and on what hardware>

## Risks / follow-ups
```

## 3. Review and merge procedure (agent branch → develop)

1. **Author** opens a PR with base `develop`.
2. **Reviewer** is the other agent when the PR touches a shared item, and the integration lead (Claude) always. Antigravity's work is never merged without review.
3. **Review checks:**
   - Correctness and tests.
   - Dependency rule: engine libraries do not link Qt, and `vcam` links only `core` (ARCHITECTURE §3).
   - No CPU/GPU readbacks outside the allowed list (ARCHITECTURE §6.3). GPU resources are pooled and reused.
   - No hooks, injection or desktop overlays (FR-18, FR-19, ADR-0011).
   - The Clean path stays independent of tracking, VFX and the compositor (ARCHITECTURE §7.2).
   - RAII, explicit ownership, bounded queues, monotonic timestamps.
4. **Integration build:** CI must be green. For PRs that touch shared interfaces or the build graph, the reviewer also verifies the merged result locally in the integration workspace without merging:

   ```powershell
   cd C:\Dev\DanjiCam            # on develop, clean working tree
   git fetch origin
   git merge --no-commit --no-ff origin/agent/antigravity/ui-vfx-studio
   # build + test
   git merge --abort             # then merge through the PR on GitHub
   ```

5. **Merge** on GitHub with a merge commit (GIT_WORKFLOW §5), after the owner approves.
6. **After the merge**, every agent runs `git merge origin/develop` into its own branch.

## 4. Conflict resolution

| Situation | Who resolves | How |
|---|---|---|
| A PR conflicts with `develop` | PR author | Merge `origin/develop` into the author's branch, resolve, test, push. Never rebase. |
| Conflict only in the author's own files | PR author | Normal resolution. |
| Conflict in another agent's files | Both | Do not pick one side wholesale (`-X ours` or `-X theirs`). Ask the owner of the file, and resolve following their answer. |
| Conflict in a shared interface or build file | Integration lead | Resolve in a dedicated PR to `develop`, then both agents merge `develop`. |
| `docs/DEVELOPMENT_STATUS.md` | PR author | Keep both sides' rows. Use the later date. |
| Disagreement about design | Owner | Write the options up in an ADR marked Proposed. The owner decides. |

If a merge goes wrong locally before it is committed, use `git merge --abort`. Do not use `git reset --hard` on a branch that holds someone else's work.

## 5. Release procedure (develop → main)

1. Cut a release PR `develop` → `main` that lists the milestone, test results and known issues.
2. The release gate passes: CI is green, and the P8 gaming matrix (ARCHITECTURE §9.5) passes for releases from M4 on.
3. The owner approves and merges with a merge commit.
4. Tag the merge commit: `git tag -a vX.Y.Z -m "..." && git push origin vX.Y.Z`.

## 6. Current state of the integration workspace (2026-12-15)

The original M0 documentation and interface headers were written in `C:\Dev\DanjiCam` (on `develop`) but never committed. They are now committed on `agent/claude/core-foundation`, and the files are byte-identical. **The untracked originals still exist in `C:\Dev\DanjiCam`.** When the M0 PR merges, `git merge` or `git pull` in that workspace will stop with "untracked working tree files would be overwritten". Once the PR has merged:

```powershell
cd C:\Dev\DanjiCam
git clean -n -d                 # preview with the SAME flags as the delete: only M0 files may be listed
git clean -f -d                 # remove the untracked copies (they now live in history)
git pull --ff-only origin develop
```
