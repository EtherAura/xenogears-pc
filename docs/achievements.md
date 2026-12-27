English | [日本語](achievements-ja.md)

# Achievements

The port can earn the achievements of the PlayStation game on your own
[RetroAchievements](https://retroachievements.org) account, in its **casual**
mode. The feature is **off** by default and contacts no server until you turn
it on and sign in.

Hardcore mode and leaderboards are not available to ports.

## Setup and discs

You need a RetroAchievements account, an internet connection when you start
a playing session, and the **original US discs** (SLUS-00664).

In **Game setup**, choose your preset first. Set **Achievements** to
**Casual**, then select **Sign in** under **Account**. You can also turn
achievements on during play in **F1 → System → Achievements**. You can
keep playing without restarting the game.

After you turn achievements on, the game shows a progress summary or a
service notice once. Future launches stay quiet. You still get a
notification when you earn an achievement. **View achievements** shows
unlocked, in-progress, locked and unsynced entries with their points and
progress.

Your display language and game text can stay: a translation chosen under
**F1 → Language & text → Language** ([Translations and mods](translations.md))
works on top of the original US discs, though one achievement reads dialogue
window widths and may behave differently with translated text. Japanese discs
(SLPS-01160) and most patched discs have no RetroAchievements set yet; on
those discs the menu notes that achievements require the original US discs.

Achievements also need the build's state schema (included in every release
package). Self-built copies compiled with `-DXG_STATE_SCHEMA=OFF` keep
achievements disabled and note that they are not available in that build.

## Privacy and what is sent

- **While off, or while you are not signed in:** nothing is sent.
- **While on and signed in:** the port sends RetroAchievements your user name
  and sign-in key, a fingerprint (hash) of your disc's program, the
  achievements you earn and when, a ping every two minutes showing that you
  are playing, and a short line on where you are in the story if the set
  includes one. RetroAchievements also sees your IP address, the port's
  version and your operating system, and shows your play on your profile.
- **This project receives none of this.** RetroAchievements'
  [terms](https://retroachievements.org/terms) apply.
- **Updates stay separate.** The opt-in update check
  ([Updates](building.md#updates)) sends nothing about you or your account.

## Sign-in key, backups and portable copies

Your password is sent once over HTTPS to `retroachievements.org` when you sign
in and is never saved. The port stores only your user name and a sign-in key
in a dedicated file, `achievements.key`, inside your
[save folder](gameplay.md#where-your-files-are) (owner-readable only, mode
`0600`, on Linux, FreeBSD and Android) until you choose **Sign out** under
**F1 → System → Achievements**. Signing out deletes `achievements.key` from
your device while leaving your RetroAchievements account and earned
achievements untouched.

- **Saves backups** (**Memory cards → Backup**) leave out `achievements.key`, pending
  unlocks (`achievements-pending.txt`) and cached badge pictures
  (`achievements-badges/`), both when exporting and when restoring.
- **Logs and crash reports** never include your password, sign-in key or user
  name.
- **Portable copies** (`portable.txt` / `userdata/`) keep `achievements.key`
  inside that portable folder; sign out or remove the file before sharing the
  folder.
- **Android** keeps `achievements.key` inside the app's private internal
  storage (`allowBackup` is off) and uses non-suggestion username and hidden
  password keyboard modes for sign-in.

## Playing, save states and offline play

- **Extra modes and online play:** achievements pause automatically while you
  play Battle arena, versus battles, Boss gauntlet, standalone minigames,
  gallery scene replays or online matches, and resume where they left off when
  you return to your game.
- **Save states, rewind and battle retry:** in-progress achievement state is
  stored inside save states and rewind snapshots and restored on battle retry.
  Loading an older state without that data resets in-flight counters cleanly.
- **Lost connection:** starting a session requires an internet connection. If
  your connection drops while you are already playing, unlocks are saved
  locally in `achievements-pending.txt` and sent once you reconnect or at your
  next sign-in (up to 14 days).

## Reporting problems

If an achievement does not unlock or unlocks unexpectedly, report it on
[our issue tracker](https://github.com/EtherAura/xenogears-pc/issues), not as
a RetroAchievements ticket: the RetroAchievements team cannot fix problems in
this port.

## Third-party library

Achievements use [rcheevos](https://github.com/RetroAchievements/rcheevos)
under the MIT licence. Its licence text is included in
**F1 → System → About** and shipped as `LICENSE-rcheevos.txt` with every
release package.

This port is not affiliated with or endorsed by RetroAchievements.
