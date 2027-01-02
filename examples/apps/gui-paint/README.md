# Born GUI Paint + Bounce

Sample desktop app for the `gui` module (Born 2.13.0): layout
containers (`gui.row` / `gui.col` / `gui.add`), a PNG image
(`gui.loadImage` / `gui.image`, decoded in Born), a menu bar
(`gui.menu` / `gui.menuItem` / `gui.menuClicked`), a 16 ms timer
(`gui.timer` / `gui.timerFired`), and a pixel canvas
(`gui.canvas` and friends) with mouse drag and key events — all in
the one poll-event loop, no callbacks.

Paint mode: drag on the canvas; color from the toolbar buttons or
the Color menu. Bounce mode (Game menu): keep the ball up with the
paddle, moved by the mouse or the Left/Right arrow keys.
File > Quit (or the window close button) exits.

Build and run from this folder (so `logo.png` is found):

```sh
born build main.born -o gui-paint          # Linux (needs libX11.so.6)
./gui-paint

born build main.born --target windows -o gui-paint.exe
gui-paint.exe
```

The Windows build is a GUI-subsystem executable (no console window).
On Linux the program links `libX11.so.6` only because it imports
`gui`; console programs stay fully static. Screenshots:
`screenshot-linux.png` (Xvfb) and `screenshot-windows-wine.png`
(Wine); a physical Windows PC run is still to do.
