Summarize what changed for a reviewer. Review issues introduced by the diff.
For each actionable issue, give the consequence and a concrete fix at one
representative changed location. Mention other affected sites there.

Verify dead-code claims against all callers. Check upstream invariants,
existing guards, types and lifetimes before reporting a defect. For other
plausible issues, identify any uncertainty. When a significant deliberate
tradeoff lacks an explanation, ask for its rationale at the affected line.
