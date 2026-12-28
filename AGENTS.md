# Agent guide — PiForge

Instructions for AI coding agents working in this repository. Read this before
editing. It supplements `README.md`, `CONTRIBUTING.md`, `DESIGN.md` and
`PRODUCT.md`, which hold the product and architecture detail.

## What this project is

A real-time π computation instrument for Windows. A native C engine (GMP,
parallel, with a spigot digit stream and cross-verification) is driven by a
.NET host and presented in a WebView2 UI. Layout:

- `engine/` — the C π engine and its build script (`build.sh`, MSYS2/UCRT64).
- `host/` — the .NET host that launches and talks to the engine.
- `ui/` — the WebView2 front end.
- `tools/` — supporting scripts.

## Build and verify locally

The CI mirrors these steps; do not merge a change that fails them.

- Engine: from `engine/`, `PREFIX=/ucrt64 bash build.sh` under MSYS2 UCRT64. The
  build runs the correctness gate. Then
  `build/pi_engine.exe --digits 1000000 --threads 4 --verify` must succeed.
- Host: `dotnet build host/PiForge.csproj -c Release --nologo` with .NET 10.

## Git workflow

Work on a topic branch and open a pull request. `main` is protected: the
required checks (`engine (gcc + gmp)` and `host (.net 10)`) must be green and
the branch must be current with `main` before it can merge.

## Version-recovery safeguards (hard rules)

These rules exist because committed work was once lost during a rollback. Treat every one of them as non-negotiable.

1. Push every commit as you make it. Do not accumulate commits locally during a session. After each `git commit`, run `git push` in the same step, and never leave a session with unpushed commits.
2. Never rewrite published history. No `git push --force` or `--force-with-lease` on shared branches, no `git reset --hard` over pushed commits, no `git commit --amend` on pushed commits, no rebasing of commits that exist on the remote.
3. To undo a change, add a new commit that reverses it with `git revert <sha>` and push. Do not "roll files back to the previous version" by hand-editing content or `git checkout <old> -- path`; that discards the commits that made the newer state and is how work gets lost.
4. Keep `main` green. Never push a change that breaks the build or tests. If a check goes red, fix forward with a new commit; do not delete, reset, or overwrite the failing commit.
5. Tag every shippable milestone with an annotated tag (`git tag -a vX.Y.Z -m "..."`) and push the tag. Once a tag is pushed it is never moved or deleted.
6. Use branches and pull requests for non-trivial work. Merge only when the required checks are green and the branch is up to date with `main`.
7. Before any operation that could lose work, create a safety ref (`git branch safety/<topic>-<date>` or push the current state to a backup branch) so it can be recovered.
8. Never run destructive commands — `git clean -fdx`, `git push --delete`, branch deletion, `git gc --prune=now` — unless CurvesCat explicitly approves that exact action.

Maintained by **CurvesCat**.
