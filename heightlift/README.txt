Nimbus
======

A small SteamVR add-on. It lifts your head and both hands by the same amount, so you are taller in
every game and your arms keep their real length. The lift fades out as your head goes down (full
with your head 1.5 m or more above the floor, none at 0.95 m), so when you bend down to your real
floor your hand still reaches the game's floor.

This is a hobby experiment. It was load-tested with a Rift CV1 only, NOT on a Valve Index. If
SteamVR misbehaves, run Remove.bat and everything is back to normal.

What you need
  - SteamVR installed and started at least once, with room setup done (standing, floor set).
  - Windows 64-bit. Microsoft Visual C++ 2015-2022 x64 runtime (most gaming PCs have it).

Install
  1. Unzip the whole folder somewhere permanent. Do not move or delete it afterwards: the driver is
     loaded from that folder.
  2. Close SteamVR.
  3. Double-click Install.bat. If Windows says "Windows protected your PC", click More info, then
     Run anyway: the files are not signed.
  4. Start SteamVR.

Choose the profile
  1. Open Nimbus.exe. It shows only a status line.
  2. Double-click the "Nimbus" header. The window grows and shows the Profile section.
     Double-click the header again to hide it.
  3. Set "Baseline" to your own real height once.
  4. Click a "Profile" value (5'7 to 6'1, or Default for no change).
  It takes effect at once, while SteamVR runs, and is remembered. You can close the window.

Remove
  Close SteamVR, double-click Remove.bat.
  If the installer had to change a setting, your settings from before are kept as
  steamvr.vrsettings.cv1-touch-controllers-backup next to steamvr.vrsettings.

Things to know
  - Crouching feels faster than real between head heights 1.5 m and 0.95 m: that is the fade.
  - If a game has its own height calibration, redo it standing after choosing a profile.
  - After a new room setup, restart SteamVR.
  - If your hand ends up above or below the game's floor when it is on your real floor, tell the
    person who gave you this: one sign in the floor maths may be wrong for lighthouse tracking.
  - It changes what SteamVR tells games about your body. Some multiplayer games do not allow
    that; check the game's rules before you use it there.
  - Other drivers that also edit poses (OpenVR Space Calibrator and similar) may clash with it.
