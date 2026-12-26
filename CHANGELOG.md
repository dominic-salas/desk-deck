# Changelog

## Unreleased

- The project was called Desk deck and is now kekcd. Update as before: your folder, settings and sign-in choice stay as they are, and `.\deck` still works beside `.\kekcd`.
- `.\kekcd report` and `.\kekcd idea` open a form on GitHub for a bug or a request. The first fills in your kekcd and Windows versions, and shows them before the page opens.

## 0.4.0 (2026-12-25)

Update both sides: `.\deck setup`, `.\deck flash`, then `.\deck restart`. Like the versions before it, this one has not been run on a real board yet.

- The Buttons page shows the song and artist. `song = false` under `[board]` hides them.
- The volume slider is smaller, and nothing to press is under 40 pixels.
- Two new states for an AI. "May need you" is a flag it can send when it has ended and may be asking something. "Not sure" appears by itself when an AI at work has said nothing for two hours; change that with `unsure_after_minutes`.
- On the More page, a tap on a drive opens it and a tap on a graphics card row opens Task Manager.
- Alerts and banners come in as pixels that get clear, and the gaming panel slides up. Swipes stay as they were.
- "Your turn" stands out, long names get smaller before they are cut, and a button that failed shows a cross.
- The board reads the cable in blocks instead of one byte at a time.

## 0.3.0 (2026-12-25)

Update both sides: `.\deck setup`, `.\deck flash`, then `.\deck restart`.

- Play, back and skip go straight to the player, and the board says "Failed" when nothing took them. Play turns into Pause while something plays.
- Task Manager and screen capture also work with an administrator's window in front. The shortcut button says "Failed" there, because Windows drops its keys.
- Mute also mutes the microphone that Windows uses for calls, if that is another one.
- The board is found within about 2 seconds of plugging it in.
- The PC program starts again a few seconds after a crash, and writes down where it crashed.
- Starting at sign-in is a choice of its own: `.\deck autostart on` or `off`. If you had 0.2.0 running it stays on until you turn it off.

## 0.2.0 (2026-12-24)

Update both sides: `.\deck setup`, `.\deck flash`, then `.\deck restart`.

- The block now asks whether a game would run well: it adds up what all other programs take of the graphics card, its memory, the processor and the memory. A running game no longer turns it yellow.
- Tap the block to see what takes the most, and say "It ran fine" or "It lagged" to move the limits. Undo and Reset take that back.
- The limits are in `config.toml`, under `[game]`.
- Home has eight buttons, with mute and deafen as pictures that show their state, and one that presses a shortcut of your choice.
- Room for 16 AIs, quiet ones two in a row, and a new `waiting` flag for "your turn" without an alert.
- The AI page says so when its port is taken.
- A tapped thing stays lit for a moment, and a slightly dragged tap still counts.
- The clock follows a change of time or time zone at once, and a restarted PC program leaves nothing old on the board.

## 0.1.0 (2026-12-24)

First public version.

- Five pages: AI, Home, Buttons, PC and More, with a block that shows whether the PC is free.
- Flags for up to eight AIs, from a small local input or by watching an Ollama or OpenAI-style server.
- Mute, volume, media buttons, Task Manager, screen capture and monitors off.
- PC load, temperatures, graphics memory, disks and uptime.
- Flags that clear with a tap and return only for something new.
