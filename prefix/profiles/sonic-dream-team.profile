; Sonic Dream Team (Project Dream's Windows build) for its own Prospero Win title, PPSA99977.
; Lives in /data/homebrew/PPSA99977/resources/profiles/. The game is in /data/homebrew/PPSA99977/game,
; outside the prefix, reached through Wine's Z: drive (the console's /).
[application]
id = sonic-dream-team
name = Sonic Dream Team
executable = Z:\data\homebrew\PPSA99977\game\ProjectDream.exe
working_directory = Z:\data\homebrew\PPSA99977\game
arguments = -screen-fullscreen 1 -screen-width 2560 -screen-height 1440 -force-d3d11
dll_overrides = d3d8,d3d9,d3d10core,d3d11,dxgi=n;version=n,b
prefix = sonic-dream-team
runtime = wine-wow64
architecture = pe64
graphics = dxvk

[display]
desktop = 2560x1440
scaling = fit
show_fps = false

[input]
mode = xinput

[debug]
winedebug = -all
