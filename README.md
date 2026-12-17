# Midnight Skewer

A chaotic night-market stall survival game built in C++17 and Raylib.

## Download (Windows)
- **[Download Midnight Skewer v1.0.0 (.zip)](https://github.com/Le-Curry/midnight-skewer/releases/download/v1.0.0/Midnight.Skewer_v1.0.0-Windows.zip)** — direct download for Windows
- **[Latest Release Page](https://github.com/Le-Curry/midnight-skewer/releases/latest)** — always links to the newest version

1. Extract the entire `.zip` folder (keep `midnight_skewer.exe` and all `.dll` files together).
2. Double-click **`midnight_skewer.exe`** to play.
   *(If Windows Defender SmartScreen flags it as unsigned, click **More info → Run anyway**.)*

## Controls
- **[1]-[8]** or click buttons: Add ingredients to your tray
- **[Backspace]**: Trash your tray
- **Click SERVE**: Deliver the order (order of items doesn't matter)
- **[F11] / [Alt+Enter]**: Toggle fullscreen / windowed
- **[Esc]**: Exit

## Building on Windows (MSYS2 UCRT64)
1. Install GCC and Raylib in MSYS2 UCRT64:

   ~~~bash
   pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-raylib
   ~~~

2. Compile:

   ~~~bash
   g++ -std=c++17 main.cpp -o midnight_skewer.exe -lraylib -lopengl32 -lgdi32 -lwinmm -mwindows
   ~~~

3. (Optional) Copy the required `.dll` files into the same folder for a standalone double-clickable app:

   ~~~bash
   cp -v $(ldd midnight_skewer.exe | awk '/\/ucrt64\/bin\//{print $3}') .
   ~~~
