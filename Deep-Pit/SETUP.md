# Deep Pit setup on Windows

Use the repaired source folder supplied with this guide. It contains the game,
its original sound and level code, and a CMake build configuration that downloads
and builds SDL2 for your chosen compiler. You need an internet connection for
the first configuration. No separate SDL2 installation is needed.

## Why the original download does not build

The upstream main branch at commit `5c231ff` contains only README.md and main.cpp.
The two headers required by main.cpp, audio.h and levels.h, are on the separate
SRC branch at commit `92904a4`. Neither branch includes the CMakeLists.txt promised
by the original README. A branch named SRC is not a folder named src: cloning
main does not place that branch's headers beside main.cpp.

This repair restores those exact original headers and adds CMakeLists.txt.
The game source has not been rewritten. The build also copies SDL2.dll beside
the executable so Windows can load it.

## Get the complete source

Extract the supplied `Deep-Pit-fixed-source.zip` into a new folder, for example
`C:\Dev\Deep-Pit`. Open the extracted folder containing these files:

```text
CMakeLists.txt
main.cpp
audio.h
levels.h
README.md
SETUP.md
```

Do not work inside the ZIP, open only main.cpp, or overwrite your existing work.
The fixes are local to this supplied copy; downloading the original GitHub main
branch again will not include them until the repository owner publishes them.

## Build and debug in CLion

1. In CLion, use **File > Open** and select the complete extracted project folder.
2. Open **File > Settings > Build, Execution, Deployment > Toolchains**.
   Select **MinGW**, with **Bundled MinGW** as the toolset and bundled GDB as the
   debugger. Wait for CMake, the build tool, both compilers, and debugger to be
   detected. Current CLion versions include this toolchain.
3. If you already use Visual Studio Build Tools instead, select the
   **Visual Studio** toolchain and **amd64** architecture, and let CLion detect
   its compiler and debugger. Use one complete toolchain consistently.
4. In **Settings > Build, Execution, Deployment > CMake**, select a profile with
   build type **Debug** and the toolchain you selected above. Use a fresh build
   directory, such as `cmake-build-debug-fixed`. Keep the default generator.
   For this fresh copy, leave CMake options empty: remove any old
   `CMAKE_TOOLCHAIN_FILE`, `SDL2_DIR`, or SDL include/library path overrides.
5. Apply the settings and reload the CMake project. The initial download and
   SDL2 configuration can take several minutes. Wait for configuration to finish.
6. Select **DeepPit** in the run configuration selector, then **Build** and **Run**.
   If no configuration appears after a successful CMake reload, create a
   **CMake Application** run configuration with target and executable **DeepPit**.
7. The title screen says **THE DEEP PIT**. Click the game window and press **Enter**
   to begin. Use **A/D** to move, **Space** to jump, **J** to attack, and **Esc** to quit.
8. To check debugging, close the running game, place a breakpoint on
   `Game game;` inside `main` near the bottom of main.cpp, and choose **Debug**
   for the same DeepPit configuration. Execution should pause at that line;
   choose Resume to start the game.

JetBrains documents the toolchain controls in its
[Windows configuration tutorial](https://www.jetbrains.com/help/clion/quick-tutorial-on-configuring-clion-on-windows.html).
The Windows build was tested here with MSVC; the bundled MinGW path is an
alternative supported by CLion, not a separately tested build for this repair.

## Command line fallback with Visual Studio Build Tools 2022

This route builds without CLion. Install **Visual Studio Build Tools 2022** with
the **Desktop development with C++** workload, including the MSVC compiler and
a Windows SDK. Install **CMake 3.20 or newer** and enable its PATH option.
If these are already installed, do not reinstall them. Open a new PowerShell
window after installation so PATH changes take effect.

In PowerShell, change to your extracted project folder, then run each command
separately. Continue only when the preceding command succeeds:

```powershell
cd C:\Dev\Deep-Pit
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel 4
.\build\Release\DeepPit.exe
```

Use your actual extracted folder in the first command. A successful build places
both DeepPit.exe and SDL2.dll in `build\Release`. Keep them together when copying
the game. To build with debug symbols instead:

```powershell
cmake --build build --config Debug --parallel 4
.\build\Debug\DeepPit.exe
```

The Visual Studio generator name above specifically requires the 2022 toolset;
use the CLion route if you only have its bundled MinGW compiler.

## Troubleshooting

| Symptom | What to check |
| --- | --- |
| CMakeLists.txt is missing | Open the repaired extracted folder, not the original main branch download or its parent folder. |
| audio.h or levels.h cannot be found | Both files must be beside main.cpp. They are included in the repaired source ZIP. |
| SDL.h cannot be found | Build the DeepPit CMake target. Compiling main.cpp on its own skips SDL2's include paths and libraries. |
| Run or Debug is unavailable | Resolve the first CMake error, check compiler/debugger detection, then select the DeepPit CMake Application configuration. |
| SDL download fails | Check internet/proxy access to GitHub. Retry CMake configuration after access is restored. Keep certificate verification enabled. |
| Generator or compiler mismatch | Choose a new build directory after switching toolchains. Do not reuse an MSVC build directory for MinGW or vice versa. |
| SDL2.dll is missing | Run the executable in its build output folder with the DLL beside it; rebuild the DeepPit target if necessary. |
| VCRUNTIME140.dll or MSVCP140.dll is missing on another PC | An MSVC Release build needs the Microsoft Visual C++ x64 runtime. Install it from Microsoft's official site or build on that PC with the prerequisites above. Do not copy arbitrary DLLs from download sites. |
| Breakpoint never stops | Use the Debug profile, select DeepPit, and start Debug rather than Run. Close older game instances first. |
| cmake is not recognized | Install CMake with its PATH option and open a new terminal, or use CLion's bundled CMake through CLion. |

If it still fails, send the **first error and the lines immediately above it**
from the CMake or Build output, your CLion version, and a screenshot of the
Toolchains settings. The last line saying a build failed usually does not identify
the cause.

## Verification on the instructor machine

Verified on Windows x64 with Visual Studio Build Tools 2022 (MSVC 19.43),
CMake 4.0, and SDL2 2.30.12 on December 3, 2026:

- Release and Debug configurations compiled successfully.
- Both executables opened the title screen without startup errors in stderr.
- The instructor confirmed entering gameplay and moving with A/D in the Debug build.
- Debug symbols were generated as DeepPit.pdb.

CLion is not installed on the instructor machine, so attaching CLion's debugger
and stopping at a breakpoint remain checks to perform on the student's machine.
This is a startup and movement check, not a full playthrough.

## Controls

| Action | Keys |
| --- | --- |
| Start | Enter |
| Move | A / D or arrows |
| Jump | Space; hold for more height |
| Climb | W / S |
| Drop through planks | S + Space |
| Attack | J, Z, or left click |
| Roll | L, X, or Left Shift |
| Block | K, C, or right click |
| Take item or use door | E |
| Switch weapon | Q or 1–5 |
| Restart after death | R |
| Mute or quit | M / Esc |
