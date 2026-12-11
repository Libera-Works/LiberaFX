# LIBERA FX Review Skill

An evidence-driven Agent Skill for independent, repeatable reviews of the LIBERA FX repository.

## Contents

- `SKILL.md` — entry point and mandatory review workflow
- `references/` — review dimensions, domain vocabulary, parity, lifecycle, QA, and adversarial protocols
- `templates/review-report.md` — consistent report structure
- `scripts/review-preflight.sh` — read-only Git/repository state capture
- `scripts/review-preflight.ps1` — the same capture for PowerShell 7+ (Windows)

## Install for Codex

Copy the `liberafx-review` directory into one of these locations:

- Repository-local: `<repo>/.agents/skills/liberafx-review/`
- User-wide: `~/.agents/skills/liberafx-review/`

Then restart or refresh Codex if needed. Invoke explicitly with:

```text
$liberafx-review
Review the current HEAD using full mode. Do not modify the repository.
```

Check the current Codex documentation for the latest skill discovery and installation behavior.

## Use with other agent CLIs

If the CLI supports the Agent Skills convention, install the directory in its documented skills location. If it does not, provide `SKILL.md` as the primary instruction and make the referenced files available in the working directory. Do not assume all CLIs implement identical discovery or tool permissions.

## Safety

This skill is review-only. It prohibits repository modifications. The preflight scripts read Git metadata and repository directory names; they do not change files.

## Recommended operating model

1. Run independent review dimensions.
2. Have an adversarial reviewer challenge candidate findings.
3. Have a synthesis pass deduplicate and prioritize.
4. Human-review findings before changing code or promoting new permanent review rules.

The skill does not guarantee correctness. Review depth depends on repository access, context limits, tools, build environments, and actual execution capability.
