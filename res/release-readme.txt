GWPort - Gene Wars for modern Windows
=====================================

GWPort runs Bullfrog's Gene Wars (1996) natively on Windows, without DOSBox.
It contains no game files: you need your own copy of Gene Wars at version
1.1. A copy at version 1.0 is patched by the launcher (see below).

Starting
--------
1. Keep gwport.exe and SDL3.dll together in one folder.
2. Start gwport.exe. The launcher opens.
3. Press Browse... and choose the GAME folder of your Gene Wars installation
   (picking the CD or install folder above it also works). The checks under
   the path turn on when the folder is right. Files copied from the CD are
   made writable (their read-only flag is cleared).
   If it says "GW.EXE is not v1.1", press "Patch to 1.1..." and choose the
   official Gene Wars 1.1 patch: gwpatch1.exe, its Gwp.exe, or a zip holding
   one of them. The launcher unpacks the patch's files itself (the DOS
   PATCH.EXE is not run), checks them, keeps the old files in
   GAME\_prepatch_backup and installs the English version.
4. Choose view, screen, game speed and films (Options), then press START.
   CONTINUE loads your newest save. PLAY FROM LEVEL starts a new game at
   any of the 24 levels, from its briefing or straight on the planet.

Your choices are saved in gwport.ini next to gwport.exe (the first start
writes it with the defaults). With "Start directly"
the game starts at once next time; hold Shift while starting gwport.exe to
see the launcher again. Options > Launcher size makes the launcher window
twice as large.

While playing
-------------
  Mouse wheel    zoom the map (Modern view)
  Alt + Enter    fullscreen or window
  Scroll Lock    free or catch the mouse

Music
-----
The CD's audio tracks are played from MP3 files in a MUSIC folder inside the
GAME folder. Rip the 4 audio tracks of your Gene Wars CD to MP3 and put them
in GAME\MUSIC. Their names do not matter, only their order: the files are
played in name order, the first file as the first audio track (the CD's
track 2), the second as the next, and so on. So name them so they sort in the
CD's order, with leading zeros, e.g. Track01.mp3 ... Track04.mp3, or
"02 Background Sounds.mp3" ... "05 ....mp3". Keep other MP3 files out of
the folder. Without the music the game runs with sound effects and speech only.

Network play
------------
Multiplay - NETWORK plays over TCP/IP (modem and serial are off). Below the
NETWORK button: the PORT field, the IP field and above it the state
(HOSTING / CONNECTING / CONNECTED). Click a field to type a new value (Ctrl+V
pastes), Enter to keep it; an empty or wrong entry keeps the old value. Both
are remembered in gwport.ini.
  Hosting   click NEW. Others join on the PORT (4545 unless you change it).
            Start the game with OK once everyone is listed.
  Joining   type the host's IP address (e.g. 203.0.113.7, or
            203.0.113.7:5000 for the port too) and their port. The state
            shows CONNECTED and the host's game appears in the list: click
            it, then JOIN.
  LOCAL / INTERNET (the button below JOIN; the X at the bottom leaves the
  screen): LOCAL for your own network. Over the internet: switch to
  INTERNET; when you host, GWPort asks the router to forward the
  port to your PC (UPnP). If that works, the screen shows your internet
  address next to NETWORK: give it to the other players. It shows NO UPNP
  if the router did not answer or refused (UPnP off in the router's
  settings); then forward TCP port 4545 (or the chosen one) to your PC by
  hand in the router. CGNAT means your provider shares one internet address
  among customers: others cannot reach you, join their game instead. Allow
  gwport.exe in the Windows firewall when it asks. The forwarding is
  removed when you quit.
  Two games on one PC: the second one cannot host on the same port and joins
  the first one by itself.
If a player stops answering, the game pauses with "Waiting for ..."; it goes
on when the player is back, or press Esc to go on without them.

The hidden game
---------------
Click the little rocket in front of the moon at the top of the main menu:
Gene Wars' secret shooter "Night of the Earthlings" (S\S.EXE in the GAME
folder) starts in its own window. The credits come first: press Space to
leave them, then Space again to play. Arrows or W A S D move, Ctrl or the
left mouse button fires; Esc in the credits returns to Gene Wars. It also
starts after you win the last level. GWPORT_S_FPS=N sets its speed
(frames a second, 45 by default).

Problems
--------
gwport.log and GW.ERR in the GAME folder describe what happened; please
include them when you report a problem.

Credits
-------
The launcher's titles and buttons use the Audiowide font by Astigmatic
(Brian J. Bonislawsky), under the SIL Open Font License 1.1: see
OFL-Audiowide.txt.

The animated water and GOOP effects started as a port of the water effects
of GWRecomp (Polocop and the GWRecomp contributors, MIT License), and
several of GWRecomp's findings about the game (addresses, data layouts,
the camera smoothing) helped this port: see LICENSE-GWRecomp.txt.

Gene Wars is (c) Bullfrog Productions / Electronic Arts. GWPort is not
affiliated with them.
