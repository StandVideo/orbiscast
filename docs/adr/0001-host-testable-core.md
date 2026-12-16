# 0001: Keep stream validation host-testable

## Status

Accepted

## Context

Console capture requires a jailbroken PlayStation 4, but endpoint validation and stream-setup rules do not. Testing every rule on the console would slow development and make regressions harder to isolate.

## Decision

Keep platform-independent stream logic in `src/` and exercise it with C11 host tests in `tests/`. Isolate console-only capture and broadcaster integration behind narrow platform boundaries as those slices arrive.

## Consequences

The gate can validate core behavior on ordinary development machines. Console-specific defects still require hardware verification and must not be represented as host-test coverage.
