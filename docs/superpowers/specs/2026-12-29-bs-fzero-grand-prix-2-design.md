# BS F-Zero Grand Prix 2 support

Approved 2026-12-29 ("Switch cartridge"). Each ROM is its own game: its machines, courses, rules and menus.

## ROM
- The Satellaview dumps (GP2, Practice, and the h1C / h2C / t1 variants) are recognised by content: some have
  a blank title or a wrong region byte. They always run at 60 Hz.
- The tables are the European ones at other addresses. The loader copies them to the European addresses in
  `rawRom` once, so the race, audio and UI code read one layout. Only the course records are read in place.
- `[t1]` patches SNES code that this game does not run, so its cheat has no effect.
- One league (ACE) of five courses, four machines, and one recorded ghost run per course.
- The race clock adds 0.015 s per 60 Hz frame, as the cartridge does.

## Race
- The rules are unchanged. Practice adds the choice of rival machine, no rival, or the ghost.
- The ghost replays the recorded run (one record per two frames). It has no driver and touches nothing.

## Look and sound
- Four new hulls sculpted from the BS sprites.
- Sand Storm I / II reuse the Fire Field and Port Town slots with Sand Ocean's tiles: they are drawn as deserts.
- Title, league, spec and rival screens and the ghost time are drawn from the ROM. Music comes from the ROM.

## App
- Tab on the title screen switches between the F-Zero ROMs in `rom/`. Load ROM and drag-and-drop work too.
- Best laps are kept per cartridge. Practice shows the best race time of the course, or the ghost's.
- Finishing ahead of the ghost saves the run as the new ghost (`bs_ghost_<course>.bin` next to the best laps).
  A saved run is used only while it is faster than the one in the ROM.
- The race clock now stops at the finish line in both games. It used to run on during the glide.

## Checks
- All six dumps load. BS player physics is compared with recordings from an emulator. The European suite is unchanged.
- Tests skip when the BS ROM is absent, since ROMs are never committed.
