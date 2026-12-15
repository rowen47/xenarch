# Xenarch repository instructions

- Keep project writes inside this checkout. Use existing host toolchains and avoid system changes.
- Run only controlled fixtures or explicitly trusted guest programs.
- Preserve checked guest memory, precise faults, and deterministic execution under fixed inputs.
- At meaningful milestones run relevant tests, update PROGRESS.md, and create a local Git checkpoint when permitted.
- Document observed results separately from planned work. Keep generated artifacts in an ignored build directory.

## Environment and publication boundaries

- Keep all project-related writes inside Xenarch. Do not use sudo, install system-wide packages, change shell configuration or system services, alter partitions or networking, or modify existing robotics, ROS, CUDA, Conda, or other projects.
- Use approved network access only. Keep tools and downloaded reference packages workspace-local, keep generated artifacts ignored, and keep initial additional storage below 3 GiB. Do not download large VM or container images.
- Use Xenarch for controlled or explicitly trusted guests. Do not substitute unrestricted host execution for guest emulation, add bypass or piracy functionality, or claim general Linux compatibility, production readiness, or secure isolation without evidence.
- The designated public GitHub repository `rowen47/xenarch` is the approved `origin`. Verified development checkpoint pushes of repository source, build scripts, tests and documentation are authorized under the GitHub workflow below. Other external uploads require explicit authorization. This policy applies only to Xenarch. Do not delegate to additional agents without approval.

## Git development

- Keep the history meaningful and recoverable. Use `develop` as the integration branch and create a separate feature branch for major work. Treat the existing `master` and any future `main` as stable branches.
- Commit each coherent, tested milestone. Separate unrelated architecture changes, features, fixes, tests, and documentation when practical. Update the relevant documentation alongside implementation changes.
- Prioritize implementation and correctness tests. Keep progress and compatibility records concise and avoid repeating research or documentation without new evidence. Preserve existing uncommitted work.
- Never stage unrelated user modifications. Review the staged diff, run the relevant tests, and run both `git diff --check` and `git diff --cached --check` before committing.
- Record actual results, remaining limitations, and any failed or skipped tests. A skip or failure is never a pass. Avoid artificial commits or splits made solely to inflate contribution counts.

## Commit conventions

Use Conventional Commits with a meaningful scope. For substantial architecture
changes, include a body explaining the reason, implementation, and verification.

```text
feat(aarch64): implement integer instruction decoder
feat(ir): introduce typed architecture-independent operations
fix(memory): preserve precise guest state on guard failure
perf(jit): optimize native register allocation
test(lockstep): expand architectural state comparisons
refactor(core): separate guest architecture interfaces
docs(architecture): document frontend extension contracts
ci(build): add automated Linux regression checks
```

## GitHub development

- Push tested milestone commits to the designated development branch at Xenarch `origin`. Public visibility is expected. Request execution-environment approval when required. Verify the destination before pushing.
- Batch related verified local checkpoints into fewer pushes. Continue independent local work while hosted checks run, avoid prolonged polling, and check final hosted CI before concluding a major milestone.
- Use fast-forward pushes only. Never force-push or rewrite published history. Ask before deleting remote branches or release tags. Preserve stable releases and their tags.
- Check tracked-file hygiene and scan for secrets before pushing. Keep credentials, private information, unrelated project files, local datasets, downloaded toolchains and generated build artifacts out of Git and pushes. Preserve the MIT license and upstream attribution. Change repository visibility, access permissions or the repository name only with explicit owner approval.
- Keep ordinary feature pushes off `main` and `master`. Explicit approval is required to merge a major development branch into the stable branch or create a published GitHub release.

## Continuous integration

- Keep a minimal GitHub Actions Linux build and regression workflow. Run sanitizer and independent reference checks where practical.
- Pin external actions and reference inputs. Use runner-provided or automatically provisioned tools. CI must not require paid AI services, private credentials, or tools installed manually by a developer.
- Document CI coverage and local-only checks in [the CI guide](docs/CI.md). Report a missing or skipped check accurately.

## Milestone reporting

Report the branch and commit hash, implemented functionality, tests performed
and their outcomes, known limitations, push status, and CI status when available.


## Versioning and release policy

Use Semantic Versioning and explicit experimental or prerelease labels where appropriate.

- Patch version: bug fixes and minor corrections.
- Minor version: significant new functionality.
- Major version: incompatible changes to established public interfaces.

Maintain feature branches, meaningful local commits and periodic GitHub pushes.

At the completion of each substantial version milestone:

1. Complete relevant implementation and verification.
2. Update the README, compatibility matrix and changelog.
3. Review limitations and security implications.
4. Prepare a release candidate.
5. Obtain project-owner approval.
6. Integrate into the designated release branch.
7. Create and push an annotated version tag.
8. Create a GitHub release or prerelease.
9. Begin the next version on a separate development branch.

Never modify existing release tags or rewrite published history.

Keep the repository public under the owner-approved open-source policy.

Prioritize implementation over repetitive Git operations, documentation and CI polling.

Do not create releases merely to increase the version number.
