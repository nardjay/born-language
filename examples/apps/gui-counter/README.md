# Born GUI Counter

Sample desktop app for the `gui` module (Born 2.5.0): a dark window
with a label, buttons, a text input, a checkbox, and a list, driven
by the poll-event loop. No callbacks — your code checks
`gui.clicked(id)` / `gui.changed(id)` after each `gui.poll()`.

Build and run:

```sh
born build main.born -o gui-counter        # Linux (needs libX11.so.6)
./gui-counter

born build main.born --target windows -o gui-counter.exe
gui-counter.exe
```

The Windows build is a GUI-subsystem executable (no console window).
On Linux the program links `libX11.so.6` only because it imports
`gui`; console programs stay fully static.
