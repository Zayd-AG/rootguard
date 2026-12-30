# Fuzz findings

**None.** Neither the v0 parser (30 min, 487,555,985 inputs) nor the v1 parser (30 min, 484,405,967 inputs) produced a crash, a sanitizer report, or a contract violation. The v1-vs-v0 differential run (30 min, 402,225,380 inputs) found no disagreement.

No reproducers are stored here because there were none. For evidence that the harness *can* find bugs (6/6 deliberately broken parsers caught, and the two harness weaknesses that check exposed), see `docs/R4_NOTES.md` and `make fuzz-mutants`.

If a future run finds something, store the minimized input here as `<date>-<short-name>.bin`, with a line below describing it and the fix.
