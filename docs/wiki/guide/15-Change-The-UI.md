# 15. The HUD and Menus

Every screen in the kit is a **UI layout**. Double-click one in the **UI Layouts** folder to open it in the **UI** panel.

| Layout | What it is |
|---|---|
| **HUD** | The status bar, the crosshair, the weapon and the screen flashes |
| **Pause Menu** | What Esc opens, including Options, Save Game and Load Game |
| **Main Menu** | The title screen, the level picker and the skill list |
| **Death Screen** | YOU DIED |
| **Intermission** | The score between levels |
| **Victory** | The end of the game |
| **Text Screen** | Story text between levels |
| **Loading** | Shown while an exported game loads a level. You pick it in **Project Settings > Asset Loading**. |

## Using the UI panel

- **+ Add** makes an image, a text, a button or a toggle. You can also drop a texture on the canvas.
- Drag things to move them, and drag their handles to resize them. Hold **Ctrl** while dragging to ignore snapping.
- Press **F2** to rename, and **Ctrl + G** to group what is selected.
- Pick a screen size in the panel's toolbar to check how the layout looks on other screens.
- Press **Ctrl + S** to save the layout.

Pictures with a higher **Draw Order** are drawn on top, across all the layouts on the screen. Text counts too, and is above a picture with the same Draw Order.

Many things in a layout start disabled, because the game shows them later. Look for them in the **Hierarchy**.

## The HUD

Each part of the HUD watches a variable.

| Part | How it works |
|---|---|
| **Weapon View** | The weapon in hand plays its animation on this picture. Move it to move every weapon. |
| **Action View** | The same, for the kick and the grenade throw |
| **Crosshair** | A picture. Untick **Enabled** to remove it. |
| The big numbers | The `PictureNumber` script shows a variable with one picture per digit |
| **Spare Ammo Number** | What's left to load, above the ammo number. It only shows for a weapon with a **Magazine Size**. |
| **Arm 2** to **Arm 7** | Change picture when the player gets a weapon in that slot |
| **Face** | The `Face` script picks a picture from `UI/Faces` |
| Key icons | Appear when `HasRedKey` and so on become 1 |
| **Hurt Flash**, **Pickup Flash** | A full-screen colour that fades in and out |
| **Radiation Suit Tint**, **Vision Goggles Tint** | A full-screen colour while the powerup is on |
| **Screen Blood Control** | The blood on the view. See [page 18](18-Tune-The-Feel.md#screen-blood). |

**To soften the red flash,** open the **Change Component Field** dispatch on **Hurt Flash** and lower the last number of its colour. **To remove
it,** delete the entity's event.

**Third Person HUD** is a copy for the 3rd person player. It has a bigger crosshair and a **Weapon Icon**, and no **Weapon View** or
**Action View**. Keep its **Weapon Sounds (No Picture)** entity: the Super Shotgun's reload sounds play from it.

### Show a number

**As text.** Add a text, open **Show Variable** in the inspector and pick the variable. **Prefix** and **Suffix** go before and after the
number. The font `Fonts/Classic HUD` matches the kit's menus.

**As Doom-style digits.**

1. Duplicate **Health Number** and its **Health Digit** pictures.
2. Rename the pictures `Darts Digit 1`, `Darts Digit 2` and so on. 1 is the digit on the right.
3. On the `PictureNumber` script, set **Variable** to `Darts`, **Digit Name** to `Darts Digit`, and **Digit Count** to how many there
   are.

The names have to match exactly, because the script finds the pictures by name.

### Add a key icon

For the green key from [page 12](12-Inside-The-Player.md#keys):

1. Duplicate the red key icon, move it, and change its picture.
2. In its two **Condition Met** events, change `HasRedKey` to `HasGreenKey`.

## How the menus work

All the menus are built the same way.

- **Everything on a screen has the same tag,** such as `Pause Menu`, and starts disabled.
- **Everything has a Show and a Hide dispatch.** Calling **Show** on everything with the tag opens the whole screen.
- **One entity stays enabled and listens,** because disabled entities can't. On the Pause Menu it's **Pause Control**.

```
   Pause Control, when Esc is pressed:

     if MenuState is 0:   pause the game, Show the Pause Menu, set MenuState to 1
     if MenuState is 1:   resume the game, Hide the Pause Menu, set MenuState to 0
```

The Death Screen, Intermission and Victory screens set `MenuState` to 2, so Esc does nothing there.

## Add a menu button

1. Duplicate a button, such as **Resume** on the Pause Menu. The duplicate keeps its tag, its **Show** and its **Hide**.
2. Rename it, for example to **Hard Mode**, and move it.
3. Change its picture. The words are pictures in `UI/Words`, so draw your own, or use a text instead.
4. Edit its **Go** dispatches to do what you want.
5. In its **Lua Signal** event, set **Signal Name** to `Menu Pick Hard Mode`.

Step 5 is for the keyboard. A mouse click runs **Go** through the button's own event. When the player uses the arrow keys and Enter, the
**MenuCursor** script sends a signal instead: `Menu Pick` and then the button's name. The two names have to match exactly.

**If your button loads a level,** it also has to call **Hide** on its menu and run **Resume Game**. Layouts stay on the screen when the next level uses
them too, and the game would still be paused.

## Add an option

The Options menu has one option, **Gore**. To add another:

1. Duplicate its button, keeping the `Options Menu` tag.
2. Put a script for the new option on an entity that stays enabled, as **Gore Setting** does. `Scripts/UI/GoreSetting.lua` is short and
   worth copying: it changes a variable and saves the player's choice.

## Add a screen

1. Duplicate the closest layout, such as **Pause Menu**.
2. Make a new tag for it in **Project Settings > Tags**, and replace the old tag with it on everything in the layout.
3. Change the tag in every call too, and in **Menu Tag** on the **MenuCursor** script.
4. Change the key that opens it, on its control entity.
5. Add the layout to your levels in **World Settings > UI Layouts**.

## Change how messages look

Messages such as "Picked up a shotgun" aren't in a layout. Their look comes from a **message template**, in
**Project Settings > Message Templates**. Open **Default** to change the font, size, place and shadow of the kit's messages.

A template also has a colour and a time on screen, but the kit's **Show Message** dispatches set their own. Untick **Color** or
**Duration** on a dispatch to take the template's.

To give some messages their own look, such as a boss warning in the middle of the screen:

1. Click **Add Template**. It starts as a copy of **Default**.
2. Type a **Name**, such as `Warning`, and change its look.
3. Pick it in **Template** on a **Show Message** dispatch. Doors and lifts have the same choice for their locked message.

Each template has its own messages on screen, so a pickup message doesn't clear a warning. A level can use another template for all the
messages that don't pick one: set it in **World Settings > Messages**. Scripts use
[Game.MessageBox.Show](../Game.md#messagebox).

### Typewriter effect

Tick **Typewriter Effect** in a template and its text appears letter by letter. The kit's **Dialogue** template does this, and the
[NPC](05-Prefabs.md#npcs) prefab uses it. Pickup messages use **Default**, so they still appear at once.

| Setting | What it does |
|---|---|
| **Letter Delay**, **Space Delay** | The seconds each letter and each space takes. Lower is faster. |
| **Sentence Pause** | An extra wait after a word that ends in `.`, `!` or `?`. |
| **Comma Pause** | An extra wait after a word that ends in `,`, `;` or `:`. |
| **Typing Sound** | A sound played as the letters appear. Use a very short one. |
| **Volume**, **Letters per Sound**, **Pitch Variation** | How loud the sound is, how often it plays, and how much its pitch changes at random. |

The message's **Duration** starts once all of its text is there. Set **Wrap Width** as well, so long lines don't run off the screen.
To let the player skip ahead with a key, see [Typewriter effect](../Game.md#typewriter-effect).

## The save menus

Each row in the Save Game and Load Game lists has a **SaveSlot** script. **Slot** says which save it shows, and **Mode** is `save` or
`load`. **Save Control** runs the quick keys and the autosave. To turn the autosave off, untick **Autosave** on its **SaveGames** script.
[Saving and Loading](../SavingAndLoading.md#saved-games) explains the system behind them.

---

Next: [More engine features](16-More-Engine-Features.md)
