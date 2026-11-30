# TurnThem

A real-time 1v1 battlefield game built with Raylib. Set up artillery, deploy
three-soldier rifle squads as Supplies arrive, and destroy the opposing main
base. Infantry captures ground for forward artillery and reusable trenches;
tactical orders and contested supply drops keep the front moving.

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

Drag a card from the deck onto eligible ground. The placement overlay shows
controlled ground, contested cells, and areas cut off from supply. Press Esc to leave a match.

- **Setup (20 seconds):** spend a separate allowance of 6 Supplies on starting
  artillery or trenches. Guns cost 3 each and trenches cost 2. Infantry is unavailable during setup; weapons
  remain idle and Supplies do not regenerate. Unspent setup allowance expires.
- **Combat (3 minutes):** both sides start with 5 live Supplies. Deploy guns or
  a **Rifle Squad**, or dig a **Trench** while your existing forces fight automatically.
- **Rifle Squad:** one card costs 3 Supplies and deploys three soldiers. Each
  advances toward the enemy HQ, stops within rifle range of an encountered
  enemy, attacks until it is defeated, then moves on. Soldiers have individual
  health and navigate around fixed emplacements at 35 pixels per second.
  Reinforcements deploy only in your four rear rows. Each side can field up to 24
  living soldiers; a blocked formation or full unit limit rejects the whole card
  without spending Supplies.
- **Ground control:** each side starts with four rear rows. Living infantry
  captures cells within 60 pixels after two seconds of uncontested presence.
  Multiple soldiers do not speed capture up. Opposing infantry contests the
  area and freezes capture; completed control persists when troops move on.
  New artillery and trenches require your controlled, uncontested ground with
  a connected route back to HQ. Existing guns keep fighting if cut off.
- **Trench:** costs 2 Supplies, spans three horizontal cells, and takes three
  seconds to dig. Digging pauses when contested or cut off; losing the anchor
  before completion cancels it. Completed trenches remain for either side to
  capture and reuse. Up to three nearby soldiers automatically enter free
  slots, even when no enemies are nearby, and defend the trench until released.
  **Tap an occupied friendly soldier once to send that soldier back into battle.**
  This is free and needs no command card or keyboard. The soldier walks out
  and bypasses that trench until clear of it, so it cannot immediately hop back
  in. Cover faces the opposing HQ and
  reduces frontal rifle damage by 50% and shell damage by 25%; flank and rear
  hits deal full damage. Soldiers must physically reach a slot to gain cover.
- **Victory:** destroy the opposing 1,200-health main base. If both bases are
  destroyed on the same tick, or both survive the combat timer, the result is a
  draw. Leaving during setup cancels the match; leaving combat forfeits it.

The lower deck row holds four tactical command cards throughout combat. Tap
one, then tap the battlefield. Desktop hotkeys are optional; arrow keys move the
target and Enter confirms; right-click cancels. Deployment cards stay in the
upper row. Commands spend the same Supplies as reinforcements and have their
own cooldowns, so timing a push competes with deploying another squad.

| Command | Key | Cost | Effect | Cooldown |
|---|---|---|---|---|
| Smoke | Q | 2 | A 70-pixel smoke screen blocks rifle and SCannon sight for both sides for 6 seconds. Point-blank fighting and shells already in flight still work. | 8 seconds |
| Assault | W | 1 | Infantry in the open within 120 pixels gains 60% movement speed and faster rifle fire for 6 seconds. | 8 seconds |
| Hold | E | 1 | Infantry in the open within 120 pixels defends its position for 10 seconds. | 4 seconds |
| Rally | R | 1 | Infantry within 180 pixels moves to the marked point in a spread formation, then defends it for the remainder of the 8-second order. | 4 seconds |

Orders replace the affected soldiers' previous orders; troops resume their
normal advance when an order expires. Commands need nearby living friendly
infantry, except Smoke. Rally destinations must be passable. Invalid commands
do not spend Supplies or start a cooldown. Orders affect troops in the open;
they do not pull soldiers out of trenches. Encountering a nearby available
trench takes priority over an order. Tap a garrisoned soldier to release it.

**Supply drops:** the first landing is announced 10 seconds into combat, with
a 4-second warning. Keep living infantry within the marked 60-pixel area for
3 seconds to claim 2 Supplies, capped at 10. Opposing infantry freezes the
claim; leaving an empty area resets progress. Crates expire after 25 seconds.
Later drops rotate between midfield lanes. The practice bot contests drops
and uses the same tactical commands as the player.

Artillery needs a free cell with clearance from other emplacements; the base
area is reserved. Infantry does not permanently occupy grid cells. Friendly
forces do not damage one another. Trenches remain passable and cannot overlap
artillery, other trenches, or troops when first placed. Living enemy guns and
bases must be destroyed before infantry can capture their occupied cells.

The Cannon is a wheeled field gun; the SCannon is a heavier rounded swivel emplacement. Both use chunky olive armor, worn steel barrels, and brass fittings. A blue marker identifies friendly artillery and a red marker identifies enemies, with a subtle tint and matching health-bar outlines. Both cannon types start with 100 health. Cannon fires straight ahead every half second for 35 damage. SCannon stays idle until an enemy soldier, gun, or HQ enters its 200-pixel range, then swivels to engage. It fires three 25-damage rounds 0.2 seconds apart, followed by 0.8 seconds of recovery. Health bars shrink from green to yellow to red, and damaged artillery darkens.

Shots trigger barrel recoil, recovery, a brief muzzle flash, and fading smoke. The chassis stays the same size throughout the animation, and cards and placement previews use the resting pose. These effects follow actual authoritative shots, including SCannon's idle periods.
Rifle tracers, impact dust, destruction bursts, and fading scorch marks follow
confirmed combat events. Smoke clouds, parachutes, capture rings, and troop
order markers show the tactical state directly on the field.

Shells cross empty ground and hit the first enemy artillery, soldier, or base
along their path. Destroyed artillery stops firing and frees its placement
space. Shells already in flight keep moving after their firing weapon is lost;
SCannon shells expire at its range boundary.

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
ground control and supply, artillery activity and health, main bases, infantry,
trench construction and occupancy, tactical orders, smoke, and supply drops.
Clients and servers must both use protocol version 7 for these rules.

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
