# AGENTS.md

Agent rules for this repository. Behavior, boundaries, acceptance rules, and terms live in [SPEC.md](SPEC.md); usage and build steps live in [README.md](README.md). Edit SPEC.md before you change behavior; record new decisions in SPEC.md §7 and add no new documents.

## Read first

- Changing behavior or judging whether work is done: SPEC.md §3 rules and §5 acceptance matrix.
- Naming anything: the terms in SPEC.md §7, in code, tests, and commits.
- Checking what is unverified: SPEC.md §1.

## Work rules

- Change only what the task needs, and keep unrelated edits out of the diff.
- C++23, native Win32, CMake + Ninja + MSVC, static runtime (`/MT`), no third-party code. Keep the core model free of Windows APIs.
- Add or update tests for changed behavior.
- Keep caches, build output, and scratch data in `.pi/` (git-ignored). One project, one agent.
- Routine reversible work needs no approval. Ask before deleting data, publishing, or exposing credentials.
- Track work in GitHub Issues (`Coh1e/unsleep`): `gh --repo Coh1e/unsleep`, long bodies via `--body-file`; labels `needs-triage`, `needs-info`, `ready-for-agent`, `ready-for-human`, `wontfix`.

## Verify

```powershell
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release; cmake --build build-release
ctest --test-dir build-release --output-on-failure
node resources/icons/generate-icons-gpt.mjs --check
```

Run the MSVC environment first (see README). Name every check that did not run; never report a planned check as done.

## Finish

Report the result, key changes, checks with outcomes, and remaining limitations. End with exactly one next action:

```text
Next action: [one specific action] / Chat: SAME | NEW / Reason: [why] / Prompt: [ready-to-use]
```

Use `SAME` while the current context still helps; use `NEW` for independent work, with a self-contained prompt.
