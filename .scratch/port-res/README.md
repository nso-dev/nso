# PC port window-size patches for Git Hubber

These patches are against the nso-dev libultraship tags NSO already pins.

- libultraship-nso-20261201-starship-window-size.patch
  Apply on nso-dev/libultraship at 1365f161 / tag nso-20261201 (Starship's pin).
- libultraship-nso-20261201b-spaghettikart-window-size.patch
  Apply on nso-dev/libultraship at tag nso-20261201b (SpaghettiKart's pin).

They stop the embed path from forcing a 640x480 hidden window. The window
follows NSO_WINDOW_WIDTH / NSO_WINDOW_HEIGHT (set by NSO when a port starts
or the window is resized). The default picture keeps the port's native N64
aspect, centered in that window. Internal render size is capped at the
host window. After these are pushed and tagged, the Starship and
SpaghettiKart ports need a rebuild so the new libultraship is linked.

# Follow-up: file-scope NsoLusEmbedHost (against the tagged trees)

The window-size patches were pushed as tags nso-20261201c (Starship) and
nso-20261201d (SpaghettiKart). Those tags do not compile: NsoLusEmbedHost
was declared with extern "C" inside member functions. These follow-ups
move that declaration to file scope.

- libultraship-nso-20261201c-starship-embed-host-decl.patch
  Apply on nso-dev/libultraship tag nso-20261201c (Starship pin, 9f9a290):
  patch -p1 < this file
- libultraship-nso-20261201d-spaghettikart-embed-host-decl.patch
  Apply on nso-dev/libultraship tag nso-20261201d (SpaghettiKart pin, 26928b8):
  patch -p1 < this file
