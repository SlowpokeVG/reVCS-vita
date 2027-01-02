# GTA: Vice City Stories on the PS Vita, at 60

**reVCS-vita 1.0.6** is a native port. No PSP emulator and no PS2 emulator: the game's own code, taken apart into C++ by [Polarrrris/reVCS](https://github.com/Polarrrris/reVCS),
compiled for the Vita's processor and drawing through its own graphics chip. All of Vice City, 960 × 544, a pixel for each pixel of the screen, with the lighting, the glow and the rain of the PS2 version.

*[По-русски](https://github.com/SlowpokeVG/reVCS-vita/blob/trace/vita/release/NOTES.ru.md)*

| ![Along the beach](https://raw.githubusercontent.com/SlowpokeVG/reVCS-vita/trace/vita/release/beach.jpg) | ![Evening at the fair](https://raw.githubusercontent.com/SlowpokeVG/reVCS-vita/trace/vita/release/sunset.jpg) |
|---|---|
| ![Explosions at night](https://raw.githubusercontent.com/SlowpokeVG/reVCS-vita/trace/vita/release/night.jpg) | ![Night and rain](https://raw.githubusercontent.com/SlowpokeVG/reVCS-vita/trace/vita/release/rain.jpg) |

*960 × 544, taken with the PC build of the same source and the settings of the Vita.*

## New in 1.0.6

* **Boats cost the graphics chip much less.** Near one the game dropped to about 55: to keep the sea out of the hull the whole picture was copied and drawn in two goes. Now it is one go, and it looks the same.

## New in 1.0.5

* **No more crash at PS2 GRAPHICS.** Every version since 1.0.1 closed as soon as you chose that line on the DISPLAY page.
* **The touch screen does something.** Tap the radar for the map, tap the weapon for the next one. Off: CONTROLS, TOUCH: MAP, WEAPON.
* **HUD SIZE** on the DISPLAY page: radar, weapon, money and texts from 60 % to 120 %.
* **GLOW has steps now**: off, 25, 50, 75, 100 and 150 %, on the PS2 GRAPHICS page. 100 % is the PS2.
* **STREET LITTER**, on the same page: the paper and the leaves on the streets as on the PS2, as on the PSP (paler, more transparent) or none at all. The line COLOURS is there too now.
* Saving, loading and deleting speak of saved games, no longer of a PlayStation 2, its memory card and its controller.

## New in 1.0.4

* **Saves show up again.** The first two saves were missing from the lists LOAD GAME, SAVE GAME and DELETE GAME, and the auto save was often one of them. The files were fine: everything you saved with an older version is there now.
* **With a save on the card the game starts from the newest one**, as on the PS2. For a new game: NEW GAME on the page GAME of the pause menu.
* **Auto save right where the mission ends**, inside of a safehouse too. You need not step outside any more.

## New in 1.0.3

* **The sea is whole again.** With a boat close by, the water near the camera fell apart into shards and flickered, and so did people and models in front of it. It started in the very first mission.
* **Driving is smoother.** Every few seconds, when the next houses and plants came in, one picture stayed on the screen twice as long as the others, a small hitch of the camera. That should be rare now.
* A line `VCS_FRAMERATE=30` that a trace build left in `env.txt` no longer holds this build at 30. FRAME RATE in the menu decides.

## New in 1.0.1

* **60 from the start.** FRAME RATE on the page DISPLAY has 30, 40 and 60. A `settings.txt` of 1.0 is taken over, and gets 60 once.
* **CUT CONTENT is on from the start**, it needs nothing but your PS2 disc. What comes from the files of the PSP version has a row of its own now, PSP SOUNDS on the page AUDIO. It counts from the next start of the game.
* **Palms no longer twitch sideways.** Whenever a car with reflections was in view, palms, cars and other models could jump by three pixels against the city and back. It shows best in the very first shot of the intro.
* The lamp in the shed no longer shines through its wall in the first minute of the game.
* The row SCREEN POSITION is gone, the Vita always shows the whole picture.

## How fast is it

The goal was 60, on a console with its usual clocks. Cruising, walking, fighting, cutscenes: that is what you get nearly all the time.

To know what happens when it gets ugly, we built the worst minute we could think of: night, pouring rain, a crowd larger than the game allows by itself, a car blowing up every four seconds and a camera that never stands still. At the three heaviest views of the city, measured on a console with build 0.38 (a few things have become cheaper since):

| | Average | Time for a picture, median / slowest 1 % |
|---|---|---|
| Little Haiti | 57.5 FPS | 18.9 / 31.7 ms |
| Ocean Drive | 59.8 FPS | 16.9 / 27.8 ms |
| Vice Beach | 59.4 FPS | 17.4 / 25.7 ms |

98 of 100 pictures in that test stay on the screen for exactly one refresh. Short dips do exist: a palm that fills the whole screen in the rain, a pile of burning cars, the second in which a new district comes in.

Want to see it yourself? Pause menu → DISPLAY → **FPS COUNTER**. It is a small number in the corner, costs nothing worth mentioning and is off until you ask for it.

## Why it doesn't fall apart at 60

The old trick of simply letting a PS2 game run faster breaks it. Here the city keeps living at the 30 steps a second that its scripts, missions and physics were written for, and the port draws the moments in between: people, cars, wheels, bones, rain, glass, the radar. You see 60, the game counts 30, and a mission with a burning house gives you the same time it gave you in 2007.

What did depend on the speed of the console is fixed:

* **Jumps** go as far as they should. At an uneven frame rate the same leap could miss by 38 cm; now it is 2. Vic gets off the truck in the intro where he is supposed to.
* **Cars, boats, planes**: wheels, doors, water drag, rotors and damage timers go by time, not by the number of pictures.
* **The street**: how often somebody robs, drives off or panics, how much smoke and how many sparks there are, how hard a person pushes a car, no longer change with the load.
* **Cutscenes**: no mangled picture between two shots, the music comes in on time.
* **Camera**: the right stick is read for each picture and not for each step of the game, so turning is smooth and the delay is short.
* **Codes**: each press counts once and in its order, however quick you are.
* **Menus and counters**: money, fades and credits run at their usual speed.

| ![Aiming over the shoulder](https://raw.githubusercontent.com/SlowpokeVG/reVCS-vita/trace/vita/release/aiming.jpg) | ![Three setups for the buttons the Vita has](https://raw.githubusercontent.com/SlowpokeVG/reVCS-vita/trace/vita/release/controls.jpg) |
|---|---|

## Made for this console

* **Controls without L2, R2 and stick buttons.** On foot L aims and R fires. In a car R accelerates, L brakes, X is the handbrake, and you shoot out of the window to where the camera looks. The help texts name the right buttons. Two other setups are one row away.
* **A camera on the right stick**, quick from the start, also in cars.
* **Aiming over the shoulder**, if you like it modern: CONTROLS → AIMING. The sight goes to whoever you look at and then it is yours. The classic lock-on is the default.
* **Auto save.** After each mission passed, in a slot of its own. A floppy disk in the corner tells you. Your eight slots stay yours.
* **Three resolutions**: 960 × 544, the 640 × 448 of the PS2 and the 480 × 272 of the PSP. Switched on the spot.
* **The opening film in wide screen**. The **pictures of loading** fill the screen too: all twelve are drawn on at the sides with Claude and PhotoCraft, not pulled wide.

![A picture of loading, drawn on to the sides](https://raw.githubusercontent.com/SlowpokeVG/reVCS-vita/trace/vita/release/loading.jpg)

## Better than it was

Some things were wrong since 2007, and we could not leave them alone:

* The PS2 version played the engines of some thirty vehicles too fast, gave eighteen cars the idle of another one and planes the engine of a car. They sound right now.
* Traffic no longer vanishes when you look down. The sun no longer shines through houses, and nobody sees you through them.
* The cars of the FBI are black, skaters skate, fog comes and goes slowly.
* Two places where the original wrote over its own memory, with more than 40 fires and with a rocket that had already gone off, are safe.

And **CUT CONTENT** brings back lines, a car and a weapon code that lie on the disc and were never used. The row on the page AUDIO switches it off.

### Own the PSP version as well?

Copy its `PSP_GAME` folder beside the game and you get more: engines in full quality, 35 mission lines that the PS2 cut off at the end, the opening film drawn for 16:9, a bell on the bicycles (with CUT CONTENT), and a switch that gives the city the colours of the PSP. Everything works without it.

## Install

You need a Vita with HENkaku/Ensō, 2.2 GB on the card, and **your own disc of the American PS2 version (SLUS-21590)**. Other versions will not work. There are no game files in the download.

1. Get `libshacccg.suprx` onto the console, if you don't have it from another port. [ShaRKF00D](https://github.com/Rinnegatamante/ShaRKF00D) does it for you.
2. Install `reVCS-vita-1.0.6.vpk` with VitaShell.
3. Copy **all files of the disc** to `ux0:data/reVCS/disc/`. Right is: `ux0:data/reVCS/disc/SYSTEM.CNF` and `ux0:data/reVCS/disc/MAIN.SCM` are there.
4. If you have it: copy `PSP_GAME` of the PSP version (ULUS-10160) to `ux0:data/reVCS/PSP_GAME/`.
5. Start it. The first start takes longer, the console compiles its shaders.

Saves are in `ux0:data/reVCS/saves/`. Anyone who comes from an older version or a trace build keeps them, and keeps the old settings too, but for FRAME RATE and CUT CONTENT: delete `settings.txt` there to get all the new defaults. SELECT + START for two seconds ends the game.

## Controls

| | On foot | In a car |
|---|---|---|
| L / R | aim (or camera behind you) / fire | brake / accelerate |
| X | run | handbrake |
| Square | jump | look back |
| Circle | fire, punch | fire, to where the camera looks |
| Triangle | get in | get out |
| D-pad left, right | weapon, next target | radio |
| D-pad up / down | – / look back | side jobs / horn |
| Right stick | camera | camera |
| SELECT | view | view |

Helicopters and planes: X and Square for more and less, L and R turn.

## Good to know

* The whole story has been played by an automatic test, all 58 missions from start to end, but not yet by many people on a console. Keep a save in a slot of your own now and then.
* There is no multiplayer. It was never in the PS2 version.
* Something broke? Send `ux0:data/reVCS/errors.txt` and `log.txt` along with what you did, and the `.psp2dmp` of `ux0:data` if the console wrote one.

## Where the art comes from

**The build contains no art and no assets of the game.** Textures, models, sounds and films are read from your own disc. What is packed is new and made with AI:

* **Icon, LiveArea and the picture of the start**: generated with ChatGPT.
* **The sides of the loading pictures**: the originals are 4:3, and what they leave free on a 16:9 screen never existed. It was guessed and drawn on with Claude and PhotoCraft, to look as much like the original as possible. Only these sides are in the package. The middle comes from your disc.

## Thanks

To **Polarrrris** for reVCS, without which none of this would exist. To aap and the authors of re3, reVC and librw, to **Rinnegatamante** for vitaGL and vitaShaRK, to **TheFloW**, whose RemasteredControls showed how this game should feel on a Vita, and to the people of VitaSDK.

An unofficial project, not connected with Rockstar Games or Take-Two. Bring your own game.
