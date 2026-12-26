"""The game's own text in other languages, from tlidb: data/json/lang/<code>.json (the app's Lang.h reads it).

    python tools/scraper/languages.py zh_CN [--fetch-only] [--en-raw <folder with the English pages>]

tlidb serves every page in each of the game's languages under the same slug, and every modifier with the same game id
(data-modifier-id), so a line is matched to our English line by its id, never by a translation of our own. Kept:

  lines  English line -> its text, numbers left out on both sides: "+# Max Life" -> "+{0} 最大生命" (key() here and
         lang::key in app/Lang.cpp must agree). A number the text says that English does not stays as it is.
         Some lines hold only for some of their numbers (template()): "fixed", line -> [[number or null, ...], text].
  names  items, gear types and categories by their English name, matched by the page they link to; body parts; core talents;
         what a legendary's random lines are called; skills, their tags and stats.
  skills the skill names, tags and stats that differ from "names" ("Sentry" is also an item).

Skills carry no modifier ids, so theirs are matched by place: the same block, level and line of the same page, against the
English text in skills.json. So are hero traits (by the trait's id, then level and line), talent boards (by a node's place),
Pactspirits (by level and node), followers' letters (by their place on the page) and the Divinity Slates' talents (by their row on the Craft page),
and the Netherrealm's Timemarks, Compasses and Probes (by their place on the page). Synthetic Troop Module
affixes are matched by their hover card's id, the Tartarus skills' supports by their modifier ids.

A line whose rolls cannot be told apart is left out and listed: the app shows it in English. Covers the Gear tab, the
Crafter, the New item window, the Skills, Hero, Talents, Slates, Pactspirits, Follower and Netherrealm tabs: gear types, Vorax limbs,
legendaries, the Craft page, skills, hero traits and memories, talent boards, Ethereal Prisms, Divinity Slates, Pactspirits,
Fates, followers, and the Netherrealm's maps, Compasses, Probes and Void Chart (not the affixes a map rolls: tlidb has no page of them).
"""
from __future__ import annotations

import argparse
import collections
import concurrent.futures
import json
import re
import sys
from pathlib import Path

from bs4 import BeautifulSoup

import tlidb_scraper as tlidb

CODES = {"zh_CN": "cn", "ru": "ru"}   # the app's name for a language -> tlidb's

RANGE = r"\(\s*-?\d+(?:\.\d+)?\s*[–-]\s*-?\d+(?:\.\d+)?\s*\)"
NUMBER = r"\d+(?:\.\d+)?"
TOKEN = re.compile(rf"{NUMBER}{RANGE}|{RANGE}|{NUMBER}")   # "52(43–60)", "(43–60)" or "52"


NUMBERS = re.compile(rf"(?<!\{{){NUMBER}(?!\}})")   # not a "{0}"


def key(line: str) -> str:
    return TOKEN.sub("#", " ".join(line.split()))


def template(english: str, other: str) -> tuple[tuple[str | None, ...], str] | None:
    """The other language's line with "{i}" where English has its i-th number, and which of English's numbers it holds for
    (None: any). Numbers are paired by value and by standing before a "%". One that cannot be told from another ("1% for
    every 1 stack" the other way round) or that the other language says in words ("a stack") holds for that value only, so
    no roll is ever shown in the wrong place. None when a rolled range cannot be told."""
    other = re.sub(r"(?<![\d,])(\d+),(\d{1,2})(?![\d,])", r"\1.\2", other)   # Russian also writes "0,2"

    def numbers(text: str) -> list[tuple[str, bool]]:
        return [(re.sub(r"\s", "", m.group()).replace("-", "–"), text[m.end():].lstrip().startswith("%")) for m in TOKEN.finditer(text)]

    ours, theirs = numbers(english), numbers(other)
    ours_signs, their_signs = ([sign if (sign := text[:m.start()][-1:]) in ("+", "-") else "" for m in TOKEN.finditer(text)] for text in (english, other))
    holds: list[str | None] = [None] * len(ours)
    slot: dict[int, int] = {}   # their number -> ours
    for number in dict.fromkeys(ours):
        mine = [i for i, n in enumerate(ours) if n == number]
        found = [i for i, n in enumerate(theirs) if n == number]
        pair = len(mine) == 2 and mine[1] == mine[0] + 1 and re.search(r"#\s*[–-]\s*#", key(english)) is not None   # "Adds 3 - 3"
        if len(mine) == len(found) and (len(mine) == 1 or pair):
            slot.update(zip(found, mine))
        elif len(mine) == len(found) and len({ours_signs[i] for i in mine}) == len(mine) and {ours_signs[i] for i in mine} == {their_signs[i] for i in found}:
            # "-50% ... while it is no less than 50%": told apart by the sign.
            slot.update({next(j for j in found if their_signs[j] == ours_signs[i]): i for i in mine})
        elif "(" in number[0]:
            return None
        else:
            for i in mine:
                holds[i] = number[0]
    if any("(" in n[0] and i not in slot for i, n in enumerate(theirs)):
        return None
    parts, end = [], 0
    for i, m in enumerate(TOKEN.finditer(other)):
        parts += [other[end:m.start()], "{%d}" % slot[i] if i in slot else m.group()]
        end = m.end()
    # "(20-35) -го ур." has a stray space on tlidb.
    return tuple(holds), re.sub(r"\} -(?=[а-я])", "}-", " ".join(("".join(parts) + other[end:]).split()))


def pages() -> list[str]:
    legendaries = json.loads((tlidb.JSON_DIR / "legendaries.json").read_text(encoding="utf-8"))
    return (["Hero_Memories", "Ethereal_Prism", "Destiny"] + [t.replace(" ", "_") for t in tlidb.GEAR_TYPES] + [t.replace(": ", "_").replace(" ", "_") for t in tlidb.VORAX_TYPES]
            + ["Craft", "Legendary_Gear", "Matchless_Legendary_gear"] + [l["slug"] for l in legendaries.values()])


def modifiers(soup: BeautifulSoup) -> dict[str, list[tuple[list[str], list[str]]]]:
    """Each modifier's lines, and the same with the text around its name where that is all the id is on: an Aromatic
    Talent's "[<span>Thrice Lucky</span>] Very Lucky Damage" (empty elsewhere)."""
    out: dict[str, list[tuple[list[str], list[str]]]] = {}
    for span in soup.select("span[data-modifier-id]"):
        for tier in span.select("span.tier"):
            tier.decompose()
        named = str(span.previous_sibling or "").rstrip().endswith("[") and str(span.next_sibling or "").startswith("]")
        out.setdefault(span["data-modifier-id"], []).append((tlidb.text_lines(span), tlidb.text_lines(span.parent) if named else []))
    return out


def names(soup: BeautifulSoup) -> dict[str, collections.Counter]:
    out: dict[str, collections.Counter] = {}
    for a in soup.select("a[href]"):
        text = " ".join(a.get_text().split())
        if text and re.fullmatch(r"[^/?#:]+", a["href"]):
            out.setdefault(a["href"], collections.Counter())[text] += 1
    return out


def words(soup: BeautifulSoup) -> list[str]:
    """The page's tabs ("Belt /12") and its items' body parts ("Waist"), in order: both languages have the same ones."""
    tabs = [re.sub(r"\s*/\d+\s*$", "", a.get_text(" ", strip=True)) for a in soup.select("a.nav-link[data-bs-toggle]")]
    cards = [c.find_all("div", recursive=False) for c in soup.select("div.flex-grow-1")]
    return tabs + [divs[-1].get_text(strip=True) if divs else "" for divs in cards]


GROUP = re.compile(r"^\s*<([^/!<>]+)>\s*$")


def groups(soup: BeautifulSoup) -> list[str]:
    """A legendary's random lines ("<A Random Curse Affix>"), in the page's order."""
    return [" ".join(GROUP.match(t).group(1).split()) for t in soup.find_all(string=GROUP)]


TIERS_START = "<th  >Tier</th>"   # a "Progression" table's first heading, English on every page


SAID = {"1": "", "2": r"twice|two|second|double|half|halve", "3": r"three|third|triple", "4": r"four", "5": r"five|fifth"}


def other_numbers(english: str, made: str) -> list[str]:
    """The numbers of the other line that English neither writes nor says ("twice"; "for every stack" is one)."""
    return [n for n in dict.fromkeys(NUMBERS.findall(made)) if n not in NUMBERS.findall(english)
            and not (n in SAID and re.search(SAID[n], english, re.IGNORECASE))]


def skill_pairs(slug: str, skill: dict, html: str) -> tuple[list[tuple[str, str]], list[tuple[str, str]], list[str]]:
    """A skill page's (English, other) names and lines, and what did not pair up."""
    other = tlidb.parse_skill(slug, html)
    named = [(skill["name"], other["name"])]
    lines: list[tuple[str, str]] = []
    left: list[str] = []

    def pair(what: str, ours: list[str], theirs: list[str], into: list[tuple[str, str]]) -> None:
        if len(ours) == len(theirs):
            into.extend(zip(ours, theirs))
        else:
            left.append(f"{slug}: {what}")

    pair("tags", skill["tags"], other["tags"], named)
    stats = [(label.rstrip("："), value) for label, value in other["stats"].items()]
    pair("stats", list(skill["stats"]), [label for label, _ in stats], named)
    if len(stats) == len(skill["stats"]):
        for ours, (_, theirs) in zip(skill["stats"].values(), stats):
            if not re.search(r"\d", ours):   # "Strength, Intelligence", "Instant"
                named.append((ours, theirs))
            elif re.search(r"[A-Za-z]{2}", ours):   # "1.5 s" stays as it is
                lines.append((ours, theirs))
    if skill.get("restriction"):
        named.append((skill["restriction"], other.get("restriction", "")))
    pair("blocks", skill["description"], other["description"], blocks := [])
    for ours, theirs in blocks:
        pair("description", ours, theirs, lines)
    levels = {level["level"]: level["text"] for level in other["levels"]}
    for level in skill["levels"]:
        pair(f"level {level['level']}", level["text"], levels.get(level["level"], []), lines)
    at = html.find(TIERS_START)
    tiers = tlidb.parse_medium_tiers("Progression /" + html[at:]) if at >= 0 else []   # its heading is translated
    if skill.get("tiers"):
        pair("tiers", [t["lines"] for t in skill["tiers"]], [t["lines"] for t in tiers], rows := [])
        for ours, theirs in rows:
            pair("tier", ours, theirs, lines)
    return named, list(dict.fromkeys(lines)), left


def read_skill(job: tuple[str, dict, Path, str]) -> tuple[list[tuple[str, str]], list[tuple[str, str]], list[str]]:
    slug, skill, folder, tlidb.LANG = job
    return skill_pairs(slug, skill, (folder / f"{slug}.html").read_text(encoding="utf-8"))


def module_pairs(fetcher: tlidb.Fetcher) -> tuple[list[tuple[str, str]], list[tuple[str, str]], list[str]]:
    """The Synthetic Troop Module affixes ("Haste Protocol") and their lines, by the id cmd_modules() keeps."""
    ours = {a["id"]: (name, a["lines"]) for name, a in
            json.loads((tlidb.JSON_DIR / "module_affixes.json").read_text(encoding="utf-8")).items() if "id" in a}
    named, lines, left = [], [], []
    page = fetcher.get("Module_Ratlin_Stormer_Captain")
    for link in dict.fromkeys(re.findall(r'data-hover="([^"]*Hyperlink[^"]+)"', page)):
        hover = BeautifulSoup(fetcher.get(link), "html.parser")
        title, card = hover.select_one(".card-title[data-id]"), hover.select_one(".card-text")
        if not title or not card or (found := ours.pop(772000000 + int(title["data-id"]) - 2000, None)) is None:
            continue
        named.append((found[0], title.get_text(" ", strip=True)))
        text = tlidb.text_lines(card)
        if len(text) == len(found[1]):
            lines += zip(found[1], text)
        else:
            left.append(f"Module affix {found[0]}")
    return named, lines, left + [f"Module affix {name}" for name, _ in ours.values()]


# skills_owner.json's skills have no page of their own: tlidb shows the item or trait that gives one, linking its hover
# card. Which card it is: the first with this number in its text.
KEPT_BY_HAND = {"True Flame Immolation": "233", "Burst": "340", "Cold Pulse": "4"}


def kept_pairs(fetcher: tlidb.Fetcher) -> tuple[list[tuple[str, str]], list[tuple[str, str]], list[str]]:
    skills = json.loads((tlidb.JSON_DIR / "skills_owner.json").read_text(encoding="utf-8"))
    named, lines, left = [], [], []
    for name, number in KEPT_BY_HAND.items():
        page = BeautifulSoup(fetcher.get(skills[name]["slug"]), "html.parser").select_one(".popupItem")
        for link in dict.fromkeys(a["data-hover"] for a in page.select("[data-hover*=Hyperlink]")):
            hover = BeautifulSoup(fetcher.get(link), "html.parser")
            title, card = hover.select_one(".card-title"), hover.select_one(".card-text")
            if title and card and number in NUMBERS.findall(card.get_text(" ")):
                named.append((name, title.get_text(" ", strip=True)))
                ours, theirs = skills[name]["description"][0], tlidb.text_lines(card)
                if len(ours) == len(theirs):
                    lines += zip(ours, theirs)
                break
        else:
            left.append(name)
    return named, lines, left


Pairs = tuple[list[tuple[str, str]], list[tuple[str, str]], list[str]]


def ingredients(tier) -> list[tuple[str, str, str]]:
    """A Sage level's Scent Bottle Ingredients (kind, name, text), as parse_hero_trait reads them: other languages may write
    the colon after the name full width."""
    out = []
    for kind in tier.select("div.herbList > ul > li"):
        label = str(kind.find(string=True, recursive=False) or "").strip()
        for item in kind.select("ul > li"):
            name, _, text = item.get_text("", strip=False).strip().replace("：", ":", 1).partition(":")
            out.append((label, name.strip(), " ".join(text.split())))
    return out


def trait_pairs(trait: dict, html: str) -> Pairs:
    """A hero trait page: the hero, its traits (by their game ids) and each level's lines."""
    other = tlidb.parse_hero_trait(trait["slug"], html)
    soup = BeautifulSoup(html, "html.parser")
    named, lines, left = [], [], []
    ours, theirs = (re.split(r"\s*[|｜]\s*", h) for h in (trait["hero"], other["hero"]))
    if len(ours) == len(theirs):
        named += zip(ours, theirs)
    nodes = {n["id"]: n for n in other["nodes"]}
    for node in trait["nodes"]:
        if not (found := nodes.get(node["id"])):
            left.append(f"{trait['slug']}: {node['name']}")
            continue
        named.append((node["name"], found["name"]))
        levels = {level["level"]: level for level in found["levels"]}
        tiers = {int(t["data-tier-content"]): t for t in soup.select_one(f'div.fw-bold[data-id="{node["id"]}"]').parent.select("[data-tier-content]")}
        for level in node["levels"]:
            for part in ("affix", "server_affix"):
                en, text = level[part], levels.get(level["level"], {}).get(part, [])
                if len(en) == len(text):
                    lines += zip(en, text)
                elif en:
                    left.append(f"{trait['slug']}: {node['name']} level {level['level']}")
            if herbs := level.get("ingredients"):
                text = ingredients(tiers[level["level"]]) if level["level"] in tiers else []
                if len(herbs) == len(text):
                    for en, (kind, name, line) in zip(herbs, text):
                        named += [(en["kind"], kind), (en["name"], name)]
                        lines.append((en["text"], line))
                else:
                    left.append(f"{trait['slug']}: {node['name']}'s Ingredients")
    return named, lines, left


def board_pairs(board: dict, html: str) -> Pairs:
    """A talent board: its name, core talents and nodes, by their places on it."""
    other = tlidb.parse_talent_board(board["slug"], html)
    named, lines, left = [(board["name"], other["name"])], [], []

    def pair(ours: dict, theirs: dict | None, what: str) -> None:
        if theirs is None:
            left.append(f"{board['slug']}: {what}")
            return
        named.append((ours["name"], theirs["name"]))
        for part in ("mods", "prophecy_mods"):
            en, text = ours.get(part, []), theirs.get(part, [])
            if len(en) == len(text):
                lines.extend(zip(en, text))
            else:
                left.append(f"{board['slug']}: {what}")

    if len(board["core_talents"]) == len(other["core_talents"]):
        for ours, theirs in zip(board["core_talents"], other["core_talents"]):
            pair(ours, theirs, ours["name"])
    else:
        left.append(f"{board['slug']}: core talents")
    at = {(n["col"], n["row"]): n for n in other["nodes"]}
    for node in board["nodes"]:
        pair(node, at.get((node["col"], node["row"])), f"{node['name']} at {node['col']}, {node['row']}")
    return named, lines, left


def tree_pairs(fetcher: tlidb.Fetcher) -> Pairs:
    """The hero list: each trait tree's name, under its slug's words, as the app shows it ("Vendettas Sting")."""
    slugs = [t["slug"] for t in json.loads((tlidb.JSON_DIR / "hero_traits.json").read_text(encoding="utf-8"))]
    soup = BeautifulSoup(fetcher.get("Hero"), "html.parser")
    titles = {a["href"].rsplit("/", 1)[-1]: a.get_text(" ", strip=True) for a in soup.select("a[href]") if a.get_text(strip=True)}
    named, left = [], []
    for slug in slugs:
        parts = re.split(r"\s*[|｜]\s*", titles.get(slug, ""))
        if len(parts) > 1:
            named.append((slug.replace("_", " "), parts[-1]))
        else:
            left.append(f"Hero: {slug}")
    return named, [], left


def named_tail(line: str) -> tuple[str, str] | None:
    """The core talent a prism's mutation or a Blending Ritual names, and the line it adds: "...current Talent Panel:
    [Dark Advance] Moves in the target direction ...". The core talent's own line stands nowhere else."""
    m = re.match(r"(?:.*[:：]\s*)?\[([^\]]+)\]\s*(\S.*)$", line)
    return (m.group(1), m.group(2)) if m else None


def core_pairs(fetcher: tlidb.Fetcher) -> Pairs:
    """Effortless Command: its mutation is a bare id on every page (tlidb_scraper._named_mutation), so its name and line are
    read from its own page, where they stand between its title and its prism."""
    core = "Effortless Command"
    ours = json.loads((tlidb.JSON_DIR / "prisms.json").read_text(encoding="utf-8"))["replacements"][core]
    soup = BeautifulSoup(fetcher.get(core.replace(" ", "_")), "html.parser")
    text = [" ".join(t.split()) for t in soup.get_text("\n", strip=True).split("\n")]
    start = next((i for i in range(1, len(text) - 2) if text[i] == text[i - 1] and re.search("[:：]\\s*" + re.escape(text[i]) + "$", text[i + 2])), None)
    if start is None or len(ours) != 1:
        return [], [], [f"core talent: {core}"]
    return [(core, text[start])], [(ours[0], text[start + 1])], []


PACT_LEVELS = re.compile(r'(Func_Pet_PromoteTitleHint">)[^<]*(</caption>)')   # the level table's heading, translated


def pact_pairs(pact: dict, html: str) -> Pairs:
    """A Pactspirit: its name, the major node's lines at each level and the branch nodes, by their places."""
    other = tlidb.parse_pactspirit(pact["slug"], PACT_LEVELS.sub(r"\1Upgrade Reward\2", html))
    named, lines, left = [(pact["name"], other["name"])], [], []

    def pair(ours: list[str], theirs: list[str], what: str) -> None:
        if len(ours) == len(theirs):
            lines.extend(zip(ours, theirs))
        else:
            left.append(f"{pact['slug']}: {what}")

    for level, ours in pact["levels"].items():
        pair(ours, other["levels"].get(level, []), f"level {level}")
    if len(pact["nodes"]) != len(other["nodes"]):
        return named, lines, left + [f"{pact['slug']}: nodes"]
    for ours, theirs in zip(pact["nodes"], other["nodes"]):
        if ours["ring"] == "Destiny":   # the empty Fate slots: their text is a template there
            continue
        named.append((ours["name"], theirs["name"]))
        pair(ours["lines"], theirs["lines"], ours["name"])
    return named, lines, left


SLATE_ROWS = "Non-Legendary Divinity Slate"
DIVINITIES = ("Judgment", "Contamination", "Banishment")


def slate_pairs(fetcher: tlidb.Fetcher, en_raw: Path) -> Pairs:
    """The Divinity Slates' talents, from the Craft page's rows (both languages list the same ones in the same order), the
    slates' names, and Banishment's effects under their links' text ("Effect: Demolisher")."""
    named, lines, left = [], [], []
    page = lambda slug: BeautifulSoup((en_raw / f"{slug}.html").read_text(encoding="utf-8"), "html.parser")
    label = re.compile(r"\[([^\]]+)\]\s*(.*)$", re.S)
    tables = [tlidb.parse_tables(html) for html in ((en_raw / "Craft.html").read_text(encoding="utf-8"), fetcher.get("Craft"))]
    for ours, theirs in zip(*tables):
        if not ours["rows"] or ours["rows"][0].get("Source", {}).get("text") != [SLATE_ROWS]:
            continue
        if len(ours["rows"]) != len(theirs["rows"]):
            left.append("Craft: the slates' talents")
            continue
        for en, other in zip(ours["rows"], theirs["rows"]):
            (text, _, god), (text2, _, god2) = ([cell["text"] for cell in row.values()] for row in (en, other))
            if god and god2:
                named.append((god[0], god2[0]))
            text, text2 = list(text), list(text2)
            if (a := label.match(text[0])) and (b := label.match(text2[0])):
                named.append((a.group(1), b.group(1)))
                text[0], text2[0] = a.group(2), b.group(2)
            if len(text) == len(text2):
                lines += zip(text, text2)
            else:
                left.append("slate: " + " | ".join(text))
    other_names = names(BeautifulSoup(fetcher.get("Divinity_Slate"), "html.parser"))
    for href, texts in names(page("Divinity_Slate")).items():
        if "Divinity" in href and href in other_names:
            named.append((texts.most_common(1)[0][0], other_names[href].most_common(1)[0][0]))
    colon = re.compile(r"\s*[:：]\s*")
    for divinity in DIVINITIES:
        slug = f"Nether_Kings_Divinity_{divinity}"
        title = BeautifulSoup(fetcher.get(slug), "html.parser").h1.get_text(strip=True)
        named += [(f"Nether King's Divinity: {divinity}", title), ("Nether King's Divinity", colon.split(title)[0])]
    links = [[a for a in soup.select("[data-hover]") if colon.search(a.get_text())]
             for soup in (page(slug), BeautifulSoup(fetcher.get(slug), "html.parser"))]
    effects = json.loads((tlidb.JSON_DIR / "slates.json").read_text(encoding="utf-8"))["banishment_effects"]
    if len(links[0]) != len(links[1]):
        return named, lines, left + ["Banishment's effects"]
    for a, b in zip(*links):
        effect = colon.split(a.get_text(" ", strip=True))[-1]
        named.append((f"Effect: {effect}", b.get_text(" ", strip=True)))
        card = BeautifulSoup(fetcher.get(b["data-hover"]), "html.parser").select_one(".card-text")
        text = tlidb.text_lines(card) if card else []
        ours = effects.get(effect, [])
        # The Russian Spell Burst runs its lines into each other: with other numbers on a line than ours, the effect is left out.
        if len(text) == len(ours) and all({*NUMBERS.findall(x)} - {"1"} == {*NUMBERS.findall(y)} - {"1"} for x, y in zip(ours, text)):
            lines += zip(ours, text)
        else:
            left.append(f"Banishment: {effect}")
    return named, lines, left


def follower_pairs(fetcher: tlidb.Fetcher) -> Pairs:
    """The followers' Recommendation Letters (by their place on the letter's page) and the supports and tempered mods of
    the Tartarus skills (by their modifier ids)."""
    named, lines, left = [], [], []
    text = lambda html: " ".join(BeautifulSoup(html, "html.parser").get_text().split()).rstrip("；;")
    letters: dict[str, list[dict]] = {}
    for letter in json.loads((tlidb.JSON_DIR / "followers.json").read_text(encoding="utf-8")):
        letters.setdefault(letter["letter"].replace(" ", "_"), []).append(letter)
    for slug, ours in letters.items():
        cards = []
        for card in BeautifulSoup(fetcher.get(slug), "html.parser").select("div.card.ui_item"):
            header, body = card.select_one("div.card-header"), card.select_one("div.card-body")
            if not header or not body or len(body.select("span.tag")) < 2:
                continue
            own = body.select_one("div.mt-2")
            texts = [re.sub(r"^\[\s*[^\]]*\]\s*", "", text(part)) for part in (own.decode_contents().split("<br/>") if own else [])]
            cards.append((" ".join(header.get_text().split()), body.select("span.tag")[1].get_text(strip=True), [t for t in texts if t]))
        if len(cards) != len(ours):
            left.append(f"{slug}: letters")
            continue
        for letter, (title, kind, texts) in zip(ours, cards):
            named += [(letter["title"], title), (letter["type"], kind)]
            if len(texts) == len(letter["lines"]):
                lines += zip(letter["lines"], texts)
            else:
                left.append(f"{slug}: lines")
    skills = json.loads((tlidb.JSON_DIR / "skills.json").read_text(encoding="utf-8"))
    pools = json.loads((tlidb.JSON_DIR / "follower_mods.json").read_text(encoding="utf-8"))
    for skill, pool in pools.items():
        theirs = {}
        # One mod: '<span data-modifier-id="...">its name</span>: line<br/>line</div>', and the page leaves tags open.
        for mod, body in re.findall(r'<div><span data-modifier-id="(\d+)">(.*?)</div>', fetcher.get(skills[skill]["slug"]), re.S):
            parts = [text(part) for part in re.split(r"<br\s*/?>", body)]
            name, _, first = parts[0].partition(":") if ":" in parts[0] else parts[0].partition("：")
            theirs[int(mod)] = (name.strip(), [t for t in (first.strip(), *parts[1:]) if t])
        for mod in [*pool.get("drop", []), *pool.get("temper", [])]:
            name, texts = theirs.get(mod.get("id"), ("", []))
            if len(texts) != len(mod["lines"]):
                left.append(f"{skill}: {mod['name']}")
                continue
            named.append((mod["name"], name))
            lines += zip(mod["lines"], texts)
    return list(dict.fromkeys(named)), list(dict.fromkeys(lines)), list(dict.fromkeys(left))


def map_pairs(fetcher: tlidb.Fetcher, en_raw: Path) -> Pairs:
    """The Netherrealm's planes and maps (by their links) and its Compasses and Probes (by their place on their page).
    The affixes a map rolls are on no page of tlidb's: they stay in English."""
    named, lines, left = [], [], []
    data = json.loads((tlidb.JSON_DIR / "netherrealm.json").read_text(encoding="utf-8"))
    maps = {m["name"] for plane in data["planes"] for m in plane["maps"]}
    items = {i["name"] for i in data["items"]}
    # A plane's own name: the Area table of the Netherrealm page, in the planes' order.
    areas = [t for t in BeautifulSoup(fetcher.get("Netherrealm"), "html.parser").select("table")
             if [h.get_text(strip=True) for h in t.select("th")] == ["require_flame1", "name"]]
    rows = [r.select("td")[1].get_text(" ", strip=True) for r in areas[0].select("tr") if r.select("td")] if areas else []
    if len(rows) == len(data["planes"]):
        named += zip((p["name"] for p in data["planes"]), rows)
    else:
        left.append("Netherrealm: planes")
    # The Timemarks ("Timemark 8-1"): the first column of a plane's bosses.
    marks = [[r.select("td")[0].get_text(" ", strip=True) for r in BeautifulSoup(html, "html.parser").select_one("table").select("tr") if r.select("td")]
             for html in ((en_raw / "Glacial_Abyss.html").read_text(encoding="utf-8"), fetcher.get("Glacial_Abyss"))]
    if len(marks[0]) == len(marks[1]):
        named += zip(*marks)
    else:
        left.append("Glacial_Abyss: Timemarks")
    for slug, _ in tlidb.NETHERREALM_PLANES:
        theirs = names(BeautifulSoup(fetcher.get(slug), "html.parser"))
        for href, texts in names(BeautifulSoup((en_raw / f"{slug}.html").read_text(encoding="utf-8"), "html.parser")).items():
            named += [(text, theirs[href].most_common(1)[0][0]) for text in texts if text in maps and href in theirs]
    left += sorted(maps - {name for name, _ in named})

    def cards(html: str) -> list[tuple[str, list[str]]]:
        out = []
        for mod in BeautifulSoup(html, "html.parser").select('[data-src="map_modifier"]'):
            texts = [line for div in mod.find_all("div", recursive=False) for line in tlidb.text_lines(div)]
            out.append((mod.find_parent(class_="flex-grow-1").find("a").get_text(" ", strip=True), texts or tlidb.text_lines(mod)))
        return out

    for slug in ("Compass", "Season_Compass", "Probe"):
        ours, theirs = cards((en_raw / f"{slug}.html").read_text(encoding="utf-8")), cards(fetcher.get(slug))
        if len(ours) != len(theirs):
            left.append(f"{slug}: cards")
            continue
        for (name, texts), (name2, texts2) in zip(ours, theirs):
            if name not in items:
                continue
            named.append((name, name2))
            if len(texts) == len(texts2):
                lines += zip(texts, texts2)
            else:
                left.append(f"{name}: lines")
    return list(dict.fromkeys(named)), list(dict.fromkeys(lines)), list(dict.fromkeys(left))


def chart_pairs(fetcher: tlidb.Fetcher) -> Pairs:
    """The Void Chart: its constellations' names and its nodes' lines, by the nodes' ids."""
    named, lines, left = [], [], []
    data = json.loads((tlidb.JSON_DIR / "void_chart.json").read_text(encoding="utf-8"))
    links = names(BeautifulSoup(fetcher.get("Void_Chart"), "html.parser"))
    for chart in data["constellations"]:
        if chart["slug"] in links:
            named.append((chart["name"] + tlidb.CHART_SUFFIX, links[chart["slug"]].most_common(1)[0][0]))
        theirs = tlidb.chart_nodes(fetcher.get(chart["slug"]))
        for node in chart["nodes"]:
            other = theirs.get(node["id"], {"kind": "", "lines": [], "own": []})
            named.append((node["kind"], other["kind"]))
            for part in ("lines", "own"):
                if len(node[part]) == len(other[part]):
                    lines += zip(node[part], other[part])
                else:
                    left += node[part]
    return list(dict.fromkeys(named)), list(dict.fromkeys(lines)), list(dict.fromkeys(left))


def add_chart(code: str, fetcher: tlidb.Fetcher) -> int:
    """--chart: the Void Chart's texts put into the language's file as it is, what it has already kept."""
    path = tlidb.JSON_DIR / "lang" / f"{code}.json"
    out = json.loads(path.read_text(encoding="utf-8"))
    named, lines, left = chart_pairs(fetcher)
    for en, name in named:
        if name and name != en:
            out["names"].setdefault(en, name)
    for en, line in lines:
        made = template(en, line)
        if made is None or other_numbers(en, made[1]):
            left.append(en)
        elif any(made[0]):
            held = [list(made[0]), made[1]]
            known = out["fixed"].setdefault(key(en), [])
            if all(k[0] != held[0] for k in known):
                known.append(held)
        else:
            out["lines"].setdefault(key(en), made[1])
    for part in ("lines", "fixed", "names"):
        out[part] = dict(sorted(out[part].items()))
    path.write_text(json.dumps(out, ensure_ascii=False, indent=0) + "\n", encoding="utf-8", newline="\n")
    print(f"{len(named)} names, {len(lines)} lines, {len(left)} not matched", *left[:20], sep="\n  ")
    return 0


def page_pairs(fetcher: tlidb.Fetcher, file: str, read) -> list[Pairs]:
    """The pages of a json file's entries (hero traits, talent boards, Pactspirits), each read beside its English entry."""
    entries = json.loads((tlidb.JSON_DIR / file).read_text(encoding="utf-8"))
    return [read(entry, fetcher.get(entry["slug"])) for entry in (entries.values() if isinstance(entries, dict) else entries)]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("code", choices=CODES)
    ap.add_argument("--fetch-only", action="store_true")
    ap.add_argument("--en-raw", type=Path, default=tlidb.RAW_DIR)
    ap.add_argument("--chart", action="store_true", help="only add the Void Chart's texts to the file there is")
    args = ap.parse_args()
    tlidb.LANG = CODES[args.code]
    tlidb.RAW_DIR = tlidb.REPO_ROOT / "data" / "raw" / tlidb.LANG
    fetcher = tlidb.Fetcher()
    if args.chart:
        return add_chart(args.code, fetcher)
    slugs = list(dict.fromkeys(pages()))
    lines: dict[str, collections.Counter] = {}
    named: dict[str, collections.Counter] = {}
    tails: list[tuple[str, str]] = []
    unmatched: list[str] = []
    missing = []
    for i, slug in enumerate(slugs, 1):
        try:
            other_html = fetcher.get(slug)
        except RuntimeError as e:
            missing.append(f"{slug}: {e}")
            continue
        if i % 25 == 0:
            print(f"[{i}/{len(slugs)}] {slug}", flush=True)
        if args.fetch_only:
            continue
        english = BeautifulSoup((args.en_raw / f"{slug}.html").read_text(encoding="utf-8"), "html.parser")
        other = BeautifulSoup(other_html, "html.parser")
        theirs = modifiers(other)
        for mod, found in modifiers(english).items():
            for (ours, ours_named), (text, text_named) in zip(found, theirs.get(mod, [])):
                if ours_named and text_named:
                    ours, text = ours_named, text_named
                # Line by line when both break alike, else the whole effect as one.
                pairs = zip(ours, text) if len(ours) == len(text) else []
                if not pairs:
                    unmatched.append(" | ".join(ours))
                for en, line in pairs:
                    made = template(en, line)
                    if made is None:
                        unmatched.append(en)
                    else:
                        if (a := named_tail(en)) and (b := named_tail(line)):
                            named.setdefault(a[0], collections.Counter())[b[0]] += 1
                            tails.append((a[1], b[1]))
                        holds, line = made
                        lines.setdefault((key(en), holds), collections.Counter())[line] += 1
        links = names(other)
        for href, texts in names(english).items():
            if href in links:
                named.setdefault(texts.most_common(1)[0][0], collections.Counter())[links[href].most_common(1)[0][0]] += 1
        ours, theirs_groups = groups(english), groups(other)
        if len(ours) == len(theirs_groups):
            for en, group in zip(ours, theirs_groups):
                named.setdefault(en, collections.Counter())[group] += 1
        ours, theirs_words = words(english), words(other)
        if len(ours) == len(theirs_words):
            for en, word in zip(ours, theirs_words):
                if en and word and not re.search(r"\d", en):
                    named.setdefault(en, collections.Counter())[word] += 1
    skills = json.loads((tlidb.JSON_DIR / "skills.json").read_text(encoding="utf-8"))
    for i, skill in enumerate(skills.values(), 1):
        try:
            fetcher.get(skill["slug"])
        except RuntimeError as e:
            missing.append(f"{skill['slug']}: {e}")
        if args.fetch_only and i % 25 == 0:
            print(f"[{i}/{len(skills)}] {skill['slug']}", flush=True)
    if args.fetch_only:
        tree_pairs(fetcher)
        core_pairs(fetcher)
        slate_pairs(fetcher, args.en_raw)
        follower_pairs(fetcher)
        map_pairs(fetcher, args.en_raw)
        chart_pairs(fetcher)
        for file in ("hero_traits.json", "talent_boards.json", "pactspirits.json"):
            page_pairs(fetcher, file, lambda entry, html: ([], [], []))
    changed = []
    skill_lines: dict[tuple, collections.Counter] = {}
    of_skills: dict[str, collections.Counter] = {}
    of_trees: dict[str, collections.Counter] = {}
    if not args.fetch_only:
        jobs = [(s["slug"], s, tlidb.RAW_DIR, tlidb.LANG) for s in skills.values() if (tlidb.RAW_DIR / f"{s['slug']}.html").exists()]
        with concurrent.futures.ProcessPoolExecutor(max_workers=6) as pool:
            read = list(pool.map(read_skill, jobs, chunksize=20))
        split: list[tuple[str, str]] = []
        trees = [tree_pairs(fetcher), core_pairs(fetcher), slate_pairs(fetcher, args.en_raw), follower_pairs(fetcher),
                 map_pairs(fetcher, args.en_raw), chart_pairs(fetcher)]
        for file, read_page in (("hero_traits.json", trait_pairs), ("talent_boards.json", board_pairs), ("pactspirits.json", pact_pairs)):
            trees += page_pairs(fetcher, file, read_page)
        skill_pages = [*read, module_pairs(fetcher), kept_pairs(fetcher)]
        for page, (pairs, texts, left) in enumerate([*skill_pages, *trees]):
            unmatched += left
            kind = of_skills if page < len(skill_pages) else of_trees
            for en, name in pairs:
                if en and name:
                    kind.setdefault(en, collections.Counter())[name] += 1
            for en, line in texts:
                # One roll of two lines ("a | b"): the app looks each up.
                if " | " in en and en.count(" | ") == line.count(" | "):
                    split += zip(en.split(" | "), line.split(" | "))
                else:
                    split.append((en, line))
        for en, line in split:
            made = template(en, line)
            # A number English does not have: the page was changed since skills.json, and would show a wrong one.
            if made and (new := other_numbers(en, made[1])):
                changed.append(f"{new}: {en} -> {line}")
            elif made is None:
                unmatched.append(en)
            else:
                skill_lines.setdefault((key(en), made[0]), collections.Counter())[made[1]] += 1
    # A core talent's line known only from what names it; and a line gear has too keeps the words matched by its id.
    tail_lines: dict[tuple, collections.Counter] = {}
    for en, line in tails:
        if made := template(en, line):
            tail_lines.setdefault((key(en), made[0]), collections.Counter())[made[1]] += 1
    lines = tail_lines | skill_lines | lines
    if missing:
        print("not fetched:", *missing, sep="\n  ")
    if args.fetch_only:
        return 0

    # Two wordings of one English line: the usual one, unless they put its numbers in another order.
    order = lambda text: re.findall(r"\{\d+\}", text)
    unsure = {k: c for k, c in lines.items() if len(c) > 1 and len({tuple(order(t)) for t in c}) > 1}
    best = {k: min(c, key=lambda t: (-c[t], t)) for k, c in lines.items() if k not in unsure}
    best = {k: t.replace("\\n", "\n") for k, t in best.items()}   # a line break some lines hold as it is written
    fixed: dict[str, list] = {}
    for (line, holds), text in sorted(best.items(), key=lambda e: (e[0][0], [h or "" for h in e[0][1]])):
        if any(holds):
            fixed.setdefault(line, []).append([list(holds), text])
    # tlidb's own menu links the gear types in English on every page: a name left as it is counts for nothing.
    # Some of the Russian names hold their tooltip's line break as it is written, "\\n".
    usual = lambda found: {k: " ".join(min(o, key=lambda t: (-o[t], t)).replace("\\n", " ").split()) for k, c in sorted(found.items()) if (o := {t: n for t, n in c.items() if t != k})}
    skill_names = usual(of_skills)
    all_names = usual(of_trees) | usual(named)
    out = {
        "_comment": f"The game's {args.code} text, from tlidb's /{tlidb.LANG}/ pages (tools/scraper/languages.py), matched by the "
                    "game's modifier ids and by page. Do not edit by hand.",
        "lines": {line: text for (line, holds), text in sorted(best.items(), key=lambda e: e[0][0]) if not any(holds)},
        "fixed": fixed,
        "names": dict(sorted((skill_names | all_names).items())),
        # Skills, tags and stats the game calls something else than the item, trait or talent of that English name.
        "skills": {k: t for k, t in skill_names.items() if all_names.get(k, t) != t},
    }
    path = tlidb.JSON_DIR / "lang" / f"{args.code}.json"
    path.parent.mkdir(exist_ok=True)
    path.write_text(json.dumps(out, ensure_ascii=False, indent=0) + "\n", encoding="utf-8", newline="\n")
    left = sorted({key(u) for u in unmatched} - {line for line, _ in best})
    print(f"{len(out['lines'])} lines, {len(fixed)} fixed ones, {len(out['names'])} names; {len(left)} lines not matched")
    for k in left:
        print("  not matched:", k)
    for c in changed:
        print("  other numbers", c)
    for (line, _), c in sorted(unsure.items(), key=lambda e: e[0][0]):
        print("  two orders:", line, dict(c))
    return 0


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
