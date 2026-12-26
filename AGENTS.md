# Guide for coding assistants

A 2.8" ESP32 touch display on a desk, driven over USB by a small program on a Windows PC. This file is the map. Read [README.md](README.md) for setup, [docs/AI.md](docs/AI.md) for the AI flags and [PROTOCOL.md](PROTOCOL.md) for the messages. If you are taking this over, start with [Where it stands](#where-it-stands), and keep that part up to date.

## Rules that hold

1. **Never put what an AI says on the board, in the log or in a file.** Flags only. The input refuses extra fields on purpose; keep it that way. The display is always on and others can see it, so advise against emails, messages and other private content too.
2. The AI input and the server watcher listen on 127.0.0.1 only. The input refuses web pages; the watcher lets through only what the server behind it allows. Keep all of that.
3. No secrets in the code. Personal settings go in `config.toml`, which git ignores; a new setting also goes in `config.example.toml` and `pc/config.py`.
4. **Interrupt only when something is certain and needs the person.** An alert comes from an AI that reported `needs_you`, never from a guess about its text. Ready output shows in its row and nowhere else. A stop or a full disk gets a short banner. Every flag can be cleared with a tap, and only something new brings it back; an AI that still waits keeps a quiet "Waiting" row.
5. **Stay harmless to anti-cheat.** No drivers, no hooks, no overlay, and no handle opened on a game: `game_ready.py` lists programs in one call and looks closer only at Python, and `foreground.py` never asks about a game. Send keys only on a tap.
6. The two programs meet only in the protocol. Change `PROTOCOL.md`, `pc/` and `firmware/` together, then flash the board and restart the PC program.

## The old name

The project was called Desk deck until December 2026. These keep that name, because installed copies are found by it: the scheduled task "Desk deck companion", the lock `DeskDeckCompanion` that stops a second copy, the board's saved `deck` settings (touch and colours), and `deck.cmd`, which does the same as `kekcd.cmd`. Leave them. `namespace deck` in the board's code is only a name in the code.

## How the parts fit

```
your AI programs --flags--> pc/ai_status.py --+
your LLM server <--- pc/ai_proxy.py --flags---+--> pc/app.py --> pc/link.py ==USB==> board
Windows: sound, load, disks, buttons ---------+
```

| PC file (`pc/`) | What it does |
|:--|:--|
| `app.py` | Wires everything. One loop owns the link; every source runs on its own thread |
| `provider.py` | What a source must offer: `StatusProvider`, `InfoProvider`, `GameProvider` |
| `ai_status.py` | The AI page and the `/ai` input |
| `ai_proxy.py` | Watches an LLM server from in front of it |
| `pc_info.py` | The rows of the More page |
| `stats.py`, `audio.py`, `actions.py` | Load and temperature, mute and volume, the buttons |
| `media.py` | Play, back and skip through Windows' media controls, and what is on |
| `foreground.py` | Whether the window in front would get keys |
| `keep.py` | What the Windows task runs: starts `app.py`, and again if it dies |
| `flags.py` | Which flags you have cleared, also after a restart |
| `game_ready.py` | The block right of the tabs: adds up what everything but the game uses, holds it against `[game]` in `config.toml`, and learns from verdicts |
| `ollama.py` | Counts the models that a local Ollama has loaded |
| `config.py` | Reads and checks `config.toml` |

| Board file (`firmware/`) | What it does |
|:--|:--|
| `lib/core/src/` | Everything that is not hardware. Plain C++17, so it also runs on the PC for tests and pictures |
| `.../app.cpp` | State, touches, what a tap means, alerts and banners |
| `.../ui.cpp` | Draws each page. `layout.h` and `namespace geo` in `app.h` hold the sizes |
| `.../protocol.cpp`, `model.h` | Messages and the data they fill |
| `.../tracker.cpp`, `motion.cpp` | Turns raw touches into taps, swipes and scrolls |
| `src/` | The board itself: `main.cpp`, display, touch, sound, messages out (`outbox.h`), pins in `board.h` |
| `tools/gen_assets.py` | Makes `assets.cpp` from the fonts and the icon paths. Never edit that file |
| `tools/render.cpp` | Draws every screen into `firmware/screenshots` |

## Build, test, flash

```powershell
.\kekcd setup      # once
.\kekcd test       # both sets of tests, and a picture of every screen
.\kekcd flash      # puts the program on the board; a running PC program is stopped and started again
.\kekcd restart    # after a change in pc/ or config.toml
.\kekcd log        # what went wrong
.\kekcd report     # opens the bug form; fills in versions only, keep it that way
```

Single parts: in `pc`, `.venv\Scripts\python -m pytest tests\test_app.py`, `.venv\Scripts\mypy` and `.venv\Scripts\ruff check .`. In `firmware`, `.venv\Scripts\python tools\host.py test` or `render`. The tests need no board and touch no sound, buttons or port.

**After any change to the look, run the render and open the pictures.** That is quicker than flashing, and it shows text that does not fit.

## Common changes

**An AI.** Usually only a block in `config.toml`; see [docs/AI.md](docs/AI.md).

**A row on the More page.** Add a method like `_uptime_row` to `pc/pc_info.py` and list it in `_rows()`. For a tap that opens something, add its label to `_target()`. The board needs no change.

**What a button does.** Change its `case` in `Actions.perform()`, `pc/actions.py`. Its words and icon are in `Ui::buttons()`, `ui.cpp`.

**A new button.** Add it to `Button` and `kButtons` in `model.h` and to `kButtonKeys` in `protocol.cpp`. Its place is its position in `kKeys` or, on Home, `kHomeKeys` (`app.cpp`) and in `geo::keyRect()` or `homeRect()` (`app.h`); its words and icon are in `Ui::buttons()`, in the same order as `kKeys`, and so is its name in `nameOf()`. Handle its key in `actions.py` and list it in `PROTOCOL.md`. Both pages are full at eight, so replacing one is much easier.

**A new page.** Add it to `Page` and `kPages` in `model.h`, its key to `pageOf()` in `protocol.cpp`, a draw function and a tab name and icon in `ui.cpp`, and its height and taps in `app.cpp`. Five tabs of `kTabW` pixels leave 40 for the block, so make `kTabW` 48 for six, or replace a page. If it needs data, add a message in `PROTOCOL.md`, `protocol.cpp`, `app.cpp` and `pc/app.py`.

**An icon.** Add a path on a 24 by 24 grid to `ICONS` in `tools/gen_assets.py`. For one the PC can name, also add it to `InfoIcon` and `kInfoIconKeys` in `model.h`, `infoIcon()` in `ui.cpp` and `ICONS` in `pc/config.py`, in the same order.

**Colours.** At the top of `firmware/lib/core/src/ui.h`. Red is kept for "needs you".

## Where it stands

Version 0.4.0, December 2026. Everything in the README is built.

**Tested**

- The board's code runs on the PC: 130 tests with simulated touches and messages, and a picture of every screen, each one looked at.
- The PC program: tests for every part, and one that runs the whole program against a pretend board with a real AI input and a pretend LLM server.
- Both board programs, `E32R28T` and `CYD`, build.
- Graphics memory and temperature were read from a real NVIDIA card.
- Starting, stopping, sign-in on and off, and the restart after a crash ran on Windows 11 with a small program in place of `app.py`.
- The gaming rule ran on a real Windows 11 PC with an NVIDIA card, and turned yellow while a build used the processor.

**Not tested**

- **This version has never run on a real board.** The version it was made from runs on an E32R28T, with the same display, touch and pin settings, but expect small surprises.
- The `CYD` build has never been on a board either.
- `outbox.h`, which sends the board's messages slowly enough that the USB chip loses none, has only been built here.
- Ollama, LM Studio, llama.cpp and Claude Code have not been connected for real; the tests imitate their traffic.
- `.\kekcd flash` and the whole setup have not been run from a fresh download, and nothing has been tried on Windows 10.
- The limits in `[game]` are estimates. Nobody has played a game against them yet; the verdicts are there to correct them.
- The media buttons: whether something plays was read from Windows for real, but no real player was paused or skipped, and no real title was shown.
- Opening a drive or Task Manager from the More page, and an AI that goes silent for two hours, outside the tests.
- A second microphone for calls, and an administrator's window in front.
- Games with Vanguard, Ricochet or other strict anti-cheat. The code gives them no reason to complain, but nobody has tried.
- PCs without an NVIDIA card: the readings should show `--` and the block should stay grey.

**Next steps**

1. Flash a board, hold BOOT for 2 s and calibrate. Then try every button, a swipe each way, and an unplug and replug.
2. Leave it running for an hour, then look for damaged messages in `.\kekcd log`.
3. Connect one AI as in `docs/AI.md`, and check working, ready, needs you, and that a tap clears it.
4. Move what works from "Not tested" to "Tested".

Ideas after that: graphics readings for AMD and Intel cards, and a page of your own choice.

## Quirks of the board

- It is the Elegoo 2.8" ESP32 display, also sold as E32R28T: ESP32, ILI9341 display, XPT2046 resistive touch. The build target is `E32R28T`. `CYD` is the older ESP32-2432S028R with other LED and amplifier pins; it compiles but has not been run.
- Resistive touch feels pressure and gives wild readings as the finger lands and lifts. `tracker.cpp` drops those. Don't act on raw points.
- Touch readings come as 16-bit words and are shifted right by 4 for 12 bits.
- The display and the touch chip are on separate buses, so both can run at once.
- The display runs at 40 MHz. At 80 MHz some panels show wrong pixels.
- Hold BOOT for 2 s to calibrate touch. A tap on BOOT there changes the colour mode, for panels with swapped or inverted colours. The board remembers both.
- The amplifier is on while GPIO 4 is low, and the LED is lit by a low pin.
- The USB chip is a CH340 (1A86). Two programs cannot share the port, so stop the PC program before using a serial monitor.
- The PC program has no window. It runs as the scheduled task "Desk deck companion", and `pc/keep.py` starts it again if it dies, which `data\restarts.log` records. `data\crash.log` says where it was.
