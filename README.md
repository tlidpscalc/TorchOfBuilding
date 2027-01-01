# TorchOfBuilding

## An offline build planner and DPS calculator for Torchlight Infinite

Join the TorchOfBuilding Discord at https://discord.gg/t8htdDwbqK to discuss about the app, post findings and be notified when a new version releases. 

<p align="center">
  <a href="https://tob-feedback.torchofbuilding.workers.dev/download/windows"><img alt="Download Windows" src="docs/buttons/download_windows.svg" height="64" /></a>
  <a href="https://tob-feedback.torchofbuilding.workers.dev/download/linux"><img alt="Download Linux" src="docs/buttons/download_linux.svg" height="64" /></a>
</p>
<p align="center">
  <a href="https://ko-fi.com/torchofbuilding"><img alt="Support on Ko-fi" src="docs/buttons/support_kofi.svg" height="48" /></a>
</p>

<p float="middle">
  <img alt="Summary tab: a whole build at a glance, with its DPS and defences" src="docs/screenshots/summary.png" width="98%" />
</p>
<p float="middle">
  <img alt="The Summary tab in the Crimson theme" src="docs/screenshots/summary_crimson.png" width="48%" />
  <img alt="The Summary tab in the Arctic theme" src="docs/screenshots/summary_arctic.png" width="48%" />
</p>

> **Alpha.** TorchOfBuilding is in active development. Numbers are checked against in-game dummy runs where we
> can, but some mechanics are still being worked out. If something looks wrong, please
> [report it](#reporting-bugs-and-sharing-builds).

### Features

* Plan and test in-game builds:
  * Hero traits and Hero Memories, with their Revival
  * Talent pages, core talents, prisms and Inverse Image
  * Divinity Slates, with an optimizer
  * Pactspirits, their nodes and Fates
  * Followers, Synthetic Troops and Spirit Magi
  * Active and passive skills, supports and Activation Medium
  * Gear, with an in-game-style Crafter (affix tiers, corrosion, legendaries, Vorax)
  * A Summary tab that shows the whole build at a glance
* See what a build does:
  * DPS for the main skill, or several skills added up ("Full DPS")
  * A character sheet like the game's, with every stat's sources
  * The full calculation, step by step
  * The affixes left out of the DPS, each with the reason
  * Defences: the biggest hit of each type you survive, damage over time, recovery, and what your Minions survive
  * A training dummy that plays a fight hit by hit and reads it as the game's meter does, with buff and debuff uptime
* Test it on a Netherrealm map:
  * DPS, kill time and toughness in town against on the map, and what each affix, Compass and Probe does on its own
  * **Follow my game** fills the map in as you enter one
* Find upgrades:
  * **Find upgrades** looks for the gear affixes, legendaries and supports that raise your DPS most together. Hero
    Memories, Pactspirits and talents can be included too
  * Rules keep your resistances, Life or other defences while it searches, and it can show what a craft costs on average
  * Hover a talent, item, Pactspirit node or support to see what it is worth in DPS
  * The crafting windows and skill lists show the DPS of each pick
  * Stat weights for common affixes, and what each part of the build adds
* Keep and share builds:
  * Build Loadouts: variations of one build, switched in one click
  * Build Snapshots: the build as it was at each step, all in one share code, to look at, compare or copy
  * Share codes: a whole build as one line of text to paste in a chat
  * Short build links, made and stored by [TLI Companion](https://tlicompanion.com)
  * Notes for each part of the build, saved and shared with it
  * Undo and redo, autosave, backups and crash recovery
* Import your character, or single items you price-check, [from the game](#importing-from-the-game)
* Hover the game's keywords in any text to read what they mean
* English, Simplified Chinese and Russian
* Nine themes, from the game's own look to light and OLED black, and an adjustable interface size
* Works offline; checks GitHub for new versions and updates itself

<p float="middle">
  <img alt="Upgrades tab: sets of changes that raise DPS most together" src="docs/screenshots/upgrades.png" width="32%" />
  <img alt="Netherrealm tab: the build in town against on a map" src="docs/screenshots/netherrealm.png" width="32%" />
</p>
<p float="middle">
  <img alt="Talents tab with the character sheet" src="docs/screenshots/Talents.png" width="48%" />
  <img alt="Divinity Slates board" src="docs/screenshots/slates.png" width="48%" />
</p>
<p float="middle">
  <img alt="Hero traits and Hero Memories" src="docs/screenshots/hero.png" width="48%" />
  <img alt="Pactspirits page" src="docs/screenshots/pactspirits.png" width="48%" />
</p>
<p float="middle">
  <img alt="Crafter with a wand's affixes" src="docs/screenshots/crafter.png" width="63%" />
  <img alt="Item card with what the item is worth in DPS" src="docs/screenshots/Item%20Hover.png" width="33%" />
</p>
<p float="middle">
  <img alt="Advanced Dummy with its DPS chart and buff timeline" src="docs/screenshots/Dummy.png" width="48%" />
</p>

## Download

[Download the latest zip](https://tob-feedback.torchofbuilding.workers.dev/download/windows), or pick a version on the
[Releases page](https://github.com/tlidpscalc/TorchOfBuilding/releases), unzip it anywhere and run `TorchOfBuilding.exe` (Windows 10 or 11, 64-bit). No installer is needed.

On Linux, [download the latest `-linux-app-x64.tar.gz`](https://tob-feedback.torchofbuilding.workers.dev/download/linux) instead, unpack it anywhere and run `TorchOfBuilding` in
it (64-bit; Ubuntu 22.04, Debian 12, Fedora, SteamOS 3 or newer). It appears about 20 minutes after a release. The
`-linux-x64.zip` beside it is only the command-line calculator for other tools.

The app looks for a new version once a day (**Settings → General → Check for updates on start**) and on
**Help → Check for updates**. Updating keeps your builds: new builds are saved in `Documents\TorchOfBuilding`,
outside the app's folder. Example builds are in `data\builds` (**File → Open**).

## Importing from the game

**Import / Share → Import from game...** reads your character from the game's own log file:

1. Log in to the character in Torchlight Infinite (the game writes it to its log at login).
2. In TorchOfBuilding, choose **Game folder...** and pick the folder Torchlight Infinite is installed in.
3. Tick the parts to import (hero, talents, slates, Pactspirits, skills, gear) and press **Import**.

The log stays on your PC. Anything the import could not read is listed on the tab it belongs to. The log sometimes leaves certain elements out. It's highly recommended you do one quick pass after every import.

### Single items

With TorchOfBuilding open, price-check an item in game. Then press **Import from game...** on the Gear, Slates or
Follower tab, or in a Hero Memory inventory, and tick the ones you want. Gear, Hero Memories, slates and follower
skills come in with their affixes. The list lasts until you close the app.

## Languages

**Settings → General → Language** switches the app to Simplified Chinese or Russian after a restart. Builds, share codes
and DPS are the same in every language. Both translations are drafts and a few texts are still in English: **Suggest a
better translation...** in the same place sends a better wording.

## Reporting bugs and sharing builds

* **Help → Report a bug** sends a report as a public
  [GitHub issue](https://github.com/tlidpscalc/TorchOfBuilding/issues), with your build and a picture of the
  window if you tick them. You can also open an issue yourself.
* **Settings → Privacy → Share builds to improve the calculator** (off unless you say yes) sends saved and imported builds
  with the affix lines the calculator cannot read yet.

[PRIVACY.md](PRIVACY.md) shows you what data is being collected so you can decide to opt-in.

## Community

Questions, build talk and new versions on the [TorchOfBuilding Discord](https://discord.gg/t8htdDwbqK) (also
**Help → Join the Discord**). Bug reports from the app and each new release are posted there too.

## Changelog

What changed in each version: [PATCH_NOTES.txt](tools/release/PATCH_NOTES.txt), also on each
[release](https://github.com/tlidpscalc/TorchOfBuilding/releases).

## Upgrade sets from the command line

`tob_coverage data --upgrades request.json` runs the Upgrades tab's search on options you list yourself, so another
tool can use it without the app. It reads one JSON object (a build, the changes to try as JSON Patches of that build,
rules, `max_changes`, `seconds`; `-` reads the standard input) and prints the best sets as JSON, with each change's
gain alone and what the set loses without it. `--threads <n>` sets the threads (1 without it). The fields are at the
top of [`tools/coverage/upgrades_json.h`](tools/coverage/upgrades_json.h).

## Building from source

See [BUILDING.md](BUILDING.md) for the toolchain, build and test commands, and where the game data comes from
([tlidb.com](https://tlidb.com)).

## Licence

TorchOfBuilding is free software under the [GNU General Public License v3.0](LICENSE).

TorchOfBuilding is a fan-made tool. It is not affiliated with or endorsed by XD or the makers of Torchlight
Infinite. Torchlight Infinite, its names and its art belong to their owners.
