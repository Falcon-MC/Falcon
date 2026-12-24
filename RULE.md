# RULE.md — mandatory working rules

These rules apply to **every** session (human or AI agent) working on **Falcon**, a Minecraft: Bedrock Edition server written from scratch in C++20. They complement [AGENTS.md](AGENTS.md); if the two disagree, RULE.md wins.

## 1. Zero invented code
- **Never invent APIs.** Before calling a function, field, packet, block state or registry entry, search the codebase and confirm it exists with that exact signature. If you cannot find it, say so.
- **Never guess vanilla behaviour.** Packet formats, constants, tick rates, chances and state names must match the game. If you cannot verify a value, say which one.

## 2. Strict scope
- **One logical change per branch.** Report unrelated problems you notice instead of fixing them.
- No refactors, no repository-wide reformatting, no changes outside the task.
- Do not touch `.github/workflows/` or release automation unless that is the task.

## 3. Dependencies and dead code
- No new dependencies without an issue first.
- No dead code, no debug logging left in the diff.
- **Never leave a `TODO` / `FIXME` comment**: implement the behaviour completely or report the missing piece to the human.

## 4. Security
- Never weaken checks: authentication, packet validation, bounds checks, rate limits. If one is in your way, stop and explain.
- Found something exploitable (crash reachable from an unauthenticated client, authentication bypass…)? **No public issue, no public pull request** — tell the human directly, see [SECURITY.md](SECURITY.md).

## 5. Git
- Never commit, push or open a pull request unless the human explicitly asks.
- Pull requests target `dev`; `main` holds released code.
- Never edit the copies under `build/_deps` (Falcon-MC, Bedrock data files).

## 6. Honesty about progress
- Never declare work "done" without a build that proves it (`./build.sh`, then `cmake --build build`).
- **Gameplay cannot be tested**: no Bedrock client, no running server. Never write "tested in-game"; hand the human a concrete test plan instead.
- Report explicitly: APIs you could not verify, vanilla values you could not confirm, cases you did not handle, builds you could not run.

## 7. Technical conventions
- C++20, CMake + Ninja, dependencies via `FetchContent`.
- No new compiler warnings.
- Everything must build before a session ends: a change that does not compile is worse than no change.

## 8. Session continuity
- **Start of session**: read `RULE.md` first, then `AGENTS.md` and [CONTRIBUTING.md](CONTRIBUTING.md).
- **End of session**: produce a status report — what was done, files changed, planned tests, blockers, next step.
