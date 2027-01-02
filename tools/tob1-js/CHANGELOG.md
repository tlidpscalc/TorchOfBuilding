# Changelog

## 0.2.6

- Types: `Build.season`: the season of the game data the build was last saved with, as `"SS14"`, which builds and codes made
  by TorchOfBuilding 0.15.3 on carry (docs/build-format.md §3). Read a build without it as SS14. Decoding is unchanged.

## 0.2.5

- Types: `Build.versions` (`BuildVersion`, `PatchOperation`): the build's earlier releases, oldest first (Build
  Snapshots in the app), which codes made by TorchOfBuilding 0.15.0 on can carry (docs/build-format.md §17). Every
  version after the first is a JSON Patch from the one before. A reader that ignores them shows the build as it is
  now. Decoding is unchanged.
- Types: `Build.name_ids` (`NameIds`): the game's ids of the names the build uses, by kind, so a renamed skill or item
  is still found, which codes made by the TorchOfBuilding release after 0.14.2 carry (docs/build-format.md §3).
  Decoding is unchanged.
- Types: `ReportedIds.items[].sections`: where each of a worn item's lines comes from (`base` for a weapon's base
  stats, `base_affix`, `prefix`, `suffix`, a legendary's `implicit`, `legendary`, `choice`, ...) and its place in the
  craft block, which codes made by the TorchOfBuilding release after 0.12.5 carry (docs/share-code-format.md).
  Decoding is unchanged.

## 0.2.4

- Types: `ReportedLoadout.ids` (`ReportedIds`): the game's ids of what each loadout holds (hero, traits, skills and
  supports, Pactspirits and Fates, talents, slate talents, worn items' bases, legendaries, crafted affixes and
  legendary lines), which codes made by
  the TorchOfBuilding release after 0.12.0 carry (docs/share-code-format.md). Decoding is unchanged.

## 0.2.3

- Types: `Build.notes` (`Notes`): the Notes tab's notes, one small HTML string per editing tab, which codes made by
  TorchOfBuilding 0.12.0 on carry (docs/build-format.md). Untrusted HTML: sanitise before rendering. Decoding is
  unchanged.

## 0.2.2

- Types: `Build.reported` (`Reported`, `ReportedLoadout`, `ReportedSummary`): the app's DPS and stat summary for each loadout, which codes made by
  TorchOfBuilding 0.11.2 on carry (docs/share-code-format.md). Decoding is unchanged.

## 0.2.1

- **Fix:** the zlib Adler-32 is read from the 4 bytes right after the deflate data. 0.2.0 searched the whole input
  for it, so a wrong checksum followed by trailing bytes that ended with the right one was accepted (zlib, and so
  TorchOfBuilding, refuses it).
- Conformance set: `bad-checksum-trailing` (that case) and `bad-base64-length-build` (a dangling base64 character
  around a real build: accepted in both modes). Both suggested by another TOB1 tool's developer.

## 0.2.0 (unreleased)

After review by TorchOfBuilding's developer:

- **Strict by default**, like TorchOfBuilding after 0.10.0: the declared length must equal the JSON's length and
  not be 0 (`bad-length`), codes over 256K characters are refused before decoding (`too-long`, `MAX_CODE_CHARS`),
  and an object needs a build field (`requireBuildField` now defaults to true).
- `{ compat: "0.10.0" }` keeps the 0.10.0 reading: the declared length as a hint, no code length limit, no
  build-field check.
- In "0.10.0" mode a declared length over 16 MiB is only a hint too (the inflated JSON is still capped).
- A dangling last base64 character (a 4n+1 length) is dropped, as Qt does, instead of refusing the code.
- `+` and `/` are refused in both modes (Qt's URL-safe base64 refuses them). `=` padding is still accepted.
- `slateCells`: a Space Rift is read at rotation 0 whatever is stored, and `shape: "Z"` as `S` with `flip`
  toggled.
- Package `@gdefiled/tob1`, ready for npm: repository, homepage and bugs point at TorchOfBuilding;
  author Snoopiisz, contributor Gdefiled.
- Conformance set version 2: each case gives its result in both modes; new cases for a declared length of 0, a
  code over 256K characters, Space Rift and Z slates; `conformance/run.py --mode`.

## 0.1.0

First version.

- `decode(code, options)` / `encode(build)` for TOB1 share codes. Reads as permissively as TorchOfBuilding
  0.10.x: whitespace dropped, the declared length only a hint, trailing bytes after the zlib stream ignored,
  `=` padding and the standard base64 alphabet accepted. Safe: 16 MiB cap checked before and during inflation
  (zlib bombs stop at the limit), Adler-32 checked, the result is always a JSON object; `requireBuildField`
  option. Never throws.
- Divinity slate placement from TorchOfBuilding's `slate-placement.md`: `shapeCells`, `onBoard`,
  `placementOf`, `slateCells`, Nether King (`netherKingCells`, `netherKingRotation`, `netherKingAnchors`),
  and the game log (`gameIndexCell`, `gameCells`, `fromGameLog`).
- TypeScript types for the build JSON of `build-format.md`, with unknown fields allowed.
- Conformance set in `conformance/` (32 share-code cases, slate cases) for any TOB1 implementation.
- ESM and CommonJS builds with type definitions; one dependency, fflate.
