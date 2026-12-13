# Xenarch repository instructions

- Keep project writes inside this checkout. Use existing host toolchains and avoid system changes.
- Run only controlled fixtures or explicitly trusted guest programs.
- Preserve checked guest memory, precise faults, and deterministic execution under fixed inputs.
- At meaningful milestones run relevant tests, update PROGRESS.md, and create a local Git checkpoint when permitted.
- Document observed results separately from planned work. Keep generated artifacts in an ignored build directory.
