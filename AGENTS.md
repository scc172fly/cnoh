# cNoH development

- This directory is the maintained cNoH project. Make source changes here.
- Keep the sibling ../noh directory unchanged; it is the original upstream reference.
- The default Windows toolchain is under .local/tools/ and its dependency cache is under .local/cache/.
- Engine source, game data, Beatopia data and supplied SDK files belong to this one repository. They are not submodules.
- Keep generated builds, caches and validation reports under .local/ and out of Git.
- Build on this Windows workspace with scripts/windows/build.ps1 or Build-cNoH.cmd.
- Run native bot validation through scripts/validation/; use its private profiles and port. Preserve unrelated running games.
