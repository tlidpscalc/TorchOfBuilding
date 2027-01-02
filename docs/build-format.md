# TorchOfBuilding build format (TOB1)

This is the one document another planner needs to read and write TorchOfBuilding builds. It covers:
- the share code
- the build JSON inside it
- which fields the calculation reads and which only the app's editors read
- what a writer must fill in
- what survives a round trip

It was written for TorchOfBuilding 0.10.x (2026-12-03) and has gained each field added since, up to 0.15.3; a newer
field says which release it came with. The code is the authority: where this page and the app
disagree, the app is right and this page is the bug.

Related pages:
- [share-code-format.md](share-code-format.md): byte-level code layout, with tested Python and JavaScript
  encoders and decoders.
- **JavaScript:** [`@gdefiled/tob1`](https://www.npmjs.com/package/@gdefiled/tob1) on npm (source in
  [`tools/tob1-js`](../tools/tob1-js/), MIT, written by TLI Companion's developer). It decodes and encodes codes
  as the app does, places slates by [slate-placement.md](slate-placement.md), and has types for this build JSON.
  Its conformance set (`tools/tob1-js/conformance/`) holds share code and slate test cases any language can run.

## 1. The share code

```
TOB1:<base64url, no padding>( <JSON length: uint32 big-endian> <zlib stream, level 9, of the UTF-8 JSON> )
```

- **Tag:** `TOB1:`. The `1` versions the code layout, not the JSON.
- **Whitespace:** readers drop all whitespace first; pasted codes get wrapped.
- **The JSON:** one object, exactly the build file the app saves.
- **What the app refuses:**
  - a code that does not decode
  - a declared length over 16 MB, or one that differs from the inflated JSON's
  - a code over 256K characters
  - an object with none of the build fields in §3; a new empty build holds `skills`, `items` and `config`
- **What a code holds:** a code from the app is a "settled" build (§2). One from another tool is whatever that
  tool wrote.
- **Short links:** the app also opens TLI Companion build links (`https://tlicompanion.com/b/<id>`) by fetching
  `/b/<id>.tob1`, and its Share as link makes one. The API is documented at
  [tlicompanion.com/api#builds](https://tlicompanion.com/api#builds).
- **Open in TorchOfBuilding (Windows):** a web page can open a build in the app with a link:
  - `torchofbuilding://import/<id>`: an 8-character TLI Companion build id; the app fetches
    `https://tlicompanion.com/b/<id>.tob1`. Use this form: it stays short.
  - `torchofbuilding://import/TOB1:<code>`: a whole share code. Windows cuts a command line past about 32,000
    characters, so long codes may not arrive; prefer the id.

  The scheme and the word `import` are read case-insensitively; a trailing `/` is ignored, and the id or code may be
  percent-encoded. The build opens as a new, unsaved build (the app asks first if the open one has unsaved changes);
  if the app is already open, that window takes it. The app registers the scheme for the current Windows user each
  time it starts (Settings → General → Open torchofbuilding:// links from websites; off removes it), so a link does nothing
  until the app has been started once. Nothing is installed system-wide.

## 2. Two layers: what the engine reads, and what the editors keep

**The engine works only from text lines.** Gear, Pactspirits, memories, slates, prisms and special supports
all reach the calculation as in-game modifier lines in English, worded exactly as the game (and tlidb) shows
them. The engine's parser turns those lines into stats.

**Beside the lines, the app keeps editor fields.** These are the player's picks: crafting tiers, roll values,
memory affixes, prism texts. The app's editors rebuild the lines from the picks, but only at certain times:

| Derived field | Rebuilt when a build is **opened** | Rebuilt only when that part is **edited** |
|---|---|---|
| `traits.nodes` (from `picks`) | yes | |
| `items` (from `inventory` + `equipped`), or `inventory` (from `items`) | yes | |
| slate `effective_lines`, `status`, `unsettled`; Sparks slate `lines` | yes | |
| `follower.player_lines` (from the follower's letter, skills and choices; `custom_lines` appended) | yes | |
| `memory_inventory` + `memory_equipped` (from `hero_memories`, when missing) | yes | |
| item `lines` (from `craft`) | | yes (Crafter) |
| Pactspirit `lines` (from `fates`, `level`, `undetermined`) | | yes |
| memory `lines` (from `memory`) | | yes |
| Noble/Magnificent support `lines` (from `tier`, `values`) | | yes |
| prism `area`, `slot2`, `slot3`, `core_add` (from the `*_text` and `*_values` fields) | | yes (Prism dialog) |

**Rule for writers: always write the lines.** Write the editor fields too if the part should stay editable in
the app. A part with picks but no lines does nothing in the calculation until a player edits it.

**Running the engine without the app (server-side):** nothing in the "opened" column is filled for you.
Write `traits.nodes` and `items` yourself. Slates need `effective_lines` to carry board effects; without them,
each slate counts its own `lines` only. A build saved or shared by the app is already settled.

For multiple builds, `tob_coverage data --serve` reads one JSON request per line with `id` and `build`.
Add `"stat": "inert"` to get the text from `--build <build.json> --stat inert` as the reply's `result`
string. The other choices are `all`, `sheet`, `config`, `impact`, and a modifier stat in the build.
Omit `stat` for the JSON report. A bad `stat` gets an `error` reply with the same `id`, and the next
request is still served.

## 3. Top-level fields

| Field | Type | Engine reads | Notes |
|---|---|---|---|
| `schema` | int | no | `1` in new builds; nothing checks it yet |
| `character_level` | int | yes | 1-100 |
| `hero` | string | no | `"Title\|Name"`, e.g. `"Scent Weaver\|Sage"`. The engine goes by `traits.tree` |
| `traits` | object | yes | §4 |
| `skills` | object | yes | §5 |
| `items` | array | yes | worn gear, §6 |
| `inventory`, `equipped` | array, object | via `items` | §6 |
| `talents` | array of 4 | yes | §7 |
| `pactspirits` | array of 3 | yes | §8 |
| `slates` | array | yes | §9 |
| `hero_memories` | array | yes (`lines`) | §10 |
| `memory_inventory`, `memory_equipped` | array, object | no | §10 |
| `prism_inventory`, `inverse_inventory` | array | no | spare prisms and Inverse Images |
| `follower` | object | yes | §11 |
| `config` | object | yes | §12 |
| `extra_lines` | string[] | yes | free modifier lines on the character, the Config tab's "Extra modifiers" |
| `loadouts` | object | no | other variants of the build, §13 |
| `versions` | array | no | earlier releases of this build, oldest first, §17 |
| `dummy_tests` | array | no | the player's recorded dummy runs |
| `notes` | object | no | the Notes tab: one note per editing tab, keyed `hero`, `talents`, `slates`, `pactspirits`, `follower`, `skills`, `gear`, `config`; each a small HTML subset (`<p>`, `<ul><li>`, `<b>`, `<i>`, `<u>`, `<br>`, `<span style="color:#rrggbb">` in the tab's own colours). The app reads it through Qt's rich text and writes back only that subset, so anything else (pictures, links, other styles) is dropped on opening. Empty notes are left out |
| `reported` | object | no | only in share codes the app makes: its DPS for each loadout then ([share-code-format.md](share-code-format.md)); dropped on opening |
| `name_ids` | object | no | the game's ids of the names the build uses, so it survives a rename (below); from the release after 0.14.2 |
| `season` | string | no | `"SS14"`: the season of the game data the build was last saved with (below); from 0.15.3 |
| `_comment` | string | no | free text |

**Empty slots:** in `skills`, an empty skill or support slot is `null`. In `talents` and `pactspirits` the app writes
an empty entry: `{"board": "", "core": [], "nodes": []}` and `{"kind": "custom", "name": "", "lines": []}`. The
other lists leave it out. From the release after 0.14.2, `null` is read as empty in all of these lists; 0.14.2 and
earlier can crash on it, so write the empty entries.

Any other top-level field is carried along untouched (§14).

**Names and ids (`name_ids`).** A build refers to skills, traits, boards and items by name. A season may rename one, so
the app also writes the game's id (tlidb's) of each name when it saves or shares a build:

```json
"name_ids": {
  "skills": {"Thunder Spike": 7175, "Steamroll": 7443}, "trees": {"Wind_Stalker": 3001},
  "traits": {"Interest": 700011}, "boards": {"Goddess_of_Hunting": 2}, "cores": {"Rushed": 20002100},
  "pactspirits": {"Red Umbrella": 1130}, "fates": {"Micro Fate: Intelligence": 100350009},
  "legendaries": {"Born in Fire": 113101}, "bases": {"Headless Cleric Wand": 2019}
}
```

- **On opening,** a name the game data no longer has becomes the name its id has now, everywhere in the build and in
  its loadouts. A name the data still has is never changed, even if its id here differs.
- **For writers:** optional, and every kind and name in it is too. `skills` holds supports as well. Ids are numbers, or
  text of digits. The table is for the whole build: one at the top level covers every loadout.
- **Without it,** the app falls back on `data/json/known_names.json`: the ids of every name since this was added.
- **What it does not do:** modifier lines are text and stay as written, and an old build is worked out with the current
  season's numbers. Follower skills and affixes have no ids here. The app does this, not the engine: a tool that runs
  the engine alone updates the names itself.

**Season (`season`).** The app writes the season of its own game data, as `"SS14"`, each time it saves or shares a build.
- **For readers:** the data set to look the build up in. A build without the field is from SS14: no TorchOfBuilding before
  0.15.3 had any other season's data.
- **In the app:** once it has the data of several seasons, a build opens with its own season's (the next newer one it has
  when that is gone) and is saved with that season again, until the player converts it. The calculation rules are the app's current
  ones for every season. Converting gives renamed things their new names and, unless the player says no, writes the lines
  of gear, memories, slates, Pactspirits, canvas supports and prisms again with the new season's numbers, each roll at the
  same place in its range. Lines the app cannot make itself (typed by hand, or gone) stay as written.
- **For writers:** write it from SS15 on. A new build without it opens as an SS14 one.
- **One per build:** it covers every loadout. Each snapshot in `versions` (§17) has the season it was made in.

## 4. Hero traits

```json
"traits": {
  "tree": "Licorice_Note",
  "picks": ["Pungent Stimulant Salt", "…", "…"],
  "picks_b": ["", "", ""],
  "nodes": [{"name": "Licorice Note", "level": 4}, {"name": "Pungent Stimulant Salt", "level": 5}]
}
```

- **`tree`:** the trait tree's slug, from tlidb. The engine and the Hero tab work out the hero from it.
- **`picks`:** the traits chosen at levels 45, 60 and 75, tied to the Origin, Discipline and Progress memories
  in that order. `""` for none. In linked trees, a pick must follow on from the base trait or an earlier pick.
- **`picks_b`:** the second trait picked at the same level. Only Creative Genius (Escapist) has one.
- **`base_off`:** `true` when the base trait is switched off in the Hero tab (a click on it). Its lines and the
  picked traits' (`picks`, `picks_b`, `extra_pick`: they stay saved) are then listed as inactive and count for
  nothing, and so do the effects of the tree itself: Vendetta's Sting's Vendetta and Alternate Spacetime Youga's
  bonuses while Selves of All Realms is active (owner, 2026-12-08). Absent (the default) means on; the app removes the field when it is
  switched back on. Kept per loadout, with the rest of `traits`.
- **`skill_slots`:** what is in the Skill Slot a trait gives for the hero's Trait Skill (Unstoppable Wave's for Charge
  Calling; Invulnerability's and Divine Intervention's for Holy Domain), by Trait Skill:
  `{"Charge Calling": {"name": "Activation Medium: Rhythm"}}`. Absent or without the skill: empty. The entry stays when
  the trait is unpicked, and then does nothing. Both Trait Skills are held up all the time, so an Activation Medium there
  changes no DPS; a support is listed as not counted.
- **`nodes`:** what the engine reads, in the order base, `picks_b`, `picks`, extra. `level` is the effective
  trait level. The engine looks that exact level up in the trait's table; a level outside it adds nothing.
  - **Base trait:** level 1, unless a revival opens the Base slot.
  - **A pick backed by a memory with a `memory` object:** 1, +1 at memory level 30, +1 at memory level 50,
    +2 for a "+2 to Hero Trait Level" line, capped at 5.
  - **A pick backed by a memory without one:** its `trait_level_bonus`, 1-5.
  - The app rewrites `nodes` from `picks` on open.

## 5. Skills

```json
"skills": {
  "main": "Chain Lightning",
  "active":  [{"name": "Chain Lightning", "level": 20, "supports": [{"name": "Added Lightning Damage"}, null, null, null, null]}, null, null, null, null],
  "passive": [{"name": "Precise: Swiftness", "enabled": true, "supports": [ … ]}, null, null, null]
}
```

**Skill slots**
- `active` has 5 slots and `passive` 4; `null` is an empty slot. `main` is the name of the skill whose DPS is
  shown.
- **`level`:** each skill and support has its own `level`, the gem level before "+X Skill Level" modifiers.
  It defaults to 20, and the app allows 1-21. `fixed_level: true` stops level bonuses. The app leaves `level`
  out when it is 20, so in a build it saved, a missing level is the player's 20.
- **`level_guessed: true`:** the level was not read but guessed. The game-log import sets it on skills and supports
  whose level the game's log cut off (it uses 20). Editing that level in the app removes it. It changes nothing in
  the calculation.
- **Values the engine filled in:** `loadBuild` lists them in `BuildState::filled`, each with its place in the build
  JSON (`field`, e.g. `skills.active[0].supports[2].level`), the skill or support (`name`), the value it used
  (`used`) and why (`reason`): `"absent"` (no value there) or `"guessed"` (marked `level_guessed`). A tool that
  shows the engine's numbers can tell a read value from a default with it. Skill and support levels so far.
- **Other skill fields:** `enabled` (passives), `granted_by` (the item that grants the skill), and
  `module_affixes` (Synthetic Troop Modules: affix names from `module_affixes.json`).
- **`hand_cast: false`** (active slots; the Skills tab's "Hand Cast" box, absent when on): you never cast the skill
  yourself. An Activation Medium, Preparation or a trigger still can, so a hand-cast Empower, Warcry, Elixir or curse
  gives nothing, and its debuffs stay off the dummy. On the main skill only its triggers cast it; with a Mobility
  skill that is cast by hand, you cast that one all the time and each cast triggers what it triggers (Banishment:
  Shadow Strike's 2 casts of the main Shadow Strike skill), and its DPS is added.
- **`rotation_casts`** (active slots; the Skills tab's "Rotation" number, absent when "-"): the skill's casts in one
  round of a hand-cast rotation. The Full DPS skills cast by hand with it set (two or more) share your time: each
  one's share is its casts x its seconds per cast over the round's, and its DPS in Full DPS is scaled by it
  (`FullDpsPart::rotationShare`). Skills without it stay at their full rate, except a hand-cast Mobility skill
  ticked for Full DPS: it is used the "recently" way, once every 4 s (Girth's Thunder Spike with Rumbling Thunder),
  or, when the main skill's Hand Cast is off, all the time and counted with the main skill (share 0 here).

**Supports**
- `supports` has 5 slots: `{name}` or `null`.
- **Noble and Magnificent supports:**
  - `tier`: "2", "1" or "0" in card order, "0" the best; only the app reads it.
  - `stars`: 1-5. It must be present, or the entry counts as an ordinary support.
  - `values`: the rolls.
  - `lines`: the rolled text. Required, because the engine reads it.
- **Activation Medium supports:**
  - `line_tiers`: one tier per line group, "3" to "0" with "0" the best. A group is each distinct line shape in
    the order it first appears on the card. On cards with a cooldown/duration choice those two share one group.
    A missing entry means the best tier.
  - `values`: one per "(lo–hi)" range, in line order. A missing value means the top of its range.
  - `bonus`: "cooldown" (default) or "duration", only on cards with that choice.
  - The engine builds the Medium's lines from these, so any `lines` key on a Medium is ignored (but kept).

## 6. Gear

```json
"items":     [{"id": 15, "slot": "Amulet", "name": "Immolating World", "lines": ["+24 Intelligence", "…"]}],
"inventory": [{"id": 15, "slot": "Amulet", "name": "Immolating World", "lines": [ … ], "craft": { … }}],
"equipped":  {"Amulet": 15, "Ring 1": 16, "…": 0}
```

**Item fields**
- **Required:** `id`, `slot`, `name`, `lines`.
  - `name` is the legendary's name or the base item's name.
  - `lines` is one flat list of every modifier on the item: base stats, implicits, affixes, blend and so on.
- **Optional:** `type` (or `craft.type`), which feeds the weapon Config switches; `energy`.
- **`craft`:** the Crafter's data, which the engine never reads.
  - Crafted items: `kind`, `base`, `type`, `ilvl`, `corrosion`, `base_affixes`, `prefixes`/`suffixes` (each
    `{family, tier, upgrade, values}`), `blending`, `tower`, `organ`.
  - Legendaries: `kind: "legendary"`, `legendary: {name, lines, choices}`. A random line is one of `choices`:
    `{group, index, option, corroded, values}`, `option` being the rolled affix's normal text in `legendaries.json`
    (an affix of two lines has them joined with " | ").
- **Without `craft`:** an item still works, and the gear editor shows it as "(custom)".

**Slots:** Helmet, Chest, Gloves, Boots, Belt, Amulet, Ring 1, Ring 2, Main Hand, Off Hand. A craft-less item in
a slot the app does not recognise is dropped, and its lines move to `extra_lines`.

**Which list wins**
- `items` is what the engine reads.
- The app keeps every item in `inventory` and maps worn slots to item ids in `equipped` (integer ids).
- **With an `inventory`:** `inventory` + `equipped` win, and `items` is rewritten from them on every open and
  edit.
- **With only `items`:** the app builds `inventory` + `equipped` from them (ids renumbered 1..n).

**Writer's simplest form:** worn items in `items` only.

## 7. Talents and prisms

```json
"talents": [
  {"board": "Goddess_of_Knowledge", "core": ["Insight"], "nodes": [[0, 2, 3], [2, 0, 3]], "slot": "main", "prism": { … }},
  {"board": "Magister", …}, {"board": "Warlord", …}, {"board": "Steel_Vanguard", …}
]
```

**Pages**
- There are always 4 pages, and the index decides each page's role:
  - 0: the main god (up to 2 cores, from the 12- and 24-point tiers)
  - 1: a profession of that god
  - 2 and 3: any profession
  - The pages open at character level 1, 26, 50 and 70.
- `slot` ("main", "sub", "advanced", "advanced") is only a label.
- **`board`:** the board's slug from `talent_boards.json`. `""` is an empty page.
- **`core`:** the chosen core talents, by name.
- **`nodes`:** `[column, row, points]`. Columns 0-6 left to right, rows 0-4 top to bottom (the grid of
  `talent_boards.json`).
- **`inverse`:** an Inverse Image placed on the page.

**Prism** (`prism`): the engine reads only these:
- `slot` [column, row]
- `area` ("CxR")
- `lines`
- `slot2` and `slot3`: the effect texts with numbers filled in
- `core_add` / `core_replace`
- `name`, as a source label

The app also keeps `rarity`, `base_text`, `base_values`, `slot2_text`, `slot3_text`, the `*_values` fields and
`amplify`. It works out the engine's fields from them only when its Prism dialog is confirmed, so a writer must
send the engine's fields already filled in. Every field, the area rule, how each effect counts and worked
examples: [prisms.md](prisms.md).

## 8. Pactspirits

```json
{"kind": "pact", "name": "Elixir Fairies", "level": 6, "active": 10,
 "fates": {"0": {"name": "Micro Fate: Intelligence", "values": [15]}, "6": {"name": "Kismet: Deeproot", "values": []}},
 "undetermined": {"variant": "2 Medium", "slots": [{"name": "…", "values": []}, null]},
 "lines": ["+35% Elixir Skill Effect", "…"]}
```

- **Required:** `kind: "pact"`, or the editor skips the entry.
- **`level`:** 1-6. `active`: chain steps that are on, 0-10.
- **`fates`:** keys "0"-"5" are the 6 inner (Micro) nodes and "6"-"8" the 3 middle (Medium) nodes, in the game's
  point order minus one. `values` fill the Fate text's ranges in order; a missing value means the top.
- **`undetermined`:** the Undetermined Fate, not in `fates`. `variant` is one of the editor's 11 names, e.g.
  "2 Medium" or "1 Medium + 2 Micro", and Medium slots come first in `slots`. With no `undetermined`, the empty
  slot gives "+6% damage" and "+6% Minion Damage".
- **`lines`:** the engine uses this field as written, including an empty array. Omit it to resolve a known
  `kind: "pact"` entry from its level, active nodes and Fates when the game data tables are available. The app
  writes those same lines in this order: the major node at the pact's level, the 9 nodes in key order, then the
  Undetermined slot. Dual Kismets are resolved across the whole page.

## 9. Divinity slates

Full placement rules (shape tables, the flip and rotation steps, Nether King anchors, reading positions from the
game log) and a checked Python version are in [slate-placement.md](slate-placement.md).

```json
{"kind": "god", "god": "…", "shape": "L", "cell": [0, 2], "rotation": 1, "flip": false,
 "fixed": ["…"], "branded": ["…"], "lines": ["…"], "uid": 12}
```

**The board**
- **`cell`:** [column, row] on the 6×6 board, origin top left, rows going down. Usable cells are rows of 2, 4,
  6, 6, 4, 2, centred.
- **The anchor:** `cell` is the top-left of the shape's bounding box after `flip` (a left-right mirror, applied
  first) and `rotation` (quarter turns clockwise, mod 4).
- **Not placed:** a slate with no `cell` is in the inventory, inactive.

**Shapes:** L, T, Box, S (Z is S flipped), 1x1, and the named shapes: Fallen Starlight, A Corner of Divinity,
Space Rift (always rotation 0), Pedigree of Gods, Residence of Stars.

**Kinds**
- **God slates:** `god`, `fixed`, `branded`, `lines`.
- **Legendary slates:** `name`, `mods`, `lines`. Pedigree of Gods also has `core_talents` and `core_count`.
- **`sparks`:** `side`. Values: "Up" / "Down" / "Left" / "Right" for Sparks of Moth Fire, "All" for Prairie,
  "RiftLeft" / "RiftRight" for Space Rift, and "Residence". Its lines come from its neighbours.
- **`netherking`:** `shape` "Nether King", and `cell` is the Source cell.
  - `divinity`: Judgment, Contamination or Banishment.
  - `effect`: a Banishment effect name, Banishment only.
  - `fixed` and `branded`: talent texts. The brand count decides how many Offspring cells it has.
  - Rotation comes from where the Offspring sit; it has no `flip`.

**What the app works out:** `effective_lines` (the lines after board effects, which the engine prefers over
`lines`), `status`, `inactive_lines`, `core_talent_effect` and `unsettled`. The app recomputes them on open, so
don't write them, except as noted in §2 for engine-only use.

**`uid`:** optional; the app assigns one.

## 10. Hero Memories

```json
{"slot": "Origin", "name": "Memory of Origin", "lines": ["+110 Strength", "…"], "trait_level_bonus": 3,
 "memory": {"rarity": 4, "level": 50, "base": 0, "fixed": [{"family": "+#% damage", "tier": "2", "values": [40]}], "random": [ … ]},
 "revival": {"text": "…", "values": []}}
```

- **`slot`:** "Origin", "Discipline" or "Progress"; "Base" for a revival.
- **`lines`:** what the engine reads. Always write it.
- **`memory`:** optional editor data.
  - `rarity` 0-4 = Normal, Magic, Rare, Epic, Ultimate, with level caps 10, 20, 30, 40, 50.
  - `level`, `base`, `fixed` and `random` hold the affixes as `{family, tier, values}`.
  - A `memory` without `fixed` / `random` loads with no affixes.
- **Without `memory`:** the entry is a custom memory, and its trait level is `trait_level_bonus` (1-5).
- **Inventory:** `memory_inventory` holds memories with an `id` and no `slot`; `memory_equipped` maps slot →
  `id`. Both are optional.

## 11. Follower

`follower` holds:
- `name`
- `innate` and `skills`: `{name, supports}`
- `letter`
- `custom_lines`: free lines on the follower
- `player_lines`: lines the follower grants the player
- `ailments`, `max_spell_burst`

Skill and support names are tlidb's. A writer with no follower model can leave it out.

## 12. Config

```json
"config": {"enemy": {"resistance": 30, "armor_physical": 50, "armor_non_physical": 30},
           "flags": ["cursed", "dual wielding"], "flags_off": ["standing still while attacking"],
           "vars": {"enemy count": 3, "fight duration": 60}}
```

- **`enemy`:** closed: `resistance` (default 30), `armor_physical` (50), `armor_non_physical` (30).
- **`flags`, `vars`, `flags_off`:** open-ended, in lowercase. Any condition a modifier line names becomes a flag
  or var; some wordings are merged, e.g. "rage you have" → "rage". `flags_off` forces flags off.
- **Common names:** the Config tab's catalogue (`app/ConfigCatalog.cpp`, 201 rows) lists them, e.g.
  "fight duration", "moved recently", "seconds between enemy hits", "enemy level", "enemy count", "not fighting an elite".
- **Names the engine sets itself** (e.g. "frozen", "berserk", "rage"): writing them does nothing.
- **Current Energy Shield:** `energy shield currently` is the percentage of Max Energy Shield used
  by conditional charge speed modifiers. It defaults to zero.

## 13. Loadouts

```json
"loadouts": {"active": 0, "list": [{"name": "A"}, {"name": "B", "parts": { … }}]}
```

**Where each loadout lives**
- The top-level fields are always the active loadout, so a reader that ignores `loadouts` reads the one shown.
- `loadouts.active` is the active loadout's index; its own entry holds only `name`.
- Each other entry's `parts` is a full copy of that loadout's own fields, not a list of differences.
- With no `loadouts`, the build has one loadout, "Default".

**Shared and per-loadout fields**
- **Shared by all loadouts:** `inventory`, `memory_inventory`, `prism_inventory`, `inverse_inventory`, `slates`
  (the slates themselves), `character_level`, `dummy_tests`, `notes`, `_comment`, `schema`.
- **Per loadout:** everything else. That includes `equipped`/`items`, the memories worn, hero, traits, talents,
  Pactspirits, follower, skills, `config`, `extra_lines`, `slate_board` (where each slate lies) and unknown
  top-level fields.
- **Gear is shared:** two loadouts that differ by a ring point `equipped` at different ids in the shared
  `inventory`. Editing an item changes it in every loadout that wears it.

## 14. What survives a round trip

**Kept:** the app edits the build JSON in place, so it keeps fields it does not know, both at the top level
and inside objects. That holds through open, edit, save, autosave and new share codes.

**Lost:** only where the app replaces a whole object:
- **The Crafter** rebuilds an item's `craft` and `lines`, though it keeps the item's other fields.
- **Picking a different support** replaces that slot's entry.
- **Importing from the game log** replaces the parts that are ticked.

**Keeping your own data in a build:** put it under one top-level key named after your tool, e.g.
`"tlicompanion": {…}`. It is per loadout (§13), and it counts towards the code's length, so keep it small.

## 15. Converting another planner

**To write a TOB1 code**
1. Start from `{"schema": 1, "skills": …, "items": […], "config": {"flags": [], "vars": {}}}`.
2. Write every modifier as in-game English lines. To check them:
   `tob_coverage --parse <file>` shows how each line parses, and `tob_coverage data --build <build.json>` lists
   left-out lines. Add `--diagnostics` to print only the unsupported and inert lines from `--stat inert` without
   calculating DPS.
3. Gear: `items` with `slot`, `name`, `lines`.
4. Skills: names as tlidb spells them; `level`; supports as `{name}`; Noble/Magnificent with `stars` and
   `lines`; Mediums with `line_tiers`, `values`, `bonus`.
5. Traits: `tree` plus `nodes` with effective levels.
6. Talents: 4 pages in role order, `nodes` as [column, row, points], prisms with their engine fields.
7. Pactspirits, memories, slates: always `lines`. For engine-only use, add slates' `effective_lines` as well.
8. Settings: `config.enemy` and `extra_lines`.
9. Encode as in §1 and check the round trip with the reference decoder.

**To read a TOB1 code**
1. Decode as in §1.
2. If `loadouts` exists, the top level is the shown variant.
3. Read gear from `items`; read `inventory` and `equipped` only if you model spare gear.
4. Read the lines first. Treat the editor fields as hints for rebuilding your own picks.
5. Keep unknown fields if you want a lossless return trip.

**A minimal build that loads and computes** (checked 2026-12-03: 0 lines left out, 1,525 DPS):

```json
{
 "schema": 1,
 "character_level": 90,
 "skills": {
  "main": "Chain Lightning",
  "active": [
   {"name": "Chain Lightning", "level": 20, "supports": [{"name": "Added Lightning Damage"}, null, null, null, null]},
   null, null, null, null
  ],
  "passive": [null, null, null, null]
 },
 "items": [
  {"id": 1, "slot": "Main Hand", "name": "Withervine Wand", "lines": ["+60% Lightning Damage", "+20% Cast Speed"]}
 ],
 "talents": [
  {"board": "Goddess_of_Knowledge", "core": [], "nodes": [[0, 2, 3]], "slot": "main"}
 ],
 "config": {"enemy": {"resistance": 30, "armor_physical": 50, "armor_non_physical": 30}, "flags": [], "vars": {}},
 "extra_lines": ["+10% Critical Strike Damage"]
}
```

## 16. Versioning

**Today:** `TOB1:` versions the code's layout. The JSON has no checked version: `schema` is written but not read.

**Rules from here on:**
- Fields are only added.
- A change to what an existing field means raises `schema`, and the app will read older numbers as before.
- A change to the code's layout gets a new tag, and the app keeps reading `TOB1:`.

## 17. Build versions

From 0.15.0 (the app calls them Build Snapshots). A creator releases the build under a name, plays on and releases it
again; the build file and its share code carry every release:

```json
"versions": [
 {"name": "Day 1", "note": "Starter gear", "date": "2027-01-01", "level": 62, "dps": 1200000000, "build": { … }},
 {"name": "Day 3", "date": "2027-01-03", "level": 90, "dps": 45000000000, "patch": [ … ]}
]
```

- **The build on top is the build as it is now.** A reader that ignores `versions` shows that, as before.
- **Order:** oldest first. `name` is always there; `note`, `date`, `level` and `dps` may be missing. `dps` is the Full DPS the app
  showed when the version was released.
- **The first version** holds its whole build in `build` (any later one may too). **Each later one** holds `patch`, an RFC 6902
  JSON Patch from the build of the version before it, with only `add`, `remove` and `replace`. So to read version *n*, take the
  nearest `build` at or before it and apply each `patch` up to it. The app refuses other operations.
- **A version's build** is a build file of its own, with its `loadouts`, `name_ids` and `season`, but no `versions` and no `reported`.
- **Names and notes are plain text.** Never show them as HTML.
- **Length:** the app reads codes up to 256K characters. When the versions would make one longer, it copies the build alone.
- **Older apps** open the build as it is now and keep `versions` untouched (§14); after a loadout switch in one they may be in a
  loadout's `parts`, where the app also looks.
