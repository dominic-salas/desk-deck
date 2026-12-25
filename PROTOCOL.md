# Link between the PC and the board

USB serial, 115200 baud, UTF-8. One JSON object a line, ended by `\n`, at most 2048 bytes. Unknown keys and unknown types are ignored, and a line that is not valid JSON is dropped. The board may print boot noise before its first message.

The PC side is `pc/link.py` and `pc/app.py`; the board side is `firmware/lib/core/src/protocol.cpp`. Change both together, and this file with them.

## PC to board

| Message | When |
|:--|:--|
| `{"t":"hi","v":1}` | On connect, then every 2 s until `hello` arrives |
| `{"t":"time","epoch":1798156800,"off":-300}` | After every `hello`, then every 60 s. UTC seconds, and local minutes from UTC |
| `{"t":"stats","cpu":23,"temp":61,"ram":58,"gpu":41}` | Every second. Whole numbers, `null` if unknown |
| `{"t":"audio","mic":false,"all":false,"vol":64}` | On every change. `true` is muted, `null` unknown. `vol` is 0 to 100 |
| `{"t":"media","on":true,"title":"Song","artist":"Someone"}` | On every change, and after `hello` if there is anything to say. `on`: something plays, so Play would pause it. `title` and `artist`, up to 60 characters each, are left out when nothing is on or `config.toml` hides them |
| `{"t":"ai","n":2,"s":[["ai0","Local model","work",12,"model",false]]}` | On every change. `n` is the total, `s` up to 16 rows: id, name, state, whole minutes in that state or `null`, icon, whether a tap opens something on the PC, and `1` if you have already dealt with a `need`, so it is shown quietly. States: `need`, `wait`, `fail`, `maybe` (may need you), `work`, `done`, `odd` (not sure), `idle`. `lost`, up to 60 characters, says why no AI can report, and is left out while they can |
| `{"t":"alert","id":"q1","name":"Coding agent","opens":true}` | Once for each time an AI starts to need you. The id is the alert's own, not the row's |
| `{"t":"clear","id":"q1"}` | When that is over, or you dealt with it |
| `{"t":"info","s":[["C: free","112 GB of 465 GB",0,"disk"]]}` | The More page, on every change. Up to 12 rows: label, value, 1 if worth a look and not yet cleared, icon, and `true` if a tap opens something on the PC |
| `{"t":"note","name":"Disk nearly full","line":"C: has 8 GB left","icon":"disk","go":"more","warn":true}` | A banner for a few seconds. `go` is the page a tap opens: `ai`, `home`, `buttons`, `pc`, `more`. `warn` makes it amber, `hot` adds a tone. Output that is ready gets no banner |
| `{"t":"game","s":"busy","why":"Blender is using 60% of your graphics card.","use":[300,115,40,20],"last":"Deadlock","tuned":true}` | The block to the right of the tabs, on every change: `free`, `busy` or `unknown`. The rest is for the panel behind it: `use` is what other programs take of the graphics card, graphics memory, processor and memory, in percent of the limit or `null`; `last` is the game a verdict would be about, or empty; `tuned` is true if verdicts have moved the limits |
| `{"t":"fit","line":"Good, that fits. The limits stay as they are.","undo":false}` | The answer to a verdict, and whether it can be undone |
| `{"t":"did","k":"task","ok":true}` | The answer to every `btn`. `ok` is true only if it worked, as far as Windows tells |
| `{"t":"flip","on":true}` | After `hello`, if set in `config.toml`. Turns picture and touch by 180 degrees; the board remembers it |
| `{"t":"trace","on":true}` | Only with `app.py --trace`: the board then sends a `touch` line for each finished touch |

Lengths: id 8, name 24, `line` of a note 40 and of a `fit` 80, `why` 80, `last` 28, info label 18, info value 20 characters. Text is printable ASCII plus the degree sign; anything else becomes `?`.

Icons: `printer`, `globe`, `app`, `model`, `disk`, `server`, `film`, `warning`, `backup`, `cube`, `ai`, `temp`, `check`, `stop`, `clock`, `gpu`.

## Board to PC

| Message | When |
|:--|:--|
| `{"t":"hello","v":1,"fw":"0.4.0","panel":"ili9341"}` | At boot and in answer to `hi` |
| `{"t":"btn","k":"mic"}` | A button: `mic`, `all`, `back`, `play`, `skip`, `task`, `snip`, `screens`, `hotkey`. `back` and `skip` are the previous and next track |
| `{"t":"vol","v":64}` | While the volume slider moves, then once with `"end":true` |
| `{"t":"fit","v":"lag"}` | A tap in the panel: `fine`, `lag`, `undo` or `reset` |
| `{"t":"open","id":"ai0"}` | A row, a card or an alert was tapped |
| `{"t":"later","id":"q1"}` | "Later" on an alert |
| `{"t":"clear","p":"ai","k":"ai0"}` | "Clear" on an AI card. `p` is `more` for a row of the More page, and `k` its label. "Clear all" sends one for each row |
| `{"t":"page","k":"C: free"}` | A row of the More page that opens something was tapped. `k` is its label. The PC opens only what it offered itself |
| `{"t":"ack","id":"q1"}` | After every `alert` |
| `{"t":"up"}` | Every 5 s |

## Rules

- What an AI says is never sent. There is no field for it, and none should be added: a desk is a public place.
- The PC finds the board by its USB ID (1A86, 10C4 or 303A) and then waits for a `hello`. It opens the port with DTR and RTS off, so that connecting does not reset the board.
- After every `hello` the PC sends the whole state again, so a board that was reset recovers by itself. On `hi` the board drops its alerts, and the PC sends the open ones again, except those put off with Later.
- Opening, clearing or putting off something marks it as dealt with, and the PC remembers that, also after a restart. Only something new brings the flag back.
- An alert that is not acknowledged within 1 s is sent again, up to 3 times.
- A mute tile changes only when an `audio` message says so, never on the tap alone.
- After 5 s without the PC the board shows dashes instead of old values. After 30 s it turns its light off, until the next message.
- After 15 s without the board the PC closes the port and connects again.
- The LED shows only an alert, in red, and never flashes more than 3 times in a second.
