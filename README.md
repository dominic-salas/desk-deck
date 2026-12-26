# kekcd

A small touch display for your desk that shows what your AIs and your PC are doing. It runs on a cheap 2.8" ESP32 board, plugged into a Windows PC by USB.

![Home, the AI page and an alert](docs/images/ai.png)

- **AI:** one flag for each AI you connect: working, output ready, may need you, needs you or stopped, and "Not sure" when one at work has gone silent. Ollama, LM Studio and other LLM servers work without changing your programs, only their port. It never shows what an AI says.
- **Home:** the clock, your AIs, the PC and eight buttons on one page: your own shortcut, mute, deafen, monitors off, the music keys and Task Manager.
- **Buttons:** mute the mic, mute mic and sound together, the song that is on with previous, play or pause and next, Task Manager, a screen capture, monitors off, and a volume slider.
- **PC:** CPU, temperature, memory and GPU, with five minutes of history.
- **More:** graphics memory and temperature, loaded Ollama models, free disk space, and how long the PC has been on. A tap on a drive opens it.
- **The block at the bottom right:** green when a game would run well, yellow when a render, a local model or anything else takes too much. Tap it to see what does, and to say "It ran fine" or "It lagged" after a game, so that it learns what your PC can take.

A full-screen alert comes only when an AI is stuck without you. A short banner tells you when something stopped or a disk is filling up. Output that is ready shows quietly in that AI's row. Tap a flagged item to clear it, or "Clear all"; it comes back only for something new.

![All pages](docs/images/pages.png)

![Tap the block to see why, and correct it](docs/images/gaming.png)

Found a bug, or want something added? [Say so here](#report-a-bug-or-ask-for-something).

Everything stays on your PC. There is no account, no cloud and no Wi-Fi on the board. The `data` folder keeps your answers about games, and the name and length of each game played, so that the limits can be tuned; delete it whenever you like.

## What you need

- The Elegoo 2.8" ESP32 touch display, also sold as E32R28T (ILI9341 display, resistive touch), and a USB **data** cable.
- Windows 10 or 11, with about 3 GB free for the tools that build the board's program.
- [uv](https://docs.astral.sh/uv/), which installs the right Python by itself, and [Git](https://git-scm.com/).

## Set it up

1. Open PowerShell and install the two tools, then **open a new PowerShell window**:

   ```powershell
   winget install astral-sh.uv
   winget install Git.Git
   ```

2. Get this repository into a short path without spaces, such as `C:\kekcd`, using the green **Code** button's address:

   ```powershell
   git clone https://github.com/dominic-salas/kekcd C:\kekcd
   cd C:\kekcd
   ```

3. Install and build. The first time downloads about 2 GB and takes several minutes:

   ```powershell
   .\kekcd setup
   ```

4. Plug the board in and put the program on it:

   ```powershell
   .\kekcd flash
   ```

   If it stops at `Connecting...`, hold the board's BOOT button until it goes on. If it picks the wrong port, name it: `.\kekcd flash COM5`.

5. Start the PC program. It has no window, and starts again by itself if it crashes:

   ```powershell
   .\kekcd start
   ```

   It does not start when you sign in, unless you want that: `.\kekcd autostart on`, and `.\kekcd autostart off` to end it.

The board fills in within a few seconds.

This version is new: its tests pass and it builds, but it has not been run on a board yet. [AGENTS.md](AGENTS.md) lists what to check first.

**Touch lands beside your finger?** Hold the BOOT button for 2 seconds and tap the four crosses. **Colours look wrong?** Tap BOOT on that same screen until they look right.

**Picture upside down on your stand?** Set `flip = true` in `config.toml`, then `.\kekcd restart`.

**Update later:** `git pull`, then `.\kekcd setup`, `.\kekcd flash` and `.\kekcd restart`. The board and the PC program belong together, so update both. If you installed this as Desk deck, your folder and settings stay as they are, and `.\deck` still works.

## Connect your AIs

Open `config.toml`, which setup made for you. It has Ollama switched on already: point your chat program at `http://127.0.0.1:11435` in place of port `11434`, and the board shows when it is working and when the output is ready.

For LM Studio, llama.cpp, Claude Code or your own scripts, see [docs/AI.md](docs/AI.md). After a change:

```powershell
.\kekcd check
.\kekcd restart
```

## Keep private things off it

The display is always on, and anyone who walks past your desk can read it. That is why it shows flags and never what an AI says. The song line can show the title of a video in your browser too; `song = false` in `config.toml` hides it. If you add your own pages, leave out emails, messages, calendar details and AI text, and pick AI names that you do not mind others seeing.

## Games with strict anti-cheat

The PC program installs no driver, opens no game and never changes one, and acts only when you tap a button. To know whether a game is running, it reads Windows' own list of running programs with their file names, how much each uses, and which window is in front. If that is not a game, a tap on a button that presses keys also asks Windows whether it belongs to an administrator, since such a window drops the keys. Without Afterburner it leaves CPU temperature blank instead of reaching for a driver.

MSI Afterburner is a separate program with a driver of its own. Old versions of that driver have a [known security hole](https://nvd.nist.gov/vuln/detail/CVE-2019-16098), and some players report that anti-cheat complained about Afterburner. No official word was found from Vanguard (Valorant, League of Legends) or Ricochet (Call of Duty) either way. If you play those and don't use Afterburner already, leave it out; everything else works without it.

None of this has been tested with those games, and no one but the game's maker can promise anything.

## Make it yours

The code is meant to be changed. [AGENTS.md](AGENTS.md) tells a coding assistant how the parts fit, what has been tested and what has not, and where to add a page, a button or an AI. Open the folder in your assistant and ask for what you want.

`.\kekcd test` runs all tests and draws every screen into `firmware\screenshots`, so you can see a change before you flash it.

## If something is off

| You see | Try |
|:--|:--|
| Dashes, or a dark display | The PC program is not running or has no port: `.\kekcd check`, then `.\kekcd log`. Close any serial monitor |
| `flash` finds no port | Another cable, because some only charge. Then the [CH340 driver](https://www.wch-ic.com/downloads/CH341SER_EXE.html) |
| Temp shows `--` | Windows gives CPU temperature to no ordinary program. If you already run [MSI Afterburner](https://www.msi.com/Landing/afterburner), it is read from there. Read [Games with strict anti-cheat](#games-with-strict-anti-cheat) before you install it for this |
| GPU shows `--`, or the block stays grey | Tap the block to read why. The graphics card is read on NVIDIA only |
| The AI page is empty | `.\kekcd check` names what it found in `config.toml` |
| An AI never changes | Your program still uses the server's own port, not the `listen` port |

## Report a bug or ask for something

- [Report a bug](https://github.com/dominic-salas/kekcd/issues/new?template=bug_report.yml), or run `.\kekcd report`. That fills in your kekcd and Windows versions, and shows them to you before the page opens.
- [Ask for something new](https://github.com/dominic-salas/kekcd/issues/new?template=idea.yml), or run `.\kekcd idea`.

You need a GitHub account, and everyone can read what you post. Leave out names, passwords, keys, addresses and Wi-Fi details, and read a log before you paste it. For a security problem, use the [private form](https://github.com/dominic-salas/kekcd/security/advisories/new).

## Take it off again

Run `.\kekcd remove`, then delete the folder.

## Licence

The code is under the [MIT licence](LICENSE): use it, change it and share it, as long as the notice stays with it.

The fonts Sofia Sans and Sofia Sans Condensed are under the SIL Open Font License 1.1, included in [`firmware/tools/fonts`](firmware/tools/fonts). The icons were drawn for this project. Libraries are downloaded during setup and keep their own licences. Product names belong to their owners.

If this is useful to you, you can support my work on [Ko-fi](https://ko-fi.com/dvsalas) or [Patreon](https://www.patreon.com/dvsalas).
