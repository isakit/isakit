Keep code and comments minimal. Comments should only describe the current code,
never changes between iterations or steps in a plan.

Do not use semicolons or unicode symbols in comments.

Follow the LLVM style for comments.

Place comments on a separate line (before) from code for non-assembly files.

Comments describe the current state of the code in plain, professional
language. Do not use informal terms and do not refer to history, future plans,
or what the code does not do yet. Prefer removing a comment to keeping one that
restates what the code makes clear. Use natural prose. Avoid lists of examples
if they are unnecessary (especially multiple examples), or cliche grammatical
structures.

After a significant implementation, ask the user whether to begin a review
loop. This will involve first writing a PATCH-<title>.md file that describes
the change, and then spawning a review subagent to review the change, applying
the fixes the subagent recommends after verifying them, and then doing that in
a loop with new subagents until the reviewer reports no more issues with the
code.

Commits should be title-only with no body, and no longer than 50 characters, and
should use `[component]` to mark the component they are modifying.

Don't push commits to origin unless requested by the user.

Commits should go directly to master unless otherwise directed.

User-facing text (readme) should be written by a human. Internal documentation
and comments can be written by AI.
