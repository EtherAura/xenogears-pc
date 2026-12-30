English | [日本語](achievements-ja.md)

# Achievements

Earn PlayStation achievements on your
[RetroAchievements](https://retroachievements.org) account in **Casual**
mode. Achievements start **Off**. This port has no hardcore mode or
leaderboards.

## Setup and discs

You need a RetroAchievements account, an internet connection when you start
a playing session, and the **original US discs** (SLUS-00664).

In **Game setup**, open **Achievements** and choose **Casual**, then select
**Sign in** under **Account**. A preset doesn't change this setting. You
can also turn achievements on during play in **F1 → System →
Achievements**. You can keep playing without restarting the game.

The first time the list loads after you switch to **Casual**, you see a
summary or a service notice. **View achievements** shows what you've earned,
what's in progress, what's locked and what's waiting to sync. You also get a
notice when you earn one.

You can keep your display language and choose a translation under
**F1 → Language & text → Language** ([Translations and mods](translations.md)).
Start from the original US discs. Japanese discs (SLPS-01160) are
unsupported. If a patched disc isn't recognised, the game asks for the
original US discs.

If you build the game yourself, you need HTTPS support and the matching
`.xgschema` file. Building with `-DXG_STATE_SCHEMA=OFF` disables achievements.

## Privacy and what is sent

- **Off:** the game sends nothing to RetroAchievements.
- **Casual:** signing in sends your user name and password or saved key.
  The service receives a fingerprint of the disc's program, what you earn
  and when, and a message every two minutes while you play. This can include
  your place in the story. The service also sees your IP address, the port's
  version and your operating system.

- **This project receives none of this.** RetroAchievements'
  [terms](https://retroachievements.org/terms) apply.
- The optional [update check](building.md#updates) is separate and sends
  no achievement account details.

## Sign-in key, backups and portable copies

Your password goes to `retroachievements.org` over HTTPS at sign-in and is
never saved. The game saves your user name and a sign-in key in
`achievements.key` in your [save folder](gameplay.md#where-your-files-are)
(owner access only on Linux, FreeBSD and Android). Turning achievements off
keeps the key. To remove it, choose **Sign out** under
**F1 → System → Achievements**. If the game says the key is still there,
choose **Sign out** again. You keep your account and earned achievements.

- On Android, **Memory cards → Backup** skips `achievements.key`, unsent unlocks
  (`achievements-pending.txt`) and badge pictures (`achievements-badges/`)
  when saving and restoring.
- The game leaves sign-in details out of achievement logs. Check reports
  before sharing them.
- **Portable copies** keep the key in the portable save folder (normally
  `userdata/`). Sign out before sharing a copy. Pending unlocks also
  contain your user name.
- **Android** stores the key in private app storage with automatic backup
  disabled. The sign-in form asks the keyboard to skip suggestions and hides
  your password.

## Playing, save states and offline play

- **Extra modes and online play:** progress pauses during Battle arena,
  versus battles, Practice battle, Bestiary fights, Boss gauntlet, standalone
  minigames, scene replays and online matches. It resumes when you return to
  your game. Achievements also pause in the Debug menu and games started
  from it, until you reach the title screen, load a card save or restart.
- **Save states, rewind and battle retry** restore progress saved with them.
  A state without this data resets the counters.
- **Lost connection:** you need a connection to start. If it drops during
  play, the game keeps unsent unlocks in `achievements-pending.txt`. It
  retries when you reconnect or sign in to the same account within 14 days.

## Reporting problems

If an achievement fails to unlock or unlocks unexpectedly, please report it
on [our issue tracker](https://github.com/EtherAura/xenogears-pc/issues).

## Third-party library

Achievements use [rcheevos](https://github.com/RetroAchievements/rcheevos)
under the MIT licence. Read it in **F1 → System → About → Licences**.
The Windows and Linux archives also include `LICENSE-rcheevos.txt`.

This port is not affiliated with or endorsed by RetroAchievements.
