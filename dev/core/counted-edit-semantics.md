# Counted edit semantics

A count extends the scope of many Vim operations. Dot repeats apply each operation from the cursor and buffer left by the previous one. For example, on the penultimate line of a three-line file, `3dd` can remove the last two lines. Three successive `dd` commands can also remove the first line after the cursor clamps upward.

Transform generates a counted candidate directly. Collapsing a run of dots after search would require proving that the counted version leaves the same buffer and cursor in that particular state. The Neovim comparison covers the supported counted word and line edits. [Counted edit oracle](../../tests/Property/Primitives/Verify_CountedEdits.cpp)

The original implementation priority put counted `dd` first because whole-line deletion is common and cheap to simulate. Joins and word motions followed. Counted `D` was a lower priority.
