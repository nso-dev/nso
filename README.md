# NSO

NSO is a Nintendo Switch Online-style frontend for playing games.

This repository does not include ROMs or copyrighted art. You must supply your
own legally obtained ROMs.

## Build

You need a C23 compiler (GCC 14+ or Clang 18+) and
[raylib](https://www.raylib.com/) 6.0 or newer.

```
git clone https://github.com/nso-dev/nso.git
cd nso
cc -std=c23 -O2 -Wall -Wextra -Werror -o nobuild nobuild.c
./nobuild
```

## Run and play

```
./nso
```

1. Open **Downloads** and download a system (for example NES).
2. Put your ROMs in that system's `roms/` folder, for example
   `systems/nes/roms/`.
3. Open the system from the main menu, pick a game and start playing.
