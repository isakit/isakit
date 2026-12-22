Keep code and comments minimal.

Follow the LLVM style for comments. Place comments on a separate line (before)
from code for non-assembly files.

Comments describe the current state of the code in plain, professional
language. Do not use informal terms and do not refer to history, future plans,
or what the code does not do yet. Prefer removing a comment to keeping one that
restates what the code makes clear. Use natural prose. Avoid lists of examples
if they are unnecessary (especially multiple examples), or cliche grammatical
structures. Do not use semicolons or unicode symbols in comments.

After a significant implementation, ask the user whether to begin review rounds
before making a commit. This will involve first writing a PATCH-<title>.md file
that describes the change, and then spawning a review subagent to review the
change, applying the fixes the subagent recommends after verifying them. After
each round you should decide if another round is necessary, and confirm with
the user on whether to run another round.

Commits should be title-only with no body, and no longer than 50 characters, and
should use `[component]` to mark the component they are modifying.

Don't push commits to origin unless requested by the user.

Commits should go directly to master unless working in a worktree.

User-facing text (readme) should be written by a human. Internal documentation
and comments can be written by AI.

See `docs/ai` for documentation about the project.
