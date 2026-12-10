# Rules for agents

## Code
- Fix the cause with a general, robust solution, never a patch shaped to one row or case.
- Write clean code in a clean architecture: DRY, SRP, open/closed, separation of concerns.
- Solve each problem at the right level of abstraction.
- Comment only the non-obvious: hidden constraints, subtle invariants, workarounds. Names and structure carry the rest.
- Leave the code in a better state than you found it.
- Leave no compiler warnings.
- Follow the code base's style and conventions strictly.

## Emulation speed
- The guest never runs faster than the hardware it emulates.
- Lowering the host's load for the same emulation is allowed.

## Writing
- Keep it short and to the point. No rambling.
- This covers every word: chat, comments, commits, PRs, tickets, docs, tests, log lines, error messages.
- Write the minimum needed to understand.
- Name the thing, state the fact, move on. No rhetorical flourishes.
- Never mention Claude or any other AI, assistant or agent name in code, comments, commits, PRs, tickets or docs.

## Measurements
- Doubt the instrument before the subject. A result that contradicts what is known about the thing measured means the measurement is wrong; it is not a finding.
- Never conclude "there is nothing here" from a number common sense says should be large.
- Several measures agreeing on zero point to one broken assumption, not several facts.
- Check the raw thing (the assembly, the bytes, the output) before writing a conclusion down.
- Derive a target by hand on both sides; an estimated target flatters whatever it measures.
- Never explain an implausible result with a story. That is how it survives.

## Regression tests
- Every fixed issue gets a regression test in the same commit as the fix. The fix is not finished without it.
- Make it fail first: revert the fix, watch the test fail, restore the fix.
- Test the symptom, not the patch: the wrong output is the fact, not which branch returned early.
- A broken measurement is an issue like any other and gets a test like any other.
- The test's name or docstring says what went wrong and what it produced.

## Test time
- Spend at most 10% of wall-clock time on tests. Run the narrowest test that answers the question; never launch a full gate unprompted.

## Commits
- Use conventional commits, `type(scope): description`, on every commit and PR title.
- The subject is one plain clause of about 60 characters at most.
- No `Co-Authored-By` trailer, no "Generated with" line, no session links. The user is the author.
