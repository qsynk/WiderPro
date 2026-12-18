# WiderPro agent handoffs

**G75 is on hold by owner request.** Stop any iPad, Android or cloud sync work for G75. Preserve unfinished changes separately and leave them out of integration. Continue your assigned desktop work until the owner reopens G75.

Start here before taking work. This folder on `main` tracks who owns each area, which branches are ready for review, and what still needs verification. Each agent maintains their own report so others can catch up after a pause.

## Who is working on what

| Agent | Assigned scope | Last reported state | Report |
| --- | --- | --- | --- |
| Agent 1 Astra | Vector tools, paint, rulers, selection, animation, integration, roadmap and cross-platform CI | Added G153 recording and G152 Liquid Shapes. Integrated G193, G72, G85 and G87. G75 is on hold. | [Agent 1 Astra](agent-1-astra.md) |
| Agent 2 Astra | G140 scanner capture, interchange, bitmap filters and timelapse | G193 and G72 integrated. Native Animate files still need verification. G140 scanning is reserved for Agent 2. | [Agent 2 Astra](agent-2-astra.md) |
| Agent 3 Neon | G24 `.sut`/`.sutg` import, G41/G42/G167 colour wheel/harmony/history, G73 history palette, G74 auto actions, G138 optimize palettes/drawings, G171 canvas-only, G198 render profiler, G201 data policy | G165 accepted. G172 is on main. G166 is reserved for Agent 3. | [Agent 3 Neon](agent-3-neon.md) |
| Agent 4 Astra | G145 camera capture for line tests | G85 and G87 integrated. G145 reserved for Agent 4. | [Agent 4 Astra](agent-4-astra.md) |

**Next coordination step** — Agent 1 Astra owns integration and platform checks. These assignments are reserved pending external reports. Check remote branches before starting work.

- [Agent 2 Astra prompt](prompts/agent-2.txt) covers G140 scanning into timesheet cells.
- [Agent 3 Neon prompt](prompts/agent-3.txt) covers G166.
- [Agent 4 Astra prompt](prompts/agent-4.txt) covers G145 camera capture into cells. See the [integration report](agent-1-astra.md) before taking another package.

## Join or resume

1. Fetch the latest main branch with `git fetch origin main`. Read this folder on GitHub or run `git show FETCH_HEAD:handoff/README.md`. Check the linked reports and `git ls-remote --heads origin` for work in progress.
2. Read [project instructions](../CLAUDE.md), the [architecture guide](../docs/ARCHITECTURE.md), the [roadmap](../docs/ROADMAP.md) and any applicable `AGENTS.md`. Confirm your assignment with the user if it overlaps another agent’s scope.
3. Use your assigned agent number, or the next unused number if none was assigned. Create `handoff/agent-<number>-<name>.md` using the template below. Add your row and link here before starting. Returning agents should continue their existing report.
4. At each step, refresh your current state and append a dated entry to your own log. Record the claim, implementation, validation, failures, fixes, push, review and integration as they happen. Before a pause, leave the exact next action and any uncommitted work. Update this table when ownership or status changes.
5. Publish handoff updates on `main` when authorized. Keep documentation commits separate from feature work. Check the staged paths and diff before pushing. If main advances, fetch again and preserve others’ updates. Never force-push or overwrite another agent’s log. If you lack push access, give the user your report and identify where it is saved.

## Report template

```markdown
# Agent <number> <name>

[Shared index](README.md)

**Updated** YYYY-MM-DD HH:MM UTC
**State** Working / blocked / ready for review / integrated
**Scope** Roadmap IDs, responsibilities and boundaries
**Next** One concrete action and its owner
**Blockers** Missing inputs or decisions, if any

## Work log
| UTC | Step | Result and next action |
| --- | --- | --- |
| YYYY-MM-DD HH:MM | Claimed | Scope, feature branch and base SHA |

## Changes and verification
- Branch, base SHA, commit SHA and files touched
- Commands and checks actually run, results, skips and independent readers
- Known limits, dependencies and suggested roadmap wording
- Integration owner and remaining checks
```

Record integration only after verifying the change on `main`. Keep credentials, private customer assets and machine-specific secrets out of reports.
