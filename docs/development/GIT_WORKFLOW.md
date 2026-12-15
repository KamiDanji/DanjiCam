# Git Workflow

| Field | Value |
|---|---|
| Status | Active |
| Established | 2026-12-15 |
| Repository | GitHub, `KamiDanji/DanjiCam` (`origin`) |
| Related | [AGENT_OWNERSHIP.md](AGENT_OWNERSHIP.md), [INTEGRATION_GUIDE.md](INTEGRATION_GUIDE.md) |

Two development agents (Claude and Antigravity) and the project owner work on this repository at the same time. This workflow keeps their work isolated, keeps it reviewable, and never rewrites shared history.

## 1. Branches

| Branch | Purpose | Who commits | How it changes |
|---|---|---|---|
| `main` | Stable releases only | Nobody directly | Release PR from `develop`, then a tag |
| `develop` | Shared integration branch | Nobody directly | Reviewed PRs from agent branches |
| `agent/claude/core-foundation` | Claude's development branch | Claude only | Commits and merges from `develop` |
| `agent/antigravity/ui-vfx-studio` | Antigravity's development branch | Antigravity only | Commits and merges from `develop` |

Optional short-lived topic branches are allowed when an agent wants two independent PRs open at once. They are named `agent/<agent>/<topic>` (for example `agent/claude/vcam-prototype`). They are created from the agent's own branch or from `develop`, merged through a PR, and then deleted.

### Rules

1. Never commit directly to `main` or `develop`.
2. An agent commits only to its own branches (`agent/<agent>/**`).
3. Never force-push or rebase a branch that has been pushed. This applies to agent branches as well, because the other agent and the owner may have fetched them.
4. Never reset, check out over, clean or stash away another agent's uncommitted work.
5. Do not use `git stash`. The stash stack is shared by every worktree of this repository. Use a temporary `wip:` commit on your own branch instead.
6. Every feature reaches `develop` through a pull request that has been reviewed (see [INTEGRATION_GUIDE.md](INTEGRATION_GUIDE.md)).
7. Changes to shared interfaces (`include/danji/**`) and shared build files require coordination (see [AGENT_OWNERSHIP.md](AGENT_OWNERSHIP.md) §3).
8. Keep commits small and descriptive. All relevant tests must pass before requesting integration.

## 2. Worktrees

One repository, three working directories. Each agent works only in its own.

| Directory | Branch | User |
|---|---|---|
| `C:\Dev\DanjiCam` | `develop` | Owner / integration workspace (merges, integration builds, releases) |
| `C:\Dev\DanjiCam-Claude` | `agent/claude/core-foundation` | Claude |
| `C:\Dev\DanjiCam-Antigravity` | `agent/antigravity/ui-vfx-studio` | Antigravity |

All three share one object store (`C:\Dev\DanjiCam\.git`). Consequences:

- A commit made in any worktree is immediately visible to the others as a ref. Nothing has to be pushed for local review, although pushing is still required for PRs.
- Git refuses to check out the same branch in two worktrees. This is the mechanism that prevents agents from sharing a working directory. Do not override it with `--force`.
- Build output (`out/`, `build/`) is per worktree and must never be committed.

Useful commands:

```powershell
git worktree list                       # show all worktrees and their branches
git -C C:\Dev\DanjiCam-Antigravity log --oneline -5   # inspect another worktree without entering it
git worktree prune                      # only after a worktree directory was deliberately deleted
```

Creating a worktree again (for example on a new machine):

```powershell
git clone https://github.com/KamiDanji/DanjiCam.git C:\Dev\DanjiCam
cd C:\Dev\DanjiCam
git switch develop
git worktree add C:\Dev\DanjiCam-Claude      agent/claude/core-foundation
git worktree add C:\Dev\DanjiCam-Antigravity agent/antigravity/ui-vfx-studio
```

## 3. Daily cycle for an agent

```powershell
# 1. Start: bring in what others have integrated.
git fetch origin
git merge --no-edit origin/develop          # merge, never rebase

# 2. Work: small commits, Conventional Commit messages.
git add <specific files>
git commit -m "feat(capture): enumerate Brio media types"

# 3. Publish your branch.
git push origin agent/claude/core-foundation

# 4. Open a PR into develop when a reviewable unit is ready.
gh pr create --base develop --head agent/claude/core-foundation
```

## 4. Commit messages

[Conventional Commits](https://www.conventionalcommits.org/) with the subsystem as the scope:

```
<type>(<scope>): <imperative summary, at most 72 characters>

<optional body: what and why, not how>
```

- Types: `feat`, `fix`, `refactor`, `perf`, `test`, `docs`, `build`, `ci`, `chore`.
- Scopes: `core`, `gpu`, `capture`, `tracking`, `gesture`, `vfx`, `compositor`, `output`, `vcam`, `ui`, `app`, `build`, `ci`, `docs`.
- A change to `include/danji/**` names the interface in the body and links its ADR or API doc.

## 5. Merge strategy

| PR | Strategy | Why |
|---|---|---|
| Agent branch → `develop` | **Merge commit** (`--no-ff`) | Agent branches are long-lived. A squash merge would leave the agent branch out of step with `develop` and cause repeat conflicts on the next PR. |
| Topic branch → `develop` | Merge commit, or squash if the branch is deleted afterwards | Either is fine for a branch that is never reused. |
| `develop` → `main` | Merge commit, then tag `vMAJOR.MINOR.PATCH` | Each release is one identifiable point in `main`. |

After a PR merges, the agent brings the merge back into its branch with `git merge origin/develop`. That is a fast-forward or a trivial merge, never a rebase.

## 6. Recommended GitHub settings (owner action)

These are not configured yet. The owner should enable them in *Settings → Branches*:

- `main` and `develop`: require a pull request, require one approval, block force pushes and deletion.
- Once CI exists (M0.11): require the `windows` status check on both branches.
