# Contributing

Fixes, new AI examples and reports from other boards are welcome. For a bug or a request, use `.\deck report`, `.\deck idea` or the [forms on GitHub](https://github.com/dominic-salas/desk-deck/issues/new/choose).

1. Read [AGENTS.md](AGENTS.md). It is written for coding assistants, but it is the quickest map for people too.
2. Make one change at a time, and add a test for it if it changes what the program does.
3. Run `.\deck test`. For a change to the look, open the pictures in `firmware\screenshots`.
4. In the pull request, say what you changed, and whether you ran it on a real board and which one.

Please keep two things as they are: the board never shows what an AI says, and the PC program listens on this PC only.

Leave your own `config.toml` and logs out of commits. Git ignores them already.
