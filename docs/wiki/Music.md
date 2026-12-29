# Music

Each level has a music playlist, which is set in **World Settings > Music** and plays automatically. Scripts can start, stop and switch
tracks with the `Music` table.

```lua
Music.SwitchToIndex(2)   -- the second track in the list
Music.SetVolume(0.5)
```

## In the editor

Press **+ Add Track** and drag a sound from the Asset Browser onto the new row. Tracks can be `.wav`, `.mp3`, `.ogg`, `.flac`,
`.mid` or `.midi`.

| Setting | What it does |
|---|---|
| **Play on Start** | Starts the music when the level starts. Off: it waits for `Music.Start` or a **Music** dispatch. |
| **When a Track Ends** | **Loop** goes on to the next track, and back to the first after the last. **Ping-pong** goes forward, then back. **Shuffle** plays every track once in a random order, then makes a new order. **Once** plays the list once and stops. |
| **Volume** | `1` is as loud as the files are, `0` is silent. |
| **Fade** | Seconds it takes to fade when switching tracks or stopping. `0` cuts straight away. A track ending by itself doesn't fade. |
| **Gap** | Seconds of silence between two tracks. |

The music keeps playing through [`Game.LoadLevel`](Game.md#loadlevel) when the next level has the same list, so several
levels can share one soundtrack without it starting over.

The **Music** dispatch does the same things as the functions below, with no script.

## Functions

| Function | |
|---|---|
| `Music.Start()` | Carries on a paused track. Otherwise plays from the first one (with Shuffle, in a new order). Does nothing if music is already playing. |
| `Music.Stop()` | Stops, fading out if the level has a fade. The next `Start` begins at the first track. |
| `Music.Pause()` | Holds the track where it is. `Start` carries on from there. |
| `Music.SwitchToIndex(index)` | Plays the track at this place in the list, `1` = the first. Raises an error if there's no such track. |
| `Music.SetVolume(volume)` | `1` is as loud as the files are, `0` is silent. |

## Example

A volume setting the player can change, kept for the next time they play:

```lua
-- Scripts/UI/MusicVolume.lua (any entity)
public Key louderKey = Key.Equals
public Key quieterKey = Key.Minus

local volume = 1.0

local function Set(value)
    volume = mathT.Clamp01(value)
    Music.SetVolume(volume)
    Saving.SaveNumber("options", "music", volume)
end

function Start()
    volume = Saving.LoadNumber("options", "music", 1.0)
    Music.SetVolume(volume)
end

function Update()
    if Input.GetKeyDown(louderKey) then Set(volume + 0.1) end
    if Input.GetKeyDown(quieterKey) then Set(volume - 0.1) end
end
```

For a boss fight that changes the track, see [Audio examples](../scripts/15_audio.md#switch-the-levels-music). For sounds
that play once, see [Audio](Audio.md).
