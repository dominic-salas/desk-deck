# Connecting an AI

The board shows one flag for each AI: working, output ready, may need you, waiting, needs you or stopped. It never shows what an AI says, and there is no field to send it, because the display is always on and anyone can walk up to a desk.

First give the AI a block in `config.toml`, with an `id` and the `name` you want to see. Then pick the way that fits.

| You use | Way in | What you change |
|:--|:--|:--|
| Ollama, LM Studio, llama.cpp or another LLM server | [Watch the server](#watch-an-llm-server) | The port your chat program connects to |
| Claude Code | [Hooks](#claude-code) | Its settings file |
| Your own scripts or agents | [Report a flag](#report-a-flag) | One request at the start and one at the end |

## Watch an LLM server

```toml
[[ai.source]]
id = "ollama"
name = "Local model"
icon = "model"
server = "http://127.0.0.1:11434"
listen = 11435
```

Run `.\kekcd restart`, then point your programs at the `listen` port in place of the server's own:

| Server | It listens on | Programs then use |
|:--|:--|:--|
| Ollama | `http://127.0.0.1:11434` | `http://127.0.0.1:11435` |
| Ollama, OpenAI style | `http://127.0.0.1:11434/v1` | `http://127.0.0.1:11435/v1` |
| LM Studio | `http://127.0.0.1:1234/v1` | the port you chose, such as `http://127.0.0.1:1235/v1` |
| llama.cpp (`llama-server`) | `http://127.0.0.1:8080/v1` | the port you chose, such as `http://127.0.0.1:8081/v1` |

For the `ollama` command itself, run `$env:OLLAMA_HOST = "127.0.0.1:11435"` in the PowerShell window you use it in. Don't set it for the Ollama server, which would then try to take that port.

What goes through is passed on unchanged and is never read, kept or logged. The flags come from the traffic alone:

- **Working** from the moment a request to write something arrives.
- **Output ready** once the whole answer has been sent and no new request came for `settle_seconds`. An agent that makes many calls in a row therefore gives one flag at the end.
- **Stopped** when the server answers with an error, breaks off or is not there.
- **No flag** when you press stop in your chat program.

Lists, downloads and embeddings raise nothing. A web page can use this port only as far as the server itself allows it, and only programs on this PC can reach it, so a chat program in Docker or on another computer has to keep using the server's own port.

## Report a flag

Give the AI a block in `config.toml` with only an `id` and a `name`, here `id = "agent"`, and run `.\kekcd restart`. Then send a POST to `http://127.0.0.1:8765/ai` with exactly these two fields:

```json
{"id": "agent", "state": "working"}
```

| State | On the board | Use it when |
|:--|:--|:--|
| `working` | A moving white bar | A job starts |
| `ready` | A green bar and "Ready" in its row. No banner, no sound | The output is complete |
| `needs_you` | A red screen, a sound and a red flash, until you open, clear or put it off. Then a quiet "Waiting" row | It waits for an answer or a permission |
| `may_need_you` | A low white bar and "May need you" in its row. No alert, no sound | It has ended, and may be asking something |
| `waiting` | A white bar and "Your turn" in its row. No alert, no sound | It is your turn, but nothing is stuck |
| `stopped` | An amber bar and a banner | It failed |
| `idle` | A row under "Quiet" | Nothing is going on, or you cancelled it |

PowerShell:

```powershell
Invoke-RestMethod http://127.0.0.1:8765/ai -Method Post -ContentType application/json -Body '{"id":"agent","state":"ready"}'
```

Python: copy [`examples/report.py`](../examples/report.py) next to your program and wrap the job in `with job("agent"):`.

Good to know:

- Saying the same state twice changes nothing on the board, so send `working` before each new `ready`.
- An AI at work that says nothing for two hours shows as "Not sure", because it may have ended without saying so. During a longer job, send `working` again now and then, or change `unsure_after_minutes` in `config.toml`; 0 switches this off. A watched server never shows it.
- Send `needs_you` only for a real question, such as a permission prompt. Nothing here guesses it from text, and the server watcher never raises it.
- A tap on a row or an alert opens the AI's `url`, if you gave it one. It also puts down a flag that is ready, stopped, "May need you" or "Not sure". An AI that needs you keeps its "Waiting" row until it reports something else, and asks again only when it sends another state and then `needs_you`.
- If the port is taken by another program, the AI page says so.
- `GET /ai` lists the states. It is a quick way to see that the program is running.

| Answer | Meaning |
|:--|:--|
| 200 | Taken |
| 400 | Not JSON, an unknown state, or more than the two fields. Text is refused on purpose |
| 403 | It came from a web page, or under another host name |
| 404 | The id is not in `config.toml`, or the address is not `/ai` |
| 413, 415 | Too long, or without `Content-Type: application/json` |

## Claude Code

Add this to `config.toml`:

```toml
[[ai.source]]
id = "claude"
name = "Claude"
```

Run `.\kekcd restart`. Then merge the `hooks` part of [`examples/claude-code-hooks.json`](../examples/claude-code-hooks.json) into `%USERPROFILE%\.claude\settings.json`, and start a new session. Each hook sends one fixed flag with `curl.exe`, which comes with Windows. Nothing from the conversation is sent.

- Several sessions at once share the one flag, so the last one to report wins. For separate rows, put hooks with another id in a project's own `.claude\settings.json`.
- In a terminal, Claude Code sends the "needs you" notice only when you seem to be away from it.
- `Interrupt` needs Claude Code 2.1.335 or later. Leave that part out on an older version.
