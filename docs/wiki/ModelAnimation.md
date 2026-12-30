# Model Animation

**Inspector name:** Model Animation · **Lua:** `entity.modelAnimation` · **Public field type:**
`ModelAnimation`

A Model Animation plays the animations inside a 3D model file on one of the entity's
[Models](Model.md): a door that swings, a fan that spins, a robot that waves. It's to a Model what a
[Flipbook](Flipbook.md) is to a Sprite, and works the same way.

Both kinds of animation work: whole parts that move, turn or grow, and characters whose skin is bent
by a skeleton (bones). Shape keys (morph targets) don't.

New to this? Start with [Add your first animation](#add-your-first-animation). If something looks wrong,
see [When it doesn't work](#when-it-doesnt-work).

## Add your first animation

You need a 3D model file with animations inside. No model yet? See
[Getting animations from Mixamo](#getting-animations-from-mixamo) or
[Exporting from Blender](#exporting-from-blender).

### 1. Make it play

1. Put the model file in your project's `Assets` folder, for example `Assets/Models/Zombie.glb`.
2. In the Asset Browser, right-click it and choose **Create Model Animation**. This makes
   `Zombie.modelanim` next to it and opens it.
3. Pick a **Clip** and press **Play** in that window to check that it moves. Then close the window.
4. Drag `Zombie.glb` from the Asset Browser into your level. This makes an entity with a
   [Model](Model.md).
5. Select the entity, press **Add Component** and pick **Model Animation**.
6. Drag `Zombie.modelanim` onto its **Animation File**, and pick the **Clip** to play.
7. Play the level. The model stands still in the editor and moves in the game.

### 2. Add a second clip

1. Press **Add Clip**. The component becomes a list, with a row for each clip.
2. Open the new row and pick its **Clip**, such as Attack. For an animation from another file, drag its
   `.modelanim` onto the row's **Animation File**.
3. For something that happens once, set **Loop** to **Once** and **Then Play** to the clip to go back
   to, such as Idle.
4. **Start With** is the clip the level starts with.

### 3. Switch between them

**Without code:** use the **Play Model Animation** dispatch and pick a clip. For example, a
**Key Press** event on the entity can play Attack. See
[Events and Dispatches](guide/09-Events-And-Dispatches.md).

**With a script** on the same entity, use the row's **Name**:

```lua
function Update()
    if Input.GetKeyDown(Key.E) then
        entity.modelAnimation:Play("Attack")
    end
end
```

With Attack set as in step 2, it plays once and goes back to Idle by itself.

### 4. Make something happen at the right moment

To play a sound when the foot lands or deal damage when the sword hits, open the `.modelanim`, drag
along the timeline to that moment and press **Add Call Here**. See [Calls](#calls).

## Getting animations

### Getting animations from Mixamo

[Mixamo](https://www.mixamo.com) has free characters and animations. It gives you one file per
animation.

1. Pick a character, then an animation.
2. Press **Download** and choose **FBX Binary** as the format.
3. For the **first** one, choose **With Skin**. This file has the character in it, and it's the one to
   drag into your level.
4. For **every other** animation of that character, choose **Without Skin**. These files hold only the
   movement, so they're much smaller.
5. Put them all in `Assets`, and give each one its own `.modelanim`: right-click it and choose **Create
   Model Animation**.
6. Drag each new `.modelanim` onto the **Add Clip** button of the character's Model Animation.

You can leave Mixamo's own **In Place** box off: the engine keeps walks in place by itself. See
[Root motion](#root-motion).

### Exporting from Blender

1. Make each animation its own **Action**, and give it a clear name. That name becomes the clip's name.
2. Choose **File > Export > glTF 2.0**.
3. Set **Format** to **glTF Binary (.glb)**, which keeps everything in one file.
4. Leave **Animation** on, with **Animation Mode** on **Actions**, so every action is exported as its
   own clip.
5. If your mesh has modifiers other than the armature, turn on **Apply Modifiers**.
6. Export into your project's `Assets` folder.

To change an animation later, export over the same file. Your clip settings and calls are kept as long
as the action keeps its name.

## How it works

### Clips

An animation inside a model file is called a **clip**. You make clips in a modelling tool such as
Blender and export them with the model. `.glb` and `.gltf` work best.

The engine can't create or change the movement. To change it, export the model again: the settings
below are kept, except for a clip that got a new name.

### Animation files (.modelanim)

A `.modelanim` file says how the clips of **one model** play. Many entities can share it. For each
clip it has:

| Setting | Default | |
|---|---|---|
| **Loop** | Loop | **Once** stops at the end. **Loop** starts over. **Ping-pong** plays forward, then backward, and repeats. |
| **Speed** | `1` | Playback rate, everywhere the clip is used. |
| **Blend Time** | `0.15` | Seconds to ease into this clip from the one before. `0` switches at once. |
| **Root Motion** | In Place | Only on models with bones. See [Root motion](#root-motion). |
| **Calls** | none | What happens at chosen moments. See [Calls](#calls). |

The entity's Model can show the same model file as the `.modelanim`, or another one with the same
bones. See [Clips from other files](#clips-from-other-files).

### Root motion

Some clips carry the body away from where it starts, such as a walk that goes forward. **Root
Motion** says what to do with that:

| | |
|---|---|
| **In Place** (default) | The model stays above its entity: sideways and forward movement is taken off, up and down stays. Use it for walks and runs that a script, a Pathfinder or a Player Controller moves. |
| **As Authored** | The model moves as it was made and leaves its entity and [Collider](Collider.md) behind. Good for a fall or a small lunge. When a looping clip starts over, the model jumps back. |

It's greyed out for a clip that already stays in place. Neither one moves the entity.

### Bones

- Each point of the skin follows at most 4 bones, the ones with the most weight.
- `.glb` works best. `.fbx` works too, but depends more on how it was exported.
- A model with bones is shown the way its skeleton rests in the file, also without a Model Animation.

### Several clips

Press **Add Clip** to turn the component into a list, such as Idle, Walk and Attack. Each row has a
**Name**, **Animation File**, **Clip**, **Loop**, **Speed** and **Then Play**, and the list has **Start With** and **Use
Priority**. Then Play is greyed out unless the clip plays **Once**. They work exactly as in a [Flipbook's list](Flipbook.md#several-flipbooks).

### Clips from other files

Sites such as Mixamo give you one file per animation. Each row of the list can take its clip from its
own `.modelanim`:

| Name | Animation File | Clip |
|---|---|---|
| Idle | `Zombie.modelanim` | Idle |
| Walk | `ZombieWalk.modelanim` | ZombieWalk |
| Dance | `Dance.modelanim` | Dance |

The entity keeps its own look, and only the movement comes from the other file. Blending, priority,
Then Play, calls and scripts work across all rows, and many entities can share one file.

- **The bones have to match by name.** Mixamo's characters match each other. If fewer than half do, the
  clip doesn't play and the inspector says so.
- Each character keeps its own bone lengths, so its shape doesn't change. On a very differently built
  character the feet can slide or float a little.
- Parts without bones, such as a robot's, are matched by their name too.
- Files with **only movement** (Mixamo's *Without Skin*) work. As a model they look like a stick figure.
- Mixamo calls every clip `mixamo.com`. The editor shows the model file's name instead, and scripts can
  use either.

To add one: put the file in your Assets, right-click it and choose **Create Model Animation**, and
drag the new `.modelanim` onto the component's **Add Clip** button. Pressing **Add Clip** instead adds
the next clip of the last row's file.

### When it runs

Animations play only in the game. In the editor the model is shown at rest. Without a clip playing
(Play On Start off, or after `Stop()`), the game shows the current clip's start.

An animation only changes how the model looks. The entity and its [Collider](Collider.md) stay where
they are.

## Calls

A call runs something at a moment of a clip: a footstep when the foot lands, damage when the sword
hits. Each one has a **function name**, **dispatches**, or both.

The function is called on every enabled script on the entity that has it, with the clip's name:

```lua
function Footstep(clipName)
    entity.audioSource:Play()
end
```

- Calls run when playback **passes** them, again on every loop. Setting `time` from a script jumps
  without running the ones in between.
- The rules for the function's name, and what each kind of dispatch call runs, are the same as for
  [flipbook frames](Flipbook.md#frame-events).
- If the clip gets shorter than a call's time, the call runs at the clip's end.

## Events and dispatches

| | |
|---|---|
| **Model Animation Finished** (event) | A clip that plays **once** got to its end, also when it goes on to its **Then Play**. Never fires for one that loops, or that's stopped or interrupted. |
| **Play Model Animation** (dispatch) | Plays a clip from the list, or the current one. Does nothing if it's already playing, unless **Restart** is on. **Force** ignores **Use Priority**. |
| **Stop Model Animation** (dispatch) | Stops and goes back to the clip's start. |

## In the editor

### Making an animation file

1. In the Asset Browser, right-click a model and choose **Create Model Animation**. Or press
   **Create Animation File** on the component. The file is made next to the model and opens.
2. Pick a clip and press **Play** to see it. Drag the preview to turn it.
3. Drag along the timeline to the moment you want and press **Add Call Here**.
4. Type a function name or add a dispatch. Drag a marker to change its time.
5. **Save** (or Ctrl+S).

Double-clicking a `.modelanim` opens it. If a clip was renamed in the model, its old settings are
shown at the top, and **Move to** gives them to another clip.

Renaming or moving a model or a `.modelanim` in the Asset Browser updates what uses it.

### The component

| Field | Lua | Default | Notes |
|---|---|---|---|
| **Animation File** | `fileName` | empty | Drag a `.modelanim` from the Asset Browser. With a list, each row has its own. |
| **Clip** | `clip` | the model's first | Which one to play. |
| **Loop** | | Same as File | How it plays on this entity. |
| **Speed** | `speed` | `1` | Playback rate. `2` is twice as fast, `0` freezes it. |
| **Model** | | First model | Which of the entity's models to move. Only shown when there are several. |
| **Play On Start** | | on | Starts playing when the level starts. A script whose `Start` calls `Play`, `Pause`, `Stop` or sets `time` decides instead. |

## When it doesn't work

| What you see | Why, and what to do |
|---|---|
| The model doesn't move in the editor | Animations only play in the game. To see one without playing, open its `.modelanim`. |
| It doesn't move in the game either | Check that **Play On Start** is on, or that something plays a clip. **Speed** `0` also freezes it. |
| "This model file has no animation clips" | It was exported without them. In Blender, leave **Animation** on. |
| "This entity's Model doesn't have the same bones" | The clip was made for another skeleton. Clips only work on models whose bones have the same names. |
| It slides or snaps back when it loops | The clip's **Root Motion** is **As Authored**. Set it to **In Place**. |
| It walks on the spot | That's normal: the animation never moves the entity. Move it with a script, a [Pathfinder](Pathfinder.md) or a [Player Controller](PlayerController.md). |
| **Then Play** is greyed out | The clip loops, so it never finishes. Set its **Loop** to **Once**. |
| The next clip never comes | Something else keeps restarting this one, such as a script calling `Play(name, true)` every frame. |
| Another clip can't interrupt it | **Use Priority** is on and the playing one is higher in the list. Move the other one up, or use `ForcePlay`. |
| The model is a stick figure | The file has only movement (*Without Skin*). Use the character's own file as the Model. |
| A face doesn't move | Shape keys (morph targets) aren't supported. |

## Scripting

| Property | Type | | Description |
|---|---|---|---|
| `isValid` | boolean | read-only | `false` if the entity or its Model Animation is gone. |
| `isPlaying` | boolean | read-only | `false` when paused, stopped, or a Once clip has finished. |
| `fileName` | string | read/write | The current clip's `.modelanim` path. Changing it goes to that file's first clip, without changing whether it plays. |
| `speed` | number | read/write | Playback rate. |
| `time` | number | read/write | Seconds into the clip. Setting it jumps there without running calls. |
| `length` | number | read-only | How long the current clip is, in seconds. |
| `current` | string | read-only | The clip's name in the list, or its own name when it isn't in the list. |
| `clip` | string | read-only | The clip's own name in the model file. |
| `currentIndex` | integer | read-only | Its place in the list, `1` = the top one. `nil` when it isn't in the list. |

| Method | Description |
|---|---|
| `Play()` | Plays the current clip, carrying on from where it is. |
| `Play(name)`, `Play(number)` | Plays a clip from the list, or any clip of the current file by its name. Does nothing if it's already playing, so it's safe to call every frame. Returns `false` if one with priority held it off. |
| `Play(name, true)` | Plays it from its start, even if it's already playing. |
| `ForcePlay(name)` | Like `Play`, but ignores priority. |
| `IsPlaying(name)` | Whether that clip is the one playing. Also takes a number. |
| `Pause()`, `Resume()` | Stops where it is, and continues from there. |
| `Stop()` | Stops and goes back to the clip's start. |

## Example

```lua
-- Scripts/Models/Door.lua
-- Entity with a Model and a Model Animation whose list has "Open" and "Close",
-- both set to play Once. Play On Start is off.
local open = false

public function Toggle()
    open = not open
    entity.modelAnimation:Play(open and "Open" or "Close")
end
```
