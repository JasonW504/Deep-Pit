# Deep-Pit
Semi AI constructed action adventure game

THE DEEP PIT
A medieval prison-mine metroidvania. C++17 + SDL2, no asset files: every sprite is drawn from primitives and every sound is synthesised at runtime.

Build in CLion
Install SDL2 (>= 2.0.12):
Linux: sudo apt install libsdl2-dev
macOS: brew install sdl2
Windows (vcpkg): vcpkg install sdl2:x64-windows, then in CLion Settings > Build > CMake > CMake options: -DCMAKE_TOOLCHAIN_FILE=C:/path/to/vcpkg/scripts/buildsystems/vcpkg.cmake (MSYS2/MinGW: pacman -S mingw-w64-x86_64-SDL2)
File > Open this folder (it contains CMakeLists.txt), let CMake load, press Run.
Controls

Action	Keys
Move	A / D or arrows
Jump	Space (hold for a higher jump)
Climb ladders	W / S (S on a ladder top climbs down)
Drop through planks	S + Space
Attack (uses stamina)	J, Z or left click
Roll / dodge (stamina)	L, X or Left Shift
Block	K, C or right click
Take item / use doors	E
Switch weapon	Q or 1-5
Mute / quit	M / Esc

Game notes
Every attack, roll and block costs stamina; it refills after a short pause.
Prisoners drop the stick or pickaxe they fought with, guards drop batons, the guard captain also drops the key for the iron gate in each level.
Sparkling wall torches can be pulled off the wall (E) and used as a weapon that sets enemies alight and lights up the cave. It burns out after ~90 s.
Each level ends in a door going up (ladder/stairs/ramp lead to it) and levels 2-3 have a door back down, so you can backtrack (levels persist).
Levels live in src/levels.h as a tile legend plus a tiny drawing API - adding a level is a dozen lines.
