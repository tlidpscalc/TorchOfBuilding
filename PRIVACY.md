# Privacy

TorchOfBuilding works offline. It sends something over the internet only in the cases below, and only to its
own feedback service (a Cloudflare Worker run by the TorchOfBuilding maintainer; its code is in [`worker/`](worker/)).
Apart from that, it talks to TLI Companion only when you use its build links (below), and asks GitHub for the list of
releases to look for updates (see the end).

## Bug reports (Help → Report a bug)

Only when you press **Send**. A report becomes a **public issue** on
[GitHub](https://github.com/tlidpscalc/TorchOfBuilding/issues) and holds:

- what you type (title, what happened, what you expected),
- the app's version, your Windows version and the DPS the app showed,
- if ticked: your build file and a picture of the TorchOfBuilding window (both public, linked from the issue),
- the random install id described below (kept with the report, not shown in the issue).

The report's title, text, version and issue link are also posted to the TorchOfBuilding Discord server.

The same report is offered after the app closed unexpectedly; nothing is sent unless you send it. It can then also hold,
if ticked:

- the crash record, shown in full before you send it: the kind of error, its message, and the places in the program that
  led to it (names of program files such as `TorchOfBuilding.exe` with a number each; no folders and nothing you typed),
- the unsaved build you had open before the crash, instead of the one open now.

## Suggested translations (Settings → General, in a language other than English)

Only when you press **Send** in **Suggest a better translation**. It is handled as a bug report is: a **public issue** on
GitHub, also posted to the TorchOfBuilding Discord server. It holds the text, your better wording and note, the language,
the app's version and your Windows version; the random install id is kept with it, not shown. No build and no picture.

## Sharing builds (off unless you say yes)

The app asks once. With your yes (changeable any time under **Settings → Privacy → Share builds to improve the calculator**),
each time you save a build or import one from the game it sends:

- the build file and its DPS, hero and main skill,
- the affix lines the calculator could not read,
- after **Import from game**: what the import could not read (for example an unknown item id), and the numbers of
  your in-game character sheet that the game wrote to its log (Damage, Crit, Speed, ... as the game shows them).

This tells us which affixes and items players use that TorchOfBuilding does not handle yet, and where its numbers
differ from the game's. Builds you share are not published. The maintainers look through them in a private tool on
their own PC, grouped by the random install id described below, so the saves of one build show together.

## Build links (TLI Companion)

Short build links are made and stored by **TLI Companion** ([tlicompanion.com](https://tlicompanion.com)), a site run
by another developer, not by TorchOfBuilding. The app uses it only when you ask:

- **Import / Share → Share as link**, and only when you press **Create link**: it uploads the build's share code
  (the whole build file, including your Config, notes and dummy runs if the build has any) and the title and name in
  the window (the title starts as the build's file name, without its folder; change it there if you like). If the build
  has Build Snapshots and **With its snapshots** is ticked, every snapshot goes with it: its name, note and date, and
  the whole build as it was then, so notes or dummy runs you have deleted since may still be in an older one. Untick it
  to share only the build as it is now. **Anyone with the link can see the build.** No install id or API key is sent. The app keeps the link's
  delete key on your PC, so **Remove link** can take it down again; TLI Companion's own terms and privacy apply to
  what it stores.
- **Publish it publicly in TLI Companion's build section**, in the same window and off each time you open it: once the link
  is made, your browser opens its page on tlicompanion.com with the link's delete key after the `#`, which shows that
  page the link is yours. You log in there and confirm; until you do, the build is not public there.
- **Import / Share → Import share code or link**, when you paste a link: it fetches that build's share code from
  tlicompanion.com. Nothing about you or your builds is sent; TLI Companion sees the request as it sees any visit.
- **Upgrades → Crafting cost**, only while you have it ticked (it is off at first): the app gets TLI Companion's list of
  Auction House prices when you open the tab, at most once an hour. Nothing about you or your builds is sent; TLI
  Companion sees the request as it sees any visit.
- **Open in TorchOfBuilding** buttons on websites (`torchofbuilding://import/...` links): a link holding a TLI
  Companion build id is fetched from tlicompanion.com as above; one holding a share code is read on your PC. To make
  these links work, the app adds an entry for them under your Windows user's registry
  (`HKEY_CURRENT_USER\Software\Classes\torchofbuilding`) when it starts; **Settings → General → Open torchofbuilding:// links
  from websites** turns that off and removes it.

## What is never sent

- Your game log (`UE_game.log`). The app reads it on your PC; only what it imported into the build can be shared, as
  above.
- Your name, your character's name, your account or anything from your PC other than the above.

## What is stored, and for how long

- **No IP addresses.** The service does not keep request logs; Cloudflare, which runs it, handles the connection
  as for any website ([Cloudflare's privacy policy](https://www.cloudflare.com/privacypolicy/)).
- Uploads carry a **random install id** the app makes on your PC. It shows which uploads came from the
  same install, so one player saving the same build often counts once and the saves of one build can be seen together.
  It is not linked to you.
- Shared builds and counts of unreadable lines are kept while TorchOfBuilding is developed. Reports stay as GitHub
  issues.

## Update checks

When it starts and every hour while it is open (switch it off under **Settings → General → Check for updates**), and whenever you choose
**Help → Check for updates**, the app asks GitHub's public release list whether a newer version exists. Nothing about
you or your builds is sent; GitHub sees the request as it sees any visit
([GitHub's privacy statement](https://docs.github.com/site-policy/privacy-policies/github-general-privacy-statement)).
An update downloads the new version from GitHub and checks it against its published checksum before anything is
replaced.

## Download buttons

The download buttons on the GitHub page go through the feedback service, which sends your browser on to the newest file
on GitHub. It stores nothing about you or the download.

## Removing your data

Open an issue, or ask the maintainer through GitHub, with your install id (**Settings → Privacy → Copy my install id**), and its
uploads will be deleted.
