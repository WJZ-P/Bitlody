# Bitlody user guide

[简体中文](USER_GUIDE.md) · [繁體中文](USER_GUIDE.zh-TW.md) · English

Shortcuts are written for Windows; on a Mac, read `Ctrl` as `⌘` and `Alt` as `⌥`. Rest the pointer on anything and the line below the menu, at the top left, tells you what you can do with it.

## The window

| Where | What |
|---|---|
| Top | Menu, transport, position, tempo, meter, key, output level and loudness |
| Left | Browser (`F8`): instruments, effects, sounds by category, samples, plug-ins, the files this song uses, favourites |
| Middle | Arrangement: ruler and markers above, track headers on the left, clips on the right |
| Bottom | Editors: piano roll (`F7`), step grid (`F6`), mixer (`F9`), devices (`Ctrl+5`), audio (`Ctrl+6`) |
| Right | AI panel (`F4`) |

Drag the gaps between panels to resize them; double-click a gap for the standard size. `Ctrl+=` and `Ctrl+-` scale the whole interface.

When you cannot find something, press `Ctrl+K` for the command palette and search in English or Chinese. `F1` lists all shortcuts.

## Your first bars

1. Press `T` to add a track, or drag an instrument from the browser into the arrangement.
2. Double-click the track to create a clip, then double-click the clip to open the piano roll.
3. Click to place notes, drag to change their length and position, right-click to delete.
4. Press `Space` to play. Drag along the top line of the ruler to set a loop.
5. Drums are quicker in the step grid: click to light a step, drag sideways for a run of them, up and down for velocity, right-click to clear.
6. Save with `Ctrl+S`. A song is one `.bitlody` file with all recordings and samples inside, so that is all you need to back up or send ([format](SONG_FORMAT.md#bitlody-song-files-bitlody)).

Every step can be undone (`Ctrl+Z`). The history button at the top lists them all; click one to go back to it.

## Arrangement

- Double-click an empty spot for a new clip, drag to select. Drag a clip to move it, hold `Alt` to copy it, drag its edges to change its length.
- The lower half of a clip's right edge makes it **loop**; the upper half changes its length.
- `Ctrl+D` repeats the selection behind itself. `Ctrl+Shift+D` repeats it as **linked clips**: change one and all of them follow.
- `Ctrl+E` splits at the playhead, `Ctrl+J` joins.
- `A` unfolds the automation lanes. Double-click adds a point, dragging the middle of a line bends it, and the pencil draws freely.
- The wheel scrolls up and down, with `Shift` sideways, with `Ctrl` it zooms. `Z` zooms to the selection; press it again to go back.
- Hold `Shift` while dragging to ignore the grid. `J` switches snapping on and off, `Alt+1` to `Alt+7` choose the grid.

## Notes

**Compare several parts.** Drag a selection around MIDI clips in the arrangement or hold `Shift` and click each clip. Double-click any selected MIDI clip to see the parts together on the same timeline. Press `Shift+F` to fit them all in the piano roll.

The pencil in the toolbar shows the active track and clip number. Outlined notes belong to this clip. Click a coloured note from another selected clip to switch without moving the view. Overlapping notes favour the active clip. Use the menu beside the pencil to choose a different clip or **Exit multi-clip view**. New notes go only to the active clip. Faint ghost notes are for reference.

**Edit voices together.** Drag a box from an empty spot with Select, or hold `Ctrl` and drag with the pencil. Drag a selected note to move the whole selection. Arrow keys move it in steps, `Alt` with up or down adjusts velocity and `Delete` removes the notes. Press `Esc` during a drag to cancel or `Ctrl+Z` afterwards to undo it in one step. Linked notes and loop copies change once. If a target is locked, nothing changes. Scripts can read `notes_by_clip` from `ui_state` and call `notes_edit_selection`.

- `K` keeps notes in the current key. `Alt+V` shows the notes of other tracks faintly.
- `Q` quantizes, `Alt+Q` opens the quantize options; `Ctrl+L` is legato, `Alt+S` strums. The context menu also has humanize, variations, arpeggios and more.
- Arrow keys move the selected notes. `Shift` with up or down moves them by an octave, `Alt` with up or down changes the velocity.
- The small lane at the bottom shows velocity, chance, pitch bend or controller data.

## Audio editing and transcription

Select recordings on the same track and press `Ctrl+J` to join them. The default crossfade overlaps touching takes by 8 ms. Right-click for options that retain the original duration or the cut. Drag the lower right edge to loop a recording. Right-click the waveform for time anchors. Local speed changes also affect pitch. See [Audio editing](AUDIO_EDITING.md#audio-editing).

Drag across part of the waveform, right-click and choose **Transcribe selection → Melody without a model**. Check and correct individual candidates before adding a MIDI track. The recording stays intact. Check harmonies, overlapping voices and slides carefully. The optional piano mode needs an approved local model and a separate runtime.

## Mixing and devices

Right-click a disarmed instrument track and choose **Freeze track** to use rendered audio in place of the live devices. Faders, pan, sends and buses stay live. Choose **Unfreeze track** to return to the original instruments. Editing the notes, devices or tempo also unfreezes the track. External sidechains are unsupported for freezing.

- Drag faders and knobs up and down, hold `Shift` for fine steps, double-click to reset. Double-click a level to type it, for example `-6` or `+=2`.
- The wheel only ever scrolls. To change a value with it, rest the pointer on the knob or fader and hold `Alt`; add `Shift` for fine steps.
- Double-click a mixer channel to open its devices; click a plug-in to open its own window. Devices work from left to right: note effects, instrument, audio effects.
- Sends: add a return track first, then set the send amount on each channel.
- Right-click any knob to reset it, type a value, show its automation, start MIDI learn, or let the AI set it.

## MIDI keyboards and recording

- Plug a keyboard in and play; you hear the selected track. Without one, press `Ctrl+T` and use the computer keyboard.
- Right-click a knob, choose “MIDI learn”, then move a knob or fader on your controller. The two are now connected.
- To record, arm the track in its header (`R`), then press `Ctrl+R`. For audio, choose the input in the track header first.
- If the delay is too long, choose ASIO (Windows) in Settings → Audio and make the buffer smaller.

## Plug-ins

In Settings → Plug-ins, choose “Look for new ones”. They then appear under “Plug-ins” in the browser. Scanning runs in its own process; plug-ins with problems are skipped and listed with the reason, and you can try them again once they are repaired. Double-click the title of a device to open the plug-in's own window.

### Browse instrument files

Search your sample folders by name. Audition a sound and double-click to load it. Replacing a different instrument requires confirmation. For Kontakt, load the sound in the matching rack first and right-click the file to link that rack. Missing favourites keep their entries with a warning.

### Choosing sounds with AI

After adding a library folder, use `library_search` with kind `instrument_file` to find files. Give `instrument_load` the target track and the absolute file path. Use SoundFont for .sf2 (bank and program default to 0), Sampler for audio, and the matching VST3 instrument for .vstpreset.

Kontakt .nki files are not VST3 presets. Load the instrument in Kontakt once, then use `preset_save` with `instrument_file` to link the **whole rack** to that path. Later `instrument_load` recalls that preset by path; undo restores the previous sound.

## AI

There are two ways, and you can use both at once:

- **The AI panel** (`F4`, or `Ctrl+I` to ask right away): choose a service the first time you open it. This can be your own key, Claude Code on this computer, or a local model with an OpenAI-compatible interface. Select clips or tracks before you ask, and the AI looks at those first.
- **Other AI tools**: copy the command from Settings → AI, or run `bitlody-cli setup claude --write`. After that, ask Claude Code, Cursor and others to change the song.

What the AI does goes through the same commands as what you do. Therefore:

- Everything it changes in one request is one undo step. You can also undo only its changes and keep your own.
- Changes it is unsure about become **proposals**: they appear half transparent in the song. Press `V` in the piano roll to compare before and after, `Tab` to accept, `Esc` to discard.
- To keep it away from a track, lock the track in the context menu of its header.
- To close the connection for other programs altogether, switch it off in Settings → AI.

Scripts work the same way: `bitlody-cli list` shows every command, `bitlody-cli describe track_add` its parameters, and `bitlody-cli call track_add --name Bass` runs it.

## Export

Press `Ctrl+Shift+E`. Export the whole song or the loop, as a mix or as stems, in WAV, FLAC or OGG. The loudness can stay as it is or be matched to the level of streaming services. Afterwards you see the loudness and the true peak.

## File → Recovery

Bitlody checks unsaved work every 20 seconds and keeps up to five recovery points. After a crash, choose an earlier revision and optionally skip external plug-ins. Save the result as a new file. Closing a window normally clears its automatic copies. **Open without plug-ins** opens a detached copy and preserves plug-in state. **Locate missing audio** checks duration, sample rate and channel count before reconnecting a recording. This change can be undone.

## When something goes wrong

- **No sound**: check the device in Settings → Audio. Also make sure that no track is soloed and the master fader is up.
- **Crackling or gaps**: make the buffer larger, or see in the status bar what is using the processor.
- **The program closed unexpectedly**: the next time you open it, it offers to restore what was saved automatically. The log is `Logs/Bitlody.log` in the settings folder; Settings → About opens it.
