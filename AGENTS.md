# OrbisCast Agent Guide

`orbiscast` (`OrbisCast`) is a public C11 on-console broadcaster for jailbroken PlayStation 4 systems. It captures hardware-encoded H.264 video and audio on the console and broadcasts directly over RTMP or HTTP.

## Invariants

- Keep this root `AGENTS.md` as the only agent instruction file. Do not add `CLAUDE.md`, `GEMINI.md`, `.cursorrules`, `.windsurfrules`, or `.clinerules`.
- Run `mise run gate` before every push. `hk.pkl` wires the same gate into `pre-push`.
- Use Conventional Commits. Do not add agent co-author trailers or agent names to commits or branches.
- Keep domain terms in `GLOSSARY.md` and durable architecture decisions in `docs/adr/NNNN-slug.md`.
- Put host-testable logic in `src/` and host tests in `tests/`. Keep console-only integration behind narrow boundaries.
- This repository is a public record. Use placeholders such as `<PS4_IP>` and `<STREAM_KEY>`; never commit personal paths, addresses, account identifiers, or stream keys.
- Track future work in GitHub Issues, not permanent plan files. Use `.scratch/` only for temporary local artifacts.

## Verification

```sh
mise run gate
```

The gate compiles and runs C11 host tests, checks C syntax and formatting invariants, and validates the agent-entrypoint layout.
