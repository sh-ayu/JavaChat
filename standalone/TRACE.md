# Windows standalone chat diagnostics

Create an empty `trace.enabled` next to the standalone DLL before launch.
Remove it before the next launch to disable capture. The loader writes
`trace-<pid>.log` for the first 15 minutes. Keep this file local. It contains
timings, message types, input byte counts and slash state, never message text.
The foreground Tab sample is only collected while the chat hook reports open.
Short presses may fall between samples.

Each row has elapsed microseconds, thread ID, event and three numeric fields.
Unused fields are zero. A lost row indicates queue overflow.

- send, send.return, cancel.return, receive, message (type, readable), drain
  (type, queue age in ms), flush measure successive stages. No message IDs
  are captured. Reproduce with one isolated message at a time.
- tick reports Tab down, dirty flags and controller slash state. ui.tab and
  ui.result mark the native forward callback and its return flags. Reverse
  completion is left entirely to the game.
- Render decisions report cleanup sequence, chat open and line count.
  The next row gives input byte count (-1 unseen, -2 unreadable), slash flag
  and number of text draws classified as suggestion rows. These are heuristic
  classifications. A cleanup is per scene, not necessarily a display frame.
  Repeated identical decisions are sampled once per second. flush means a
  draw was submitted, not that pixels reached the display.
- popup records received rows, visible rows and width in UI units. tab.append
  records input byte length, suffix length and the number of characters posted
  to Minecraft. Check the next rendered input length to verify acceptance.
- hint.hidden reports suppressed Bedrock hint labels with the input byte count.
- Only received messages enter history. world.reset clears the display and
  stored messages when the game disconnects or replaces GuiData.
