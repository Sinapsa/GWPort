# Changelog

Versions are vM.X.Y: X counts major milestones, Y the releases since (up to v1.0.7 every change had its own version). Newest first.

## v1.0 - Release (v1.0.0 - v1.0.7, 2026-12-24)
- The launcher's animation is smooth again: it draws a frame 4 to 6 times faster (the inside of buttons and panels is filled row by row) and keeps to the display's refresh, 60 frames a second at both sizes (before: about 27 at Normal, 10 at Large on a 4K screen).
- Options > Animated helix: the DNA helix beside the menu can stand still.
- The launcher patches Gene Wars 1.0 to 1.1: when GW.EXE is not v1.1, "Patch to 1.1…" takes the official patch (gwpatch1.exe, Gwp.exe or a zip with one) and installs its files itself, without running the DOS PATCH.EXE. Every file is checked first, the replaced ones are kept in GAME\_prepatch_backup, the English text is installed.
- The read-only flag of the game's files is cleared when a folder is chosen and at each start (files copied from the CD keep it).
- Options > Launcher size: Large opens the launcher window twice as large (as far as the desktop allows). The normal size now follows Windows' display scale too.
- The release README names Bullfrog / Electronic Arts as the game's owners; the engine's unused upstream icon (made of the game's creature art) is removed.
- The launcher's title is now "GENEWARS" in bold Audiowide lettering, in place of the wordmark traced from the game's intro.
- GWPort has its own icon (a rocket carrying DNA) on gwport.exe, the launcher and the game window.
- Version 1.0: the first full release of GWPort. It is v0.9.80 under its release number; the lists below are how it got there.

## v0.9 - Release candidates (v0.9.0 - v0.9.80, 2026-12-24)
- Tab (hide the side panel) in the wide views no longer leaves an enlarged square of map where the minimap was.
- Modern controls: a click on the side panel straight after moving the pointer there no longer counts as a click on the ground (which deselected the engineer instead of picking the building).
- The port's numpad keys now need Ctrl (Ctrl + Numpad 7 the filter, Ctrl + Numpad 5 turbo, and so on), so typing numbers on the numpad no longer switches effects.
- Filters: with a graphics card (Direct3D 12) Ctrl + Numpad 7 goes Sharp, CRT Pro, CRT Guest; the plain CRT shader is gone. Without one there is now a CRT filter too: simple scanlines and a colour stripe drawn without shaders, about as fast as Sharp. A saved CRT shows as CRT Pro with a graphics card.
- The EPX notice no longer says "(not under CRT Guest)".
- The hidden game: the falling rocket's whistle in the credits no longer skips; it restarts smoothly as its pitch goes down.
- The hidden game runs at 45 frames a second.
- The hidden game: its music plays (CD track 5 from the MUSIC folder), W A S D move as well as the arrows, the left mouse button and either Ctrl fire (it only knew Right Ctrl), and it runs at a steady 60 frames a second (GWPORT_S_FPS sets another rate).
- Winning the last level (24) no longer closes the game. As in the original it unlocks the hidden game; the main menu comes back and Night of the Earthlings starts with its credits.
- The hidden shooter "Night of the Earthlings" (S\S.EXE, the credits program) runs in the port: click the little rocket in front of the moon at the top of the main menu. The credits come first (Space to leave them, Space again to play; arrows move, Ctrl fires, Esc ends them), with sound; Gene Wars waits hidden and silent meanwhile. Its S.DAT unlock is supplied by the port (no file is written).
- Launcher: Play from level no longer moves the pointer to SINGLE PLAYER and clicks it; the game starts the single-player game directly, and sooner.
- Blueprints of queued buildings are a soft see-through blue, and they (and the order lines) no longer slide away from their place while the view scrolls at other zoom levels.
- Fixed: on the grass and ice worlds of the later levels the shore waves rolled around the streaks in the sea and around specks in the grass; they now stay on the coasts.
- The first start writes gwport.ini with the defaults, so there is one to look at and edit. New defaults: the intro films skipped, Group queue Stagger; pathfinding stays A*.
- Fixed: order lines near the map's edge (where it wraps round) broke into stray pieces; they now go the short way round.
- Queued buildings show as blueprints: the building itself in see-through blue on its footprint, until the engineer starts it.
- Launcher Options > Debug console: a console window with the game's log as it plays, errors in red; the logs of the last 5 starts are kept in a logs folder next to gwport.exe (the newest as it is, the older ones zipped).
- CRT Guest no longer strobes (in the menus, films, briefing and Classic views), and with CRT Guest or NTSC a zoomed-in map stays sharp: the filter works at more lines the further you zoom in.
- The mouse pointer goes through the screen filters with the picture (CRT, CRT Pro, CRT Guest, NTSC): scanlines and colour fringes on it too.
- CRT Pro has less contrast, close to CRT Guest's: dark parts are lighter and the brightest a little softer.
- EPX is its own switch (Numpad 9, launcher Options > EPX) instead of a filter, so it stays on under the CRT and CRT Pro filters. Numpad 7 goes Sharp, CRT, CRT Pro, CRT Guest; a saved EPX filter comes back as Sharp with EPX on.
- The launcher's Changes page shows a short summary of each version, its changes grouped and in plain words; this full list stays in CHANGELOG.txt.
- New order lines: a thin line in your player's colour that follows the ground, with light glints running towards the target and a small diamond at each waypoint (was the power-link sparkle).
- The ghosts of a specialist's queued buildings also show when the pointer is on him (or he is in the selected group), and stay under the side panel.
- Holding Shift no longer stops the pointer from picking your own things, with or without a selection: the unit under it shows its order line, and Shift + click on a thing queues an order on it.
- With Shift held, the order lines show for every selected unit, creatures and box groups too, and for the unit under the pointer; they stay under the side panel.
- Launcher Options > Group queue: Group wait (a group's queued steps leave together) or Stagger (each member goes on as soon as it is free).
- A group's queued orders wait for the group: each next order goes out to all members together once they have arrived (up to 2 seconds for the last ones; stragglers follow on their own).
- Queued orders follow on faster: a unit gets its next order one turn after it finishes (was three).
- Shift + click queues orders for creatures and box groups too: a lone creature's moves and orders, and a group's (specialists, creatures or both), each member going on to its next order as it finishes its own.
- Shift + right click on the map cancels the building or plant zone being placed (both control schemes; the specialist stays selected); the order line runs on to the pointer only while one is being placed.
- The selected specialist's orders show as a sparkling line while Shift is held: from him to the place he is going, through each queued place in turn, on to the pointer. The building he walks to keeps its footprint; queued buildings' footprints no longer move when Shift is let go.
- Shift + click building placement stays on, so each click places one more; a busy engineer shows the building's ghost again, and queued buildings keep their ghost on the ground until he starts them (another order without Shift clears them).
- The pause clock stands in the middle of the map and keeps its size when the map is zoomed (Modern wide).
- Numpad / turns the cheat mode off for good: the next key (Ctrl, ...) no longer turns it back on.
- Shift + click queue: an engineer at work takes more buildings (pick one in his list and place it), a botanist at work takes seed gathering on a plant; the picked row stays picked with Shift for one more of the same.
- Shift + click queues a specialist's orders: moves, buildings to place, plant zones and actions on things wait their turn and go out one by one as he finishes the last (a click without Shift gives a new order at once and drops the queue).
- Gene buildings queue up to 5 creatures: Shift + Space or Shift + click on the make button adds one, Space or a click takes one off (with none queued: v1.1's make / cancel). The next one starts when the building is free and the GOOP is there; the count shows in yellow in the creature window's corner.
- A\* pathfinding: creatures and specialists of every player plan a route around water, walls and buildings instead of feeling their way round them, so they no longer get stuck behind a lake or in a bay. Options > Gameplay > Pathfinding switches back to the original; in a network game the host's setting counts.
- The plant help (help mode, a click on a plant) shows how it spreads: how often it seeds, how far, its lifespan.
- Launcher: Play from level starts a new game at any of the 24 levels, from its briefing screen or (Skip briefing) straight on the planet. The movie choice moved to Options.
- Launcher: type the level into Play from level's box; the stars behind the launcher drift down-left at 20 degrees and twinkle, the brightest with Hubble's four spikes (Options > Launcher > Animated stars); the Play page lost its settings chips and the Shift hint.
- Launcher: titles, labels and buttons in the Audiowide font (SIL Open Font License, OFL-Audiowide.txt next to gwport.exe), close to the briefing screen's lettering.
- Shields: the sound of something passing through is half as loud and shorter, the zap of an enemy bouncing off is half as loud, and a plant dragged by a creature passes a shield instead of bouncing off it again and again.
- Modern controls: a specialist's order on a thing (upgrade, repair, study, ...) is the right click, the left click selects the thing; a box group's right click on a thing gives each member its own order there (the engineer upgrades, the crabs then help).
- Release v0.9.0: everything below, from the launcher and the modern controls to the GPU screen filters.
- README: how to put the music rips in GAME\MUSIC; they play in name order, so name them in the CD's order.
- The numpad keys are grouped by kind, a row each: picture (7 filter, 8 NTSC), speed (4 game speed, 5 turbo while held, + and - scroll speed), effects (0 all, 1 ripples, 2 waves, 3 GOOP); Numpad / turns the cheat mode off.
- New defaults (a first start, or a setting missing from gwport.ini): fullscreen, EPX filter, side panel fitted to the height, medium scroll speed. Films still play all.
- Network play over TCP (first version): the Multiplay screen offers NETWORK only (modem and serial are off). NEW hosts a game on TCP port 4545; to join, start with GWPORT_NET=<host address> for now.
- Network games run at the host's game speed; the other players' speed keys say "set by the host".
- Network games pause with "Waiting for NAME" when a player stops answering, and go on when the line comes back; Esc goes on without them. No more endless RESYNCING, and no crash when the last opponent leaves.
- The win and lose screens of a network game were black when the films are off (for example after a player resigns); they show their picture and scores now.
- Network play over the internet: type the host's address (and :PORT if not 4545) in the Multiplay screen's address field; the screen shows the port and the state (HOSTING / CONNECTED). The README explains hosting and port forwarding.
- Hosting opens the port on the router by itself (UPnP) and shows your internet address on the Multiplay screen; the forwarding is removed when you quit.
- Ctrl+V pastes an address into the Multiplay screen's address field.
- The Multiplay screen's PORT and IP fields: click to type, an empty or wrong entry keeps the old value; both are remembered in gwport.ini.
- A LOCAL / INTERNET switch in place of the Multiplay screen's QUIT button (the X leaves the screen): INTERNET opens the port on the router (UPnP), LOCAL (the default) leaves the router alone. A click while the router is being asked is queued (the label changes at once) and done afterwards.
- Network game in Modern wide: the other players' name labels stand over their people again (they were drawn too far right).
- Modern wide: a level starts with the view centred on your landing site, as in classic (it was at the bottom right).
- Modern controls: creatures take an order on your own buildings (crabs helping an upgrade) with a right click, as everywhere else; a left click there selects the building.
- The side panel shows a specialist's speed under his name and class (it comes from his race: Bohemians 17, Earthlings 15, Schnozzoids 13, Saurians 9).
- The crew portraits' tooltips show the specialist's race, its trait and its Monolith limits (max ability and strength). Tooltips with more than one line are as wide as their longest line, and every tooltip has 3 px of room around its text.

## v0.8 - The launcher (v0.8.0 - v0.8.89, 2026-12-09/10)
- A settings window opens before the game: the Gene Wars folder with Browse and checks, view, screen, game speed and films. Every choice is saved in gwport.ini.
- "Start directly" skips the window next time; hold Shift while starting (or use --launcher) to see it again.
- Game speeds Slow 30, Normal 45 and Fast 60 turns per second.
- The Gene Wars logo and the colours of the game's own menus.
- The version and this changelog are shown in the launcher.
- Release build without a console window.
- Continue: loads your newest save straight away, without the intro films.
- Animated water and GOOP: ripples and glints on the sea, a soft shine on GOOP (Effects page, on by default).
- Keys while playing: F9 game speed, F10 water and GOOP on/off, + and - scroll speed (slow, medium, fast).
- --debug starts with the game's cheat mode on and shows frame rate, game speed and zoom at the top right (also after typing SALMONAXE).
- Launcher: a round START button and a CONTINUE button beside it; an Options page with the display, speed and effect settings (point at a name to see what it does), a scroll speed setting and a Help page with the keys. "Modern" is now "Modern wide".
- Frame rate "120 smooth" (Options): in-between pictures make the map scroll smoothly in Modern wide, and the mouse cursor and water move at your display's refresh rate even at slow game speeds.
- Sound: effects vary a little in pitch each time they play (speech and music do not), and sounds no longer click when they start or are cut off.
- The level-complete message now says "PRESS ENTER".
- EPX filter: rounds off the stair steps of diagonal edges (Options → Filter, F7 while playing). Water and GOOP work with it.
- The mouse wheel over the side panel scrolls the building and plant lists (and no longer zooms the map there).
- The landscape background sounds (waves, lush, desert, barren) sometimes play backwards, for variety.
- Shore waves: speckled foam rolls in along the coasts, each stretch in its own time (with the water effects, F10).
- The goop storage meter's tooltip also shows how much goop is stored and the capacity.
- Turbo: hold F8 to run the game up to 4 times faster (as fast as your computer allows).
- Options → Panel: "Fit height" enlarges the side panel to the screen's height in Modern wide.
- W A S D scroll the map in a level, like the arrow keys.
- Modern mouse controls (Options → Controls, on by default): right click moves, left click on the ground deselects, as in StarCraft. Classic keeps the 1996 buttons.
- Water ripples, shore waves and GOOP shine are three separate options in the launcher, each with its cost, and Numpad 1 / 2 / 3 switch them while playing.
- The port's keys moved to the numpad, clear of the game's and the cheat mode's keys: Numpad 0 effects, 1 / 2 / 3 ripples, waves, GOOP, 4 filter, 5 game speed, 6 turbo (hold), + / - scroll speed. The launcher's Help lists them.
- W A S D scrolling is a launcher option (Options → Controls, on by default). It pauses while the cheat mode is on, when the letters are cheat keys.
- For testing: debug commands (a script in GWPORT_CMDS, or a gwcmd.txt file in the game folder) save and load a slot without the menu, list everything in the level (every player's specialists with their number keys and panel places, creatures, plants and buildings by name), change bars and seeds, spawn creatures and plants, select, centre, scroll, zoom and click on map tiles or the panel. The game logs its settings at start and each screen change with its time.
- For testing: `kill` removes a specialist, creature, plant or building (or all of a kind, or one player's), and `clear` empties the level; each dies the game's own way (corpses, falling plants, exploding buildings). `gridwatch`, `gridspy` and `turbo` watch the map's heights and the code writing them.
- Options → Smooth scrolling (on by default): turn off the in-between pictures, so the map moves in whole steps as in the original.
- Building shortcuts: with an engineer selected, a letter picks a building from his list (the list scrolls to it), ready to place: E Extractor, F First Stage Distributor, X Photon Processor, G Gene Pod, R Recycling Plant, V GOOP Vat, U Pulper, L Landing Pad, H Tech Facility, C Ethereal Detector, O Rotator, B Fusion Battery, I Shield Generator, N Stunner Turret. Only the first stages: the later ones are upgrades. P stays the pause key. They are listed on the launcher's Help page.
- CRT Guest filter: guest(r)'s crt-guest-advanced, the shader under the CyberLab presets. NTSC colour is now its own option under any filter (Off, Simple, Guest; Numpad 8).
- Three new screen filters on the graphics card: CRT (scanlines and a colour stripe), CRT Pro (a fuller picture tube: glowing scanlines, aperture grille, soft glow) and NTSC (composite TV colour). Launcher Options → Filter or Numpad 4; they need Direct3D 12 and are greyed out without it.
- Plants spread more slowly as the map fills up (launcher Options, Gameplay: Plant spread; on by default), so there is room left for the botanists.
- Numpad 7 turns the cheat mode (SALMONAXE) off.
- Gene buildings (Gene Pod, Gene Machine, Gene Lab): Space makes the creature shown, and the mouse wheel over the panel turns through the creatures.
- A tech level apart from the level: the cheat mode's S in a level raises only the tech level (more buildings), shown as "Tech level N". Each level starts at its own number; saves keep the tech level; winning goes on to the next level as usual.
- Modern controls: a right click while placing a building cancels the building and keeps the engineer selected; a second right click right after deselects him.
- Modern controls: each building's help box (? button, then the building) ends with its shortcut key.
- Modern controls: a right click on a target gives the order the pointer shows (attack with creatures and box groups, chop or eat plants, a specialist's heal, research or attack); plants, ranger orders and buildings picked in the panel are placed with a left click, and a right click un-picks them.
- Fixed: tooltips next to the side panel were cut in two when the map was zoomed.
- Fixed: at 0.5x zoom, about half of the plants could be missing, and appeared or disappeared as the map scrolled.
- Fixed: pressing a specialist's number twice did not centre him on the screen in wide mode.
- Fixed: the GOOP shine ran over the snow on the ice worlds. It now only plays on the GOOP specks.
- Fixed: on the worlds with a green sea, only patches of the sea had waves.
- Fixed: shore waves rolled around dark specks in the middle of the green sea.
- Distant sounds play to the end instead of being cut off or coming in bits: quieter and more muffled the farther away they are, and audible from farther than before.
- On screens larger than 1920×1080 (4K) the picture is made at 1920×1080 and stretched, so the EPX filter no longer slows the game down there.
- Water effects: the shore waves cost much less (the coast is worked out once for the level, and the effects use all processor cores), and Ctrl+F1 … F5 switch the five water layers one by one (the surf on the sand was dropped).
- Faster: the water effects reuse what has not changed since the last picture, and the port's picture work (water effects, colour conversion, EPX) runs on all processor cores; game speed Fast stays at 60 turns a second with the effects on.
- Fixed: when zoomed, the map could show through the minimap's right edge as land that is not there.
- Fixed: when zoomed, the lower panel's box and bars showed the map through them, and zooming in left a ghost of the panel at the bottom left.
- VSync (on by default, in the launcher's Display options): no tearing while the map scrolls.
- The map glides evenly at every scroll speed, and eases in and out when scrolling starts and stops.
- The mouse and the scrolling move at your display's rate at every game speed (Modern wide); the Frame rate option is gone.
- Zoomed in, the map scrolls slower, so it crosses the screen as fast as at 1×; scrolling up and down is a little faster.
- Fixed: pieces of the panel showed below it while zooming in from 1×.
- The minimap stays in place when you zoom.
- Zooming keeps the centre of the screen exactly in place.
- Fixed: a black block right of the panel.
- Loading a save or starting a level puts the zoom back to 1×.
- Fixed: the panel appeared only after the level had faded in.
- Fixed: the minimap still moved a pixel or two when zooming.
- Fixed: the spaceship and its beam vanished when the bottom of the beam scrolled off the screen.
- Fixed: a second copy of the ship's beam and of the land showed below the side panel.
- Fixed: black cut-outs in a building's ghost held next to the side panel.
- Fixed: START did nothing when the launcher was opened with --launcher.
- Fixed: zooming with the mouse wheel during a drag-select no longer cancels it; the box stays on the same part of the map.
- Fixed: in the wide views the light ring under the ship's beam (and the death ray's) was drawn away from the beam, to the right.
- Fixed: at 0.5x zoom the Ethereal ship (and anything else near the bottom or right of the view) could vanish after a small scroll.
- Fixed: a computer player's specialist could stay alive at no strength while your creatures kept hitting him (his death kept starting over). A bug of the original game.
- Fixed: loading a save with GWPORT_LOAD from a zoomed level kept the zoom; it now comes back at 1x like the Load button.
- Fixed: the landscape could turn into tall spikes during play and the game became very slow (a terrain change was counted as finished twice; an original game bug). Saves that already have it stop getting worse.
- Fixed: at Slow speed (30 turns) with vsync, scrolling stuttered: the in-between pictures were timed by the clock and drifted against the display, so some were skipped. The display's refreshes now pace them.
- Fixed: the water effects could cost a frame at 0.5x zoom. A new animation step is now drawn over two pictures (every second row each), and unchanged parts of the last picture are reused in small pieces.
- Fixed: the game speed changed the scroll speed (Slow scrolled at half the speed of Fast). Each scroll speed is now the same at every game speed and under the turbo key.
- Fixed: the building shortcuts picked the wrong buildings (v0.8.74 read the list as building types; it holds building families).
- Fixed: the cheat mode's S raised the level past the campaign's 25 (mission screen and in a level). The game then showed "Planet Invalid" with wrong colours, the lose text and broken terrain, and could not go on. It now stops at level 24, the last (and Shift+S at level 1).
- Fixed (original game): a botanist planting a zone could not be given another plant; the click on the ground cancelled his work instead. Now picking a different plant and clicking the ground starts the new zone.

## v0.7 - Display modes and zoom (v0.7.0 - v0.7.20, 2026-12-09)
- Three views: Classic (640x480), Classic wide (480 rows in the screen's shape) and Modern (540 rows; the mouse wheel zooms the map from 0.5x to 2x while the side panel stays sharp).
- Sharp bilinear scaling to any window or screen size.
- In Modern view the mouse cursor, level messages, the help bubble and the drag-select box keep a fixed size.
- The help bubble sits next to the side panel instead of covering the map.
- 60 pictures and 60 game turns per second; short hitches are caught up.
- Fixed: a black band or frame after zooming while scrolling, sprites jumping at a zoom step, the pointer jumping to the far edge when zoomed out, drag-select over the side panel.
- The game folder holds the music; the original CD is kept apart for reference.

## v0.6 - Sound (v0.6.0 - v0.6.6, 2026-12-09)
- Sound effects through a new SDL3 mixer in place of the Miles sound system.
- Speech plays.
- The CD music plays from MP3 files in the MUSIC folder.
- Smooth sound in the films.
- Wide screens up to UHD; the full PRESS RETURN text; no sprite shift under rising buildings.

## v0.5 - Rewriting the engine (v0.5.0 - v0.5.24, 2026-12-09)
- The map drawing is rewritten in new code, checked byte for byte against the original.
- Scrolling and the map grid follow the screen size, so the map fills wide screens.
- Wide levels: terrain, creatures, orders, the minimap and overlays across the whole screen; the menus stay a centred 640x480.
- ESC closes the options screen.
- The intro films can be skipped.

## v0.4 - Widescreen begins (v0.4.0 - v0.4.2, 2026-12-09)
- First widescreen experiments: wider screen buffers and the search for the terrain drawing.

## v0.3 - The main menu (v0.3.0 - v0.3.8, 2026-12-08/09)
- The main menu renders: VGA emulation and the game's own drawing routines.
- Screen, palette and window code in new code.
- A frame rate limit for animation and scrolling; the menu no longer runs at 15 fps.
- Saving works (the SAVE folder is created); no more mouse jumps.
- The mouse stays in the window; Scroll Lock frees it.

## v0.2 - Picture and input (v0.2.0, 2026-12-08)
- An SDL3 window with keyboard and mouse; the intro films play.

## v0.1 - Native loader (v0.1.0 - v0.1.1, 2026-12-08)
- GW.EXE v1.1 is loaded and run natively, with DOS and DPMI emulation.

## v0.0 - Start (2026-12-08)
- The project begins: the engine rewrite skeleton and analysis tools.
