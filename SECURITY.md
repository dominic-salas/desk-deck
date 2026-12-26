# Security

Please report a security problem privately: on the Security tab of this repository, choose "Report a vulnerability". Do not open a public issue for it.

Fixes go into the newest version only.

What the program is meant to guarantee:

- The AI input and the server watcher answer on 127.0.0.1 only, and refuse requests from web pages.
- What an AI says is passed through to your own program, and is never stored, logged or sent to the board.
- The program sends nothing to the internet. Setup downloads Python packages and the tools that build the board's program. `.\deck report` and `.\deck idea` open a GitHub page in your browser; the first asks before it does, and passes on only the desk deck and Windows versions.
