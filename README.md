# Mr. Jack Pocket for Gamebuino Classic

A Gamebuino Classic (Arduino/ATmega328) port of **Mr. Jack Pocket**, the 2-player
deduction game by Bruno Catala & Ludovic Maublanc.

Mr. Jack glides through the dark streets of Whitechapel, pursued by Holmes,
Watson and their dog Toby. Over at most 8 turns the Investigator tries to
unmask Mr. Jack among the nine suspects while Mr. Jack collects hourglasses
to stay unseen.

- Rules: [doc/rules.md](doc/rules.md)

> Early stage — the project is scaffolded (stubs only), no game logic yet.

## Build & Run

Requires [arduino-cli](https://arduino-cli.dev) with the `arduino:avr`
platform and the Gamebuino library.

```sh
cd src/gamebuino
make all      # compile → bin/MJP.HEX
make sim      # build + launch the Simbuino4Web simulator (not included)
```

Copy `bin/MJP.HEX` to the Gamebuino Classic SD card.

## Tests

Host-side tests will compile the same `core.cpp` the sketch uses; see
[tests/README.md](tests/README.md).

## Credits

- Original game design: Bruno Catala & Ludovic Maublanc
- Gamebuino port and implementation: see the git history