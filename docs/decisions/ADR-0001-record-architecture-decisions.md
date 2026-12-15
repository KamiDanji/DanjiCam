# ADR-0001: Record architecture decisions
- Status: Accepted (2026-12-15)
- Date: 2026-12-15

## Context
Several contributors work on the project: the lead engineer (Claude) and Antigravity (UI/VFX). Significant choices must be traceable to the requirements in `PRD.md`.

## Decision
Record every significant technical decision as an ADR in `docs/decisions/`. Each one covers context, decision, alternatives considered, consequences, and the PRD requirement IDs it serves. Changes to `include/danji/**` interfaces need an ADR or an update to the matching `docs/api/` page.

## Consequences
There is a small writing overhead, and decisions become reviewable in pull requests.
