# TurnThem

A real-time 1v1 battlefield game built with Raylib. Set up artillery, deploy
a eight-card company as Supplies arrive, and destroy the opposing main
base. The fixed arena has mirrored deployment zones; ground never changes hands.

Working on a feature or fix? Start with the [contribution guide](CONTRIBUTING.md) to choose a branch, check your change, and open a pull request.

## Build Instructions

### Prerequisites
- CMake (version 3.16 or higher; CMake 4.x works)
- C++ compiler with C++17 support
- Git (for fetching ENet, and Raylib if it isn't installed)
- nlohmann-json (client only), e.g. `brew install nlohmann-json`

### Building the Project

1. Clone the repository:
   ```bash
   git clone https://github.com/munozr1/TurnThem.git
   cd TurnThem
   ```

2. Generate build files with CMake:
   ```bash
   cmake -S . -B build
   ```

3. Build everything (game client, server, test bot, tests):
   ```bash
   cmake --build build
   ```

4. Run the tests:
   ```bash
   ctest --test-dir build --output-on-failure
   ```

The build system will automatically download and compile Raylib if it's not already installed on your system.

## Playing

Start the game with `./build/TurnThem`.

- **Practice**: play against a bot on your own machine, no server needed.
- **Find Match**: connect to a server and get paired with the next player who is waiting.

Drag units and guns onto your half of the battlefield. Drag Signal Jam onto either half. Press Esc to leave a match.

- **Setup (20 seconds):** spend a separate allowance of 6 Supplies on starting
  artillery. Guns cost 3 each. Infantry is unavailable during setup; weapons
  remain idle and Supplies do not regenerate. Unspent setup allowance expires.
- **Combat (3 minutes):** each side starts with 5 Supplies and the same four
  cards in hand. Playing a card draws the displayed reserve and places the
  spent card at the back of your own queue. The initial reserves are Drum
  Team, Relay Pair, Axle Guard, then Signal Jam. Setup purchases and rejected drops keep
  the combat rotation intact.
- **Victory:** destroy the opposing 1,200-health main base. If both bases are
  destroyed on the same tick, or both survive the combat timer, the result is a
  draw. Leaving during setup cancels the match; leaving combat forfeits it.

### The starter company

| Card | Supplies | Field role |
| --- | ---: | --- |
| Cannon | 3 | Covers a straight firing lane. Place it during setup to guard an approach. |
| S-Cannon | 3 | Sweeps several angles and can intercept an off-center push. |
| Rifle Squad | 3 | Three riflemen screen a push and can overwhelm a lone Axle Guard. |
| Breach Rig | 5 | A slow tracked unit attacks emplacements and HQ. Give it an escort to keep defenders off it. |
| Drum Team | 3 | Its bursts hit enemy troops clustered around the impact. Spread out or send a single durable defender. |
| Relay Pair | 2 | Two fast scouts buy time or reinforce a push while cycling to the next card. |
| Axle Guard | 4 | A single specialist deals triple its normal hit to a Breach Rig. Several ordinary troops can overwhelm it. |
| Signal Jam | 2 | Mark either half of the field. After 0.6 seconds, enemy mobile units in the circle stop firing for 1.5 seconds. They can still move. |

The field cap is 24 mobile units per side. A formation needs space for every
member before it spends Supplies. Emplacement shells deal 35 damage to field
units and 12 to a fortified HQ. That gives defenders time to counter a push.

Artillery needs a free cell with clearance from other emplacements; the base
area is reserved. Infantry does not permanently occupy grid cells. Friendly
forces do not damage one another. Placement zones stay fixed throughout combat.

The Cannon is a wheeled field gun; the SCannon is a heavier rounded swivel emplacement. Both use chunky olive armor, worn steel barrels, and brass fittings. A blue marker identifies friendly artillery and a red marker identifies enemies, with a subtle tint and matching health-bar outlines. Both cannon types start with 100 health and lose 35 health per enemy shell, so three hits destroy them. Health bars shrink from green to yellow to red, and damaged artillery darkens. Friendly shells do not damage your weapons.

Shots trigger barrel recoil, recovery, a brief muzzle flash, and fading smoke. The chassis stays the same size throughout the animation, and cards and placement previews use the resting pose. These effects follow the existing simulation ticks; fire rates, SCannon sweep angles, projectile speeds, and damage are unchanged.

Shells cross empty ground and hit the first enemy artillery, soldier, or base
along their path. Destroyed artillery stops firing and frees its placement
space. Shells already in flight keep moving after their firing weapon is lost.

During combat, gain 1 **Supply** every 2.8 seconds up to 10, and resupply twice
as fast in the last minute. The olive-and-steel deployment tray shows costs,
pending orders, and available Supplies. Base health replaces territory scoring.

Client options:

| Option | Meaning |
|---|---|
| `--server host[:port]` | Server to use for Find Match. Defaults to `$TURNTHEM_SERVER`, then `127.0.0.1:7777`. |
| `--practice-side white\|black` | Which side you play in practice. Black sees the board rotated. |
| `--sim-lag S`, `--sim-jitter S` | Add artificial network delay (in seconds), for testing. |

## Running a server

The server pairs players first come, first served, and runs every match itself, so neither player can cheat or gets a latency advantage. It uses one UDP port and doesn't need Raylib:

```bash
./build/TurnThemServer --port 7777
```

Options: `--match-seconds`, `--countdown-seconds` (setup duration, default 20),
`--max-players`. It logs one line when each match starts and ends, and shuts down
cleanly on Ctrl-C.

To try it locally, start the server, then play against the test bot (or open two game windows):

```bash
./build/TurnThemBot --server 127.0.0.1:7777 --count 1
```

`TurnThemBot --count N --matches M` also works as a load and soak test. It exits
non-zero if a client's battle checksum disagrees with the server. Checks cover
the grid, artillery health, main bases, and infantry state.

### On a Linux VPS

Build only the server; this needs no graphics libraries:

```bash
cmake -S . -B build -DTURNTHEM_BUILD_CLIENT=OFF -DTURNTHEM_BUILD_TESTS=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build --target TurnThemServer
```

Then:

1. Open UDP port 7777 in the firewall.
2. Install `deploy/turnthem-server.service` (edit the paths and user inside it).
3. Start the service:
   ```bash
   sudo cp deploy/turnthem-server.service /etc/systemd/system/
   sudo systemctl enable --now turnthem-server
   journalctl -u turnthem-server -f
   ```
4. Point players at it with `--server your.host.name` or `TURNTHEM_SERVER=your.host.name`.

Players need the same game version as the server. A mismatched client is told so when it connects.

## Artillery art

`art/artillery_source.png` is the generated three-column, two-row source sheet (rest, recoil, recovery; Cannon above SCannon). To repack its frames into the existing atlas, run `python3 tools/pack_artillery.py` with Pillow installed. The game uses the checked-in PNGs directly; Python and Pillow are not build dependencies. Keep the fixed frame canvases and pivot positions when replacing the artwork.
