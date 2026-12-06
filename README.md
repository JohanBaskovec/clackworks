# Clackworks

A 2D game about building computers, played through computing history: from
doing sums by hand in the 1930s, through relays, vacuum tubes, transistors and
integrated circuits, to a computer of your own design running an assembler you
wrote for it. See [design.md](design.md).

**Status:** early development: the first playable slice (milestone M3b). Do
sums by hand for customers, hire human computers, buy relays, build circuits on
the drawing board for grants, then build a relay adder and have an operator run
it for pay. The economy numbers are placeholders.

## Building

Needs CMake ≥ 3.21 and a C17 compiler (GCC, Clang or MSVC). The game uses
SDL3: an installed SDL3 is used if CMake finds one, otherwise SDL 3.4 is
downloaded and built with the game. On Linux that needs SDL's build
dependencies (X11/Wayland, ALSA/PulseAudio headers; see
.github/workflows/ci.yml for a Debian/Ubuntu list). `-DCLACK_GUI=OFF` builds
the headless binary only.

```bash
cmake --preset debug
```

```bash
cmake --build --preset debug
```

```bash
ctest --preset debug
```

Other presets: `asan` (AddressSanitizer + UBSan, GCC/Clang; headless only),
`release`, `ci` (warnings are errors).

## Playing

```bash
./build/debug/clackworks
```

The career is saved in your user data folder (on Linux,
`~/.local/share/clackworks/clackworks/career`) when you quit or press Ctrl+S.
To play in another folder, give it: `clackworks my-career`.

## Headless protocol

`clackworks --headless` reads one JSON request per line on stdin and writes one
JSON response per line on stdout (design.md §11):

```bash
echo '{"id":1,"cmd":"commands.list"}' | ./build/debug/clackworks --headless
```

A short session: write a chip as `.chip` text, put it on the bench, drive it
and read it back (tests/protocol/design.in is a longer one).

```
{"id":1,"cmd":"chip.write","args":{"text":"chip INV\n  pin in A\n  pin out Y\n  part VDD v\n  part GND g\n  part PMOS p\n  part NMOS n\n  net a = A, p.G, n.G\n  net y = Y, p.B, n.A\n  net vdd = v.P, p.A\n  net gnd = g.P, n.B\nend\n"}}
{"id":2,"cmd":"sim.open","args":{"chip":"INV"}}
{"id":3,"cmd":"power.on"}
{"id":4,"cmd":"probe.pins.set","args":{"pins":{"A":1}}}
{"id":5,"cmd":"sim.run","args":{"settle":true}}
{"id":6,"cmd":"probe.read","args":{"path":"Y"}}
```

## Layout

| Folder | Contents |
|---|---|
| `core/` | libclack: simulator and game rules (pure C17, no SDL) |
| `api/` | command layer and protocols, shared by every client |
| `app/` | the `clackworks` binary |
| `tests/` | unit tests (`tests/unit`) and protocol tests (`tests/protocol`) |
| `third_party/` | vendored libraries (cJSON) |

## Licence

MIT — see [LICENSE](LICENSE). Bundled libraries keep their own licences
(cJSON: MIT).
