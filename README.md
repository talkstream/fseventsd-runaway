# fseventsd high memory and CPU on macOS: why it happens, and the fix without a reboot

`fseventsd` is the macOS service that tells apps which files changed. A healthy one uses a few megabytes, sometimes a few tens. If yours holds hundreds of megabytes or many gigabytes and does not come down, often with a CPU core busy, it has most likely stopped freeing memory. Restarting that one service clears it. Restarting the whole Mac clears it too, if you would rather not use Terminal. Your files are not touched either way.

**The fix.** Open Terminal (Applications, Utilities).

**1. Check.** Paste this line and press Return. It shows the memory of `fseventsd` in its last line, under MEM, and changes nothing:

```sh
top -l 1 -pid "$(pgrep -x fseventsd)" -stats pid,mem
```

**2. Quit what the restart would disturb.** You can open it all again once the restart has worked. [Details](#what-stops-working-after-fseventsd-is-restarted).

- Docker Desktop: it can crash.
- Dev servers and test watchers on Node or Bun: they stop noticing edits, without an error.
- Claude Code sessions: they stop noticing changed settings and hooks. `claude --resume` brings a session back. If one [hangs while closing](https://github.com/anthropics/claude-code/issues/121083), go on to step 3.

Finder and git reconnected by themselves in my tests.

**3. Restart `fseventsd`.** macOS starts a new one by itself. Terminal asks for your Mac password and shows nothing while you type:

```sh
sudo kill -TERM "$(pgrep -x fseventsd)"
```

- **Check that it worked:** Terminal prints nothing when it goes well. Run the line from step 1 again. A bloated `fseventsd` can take half a minute to exit; once MEM is a few megabytes, open everything again. Only if nothing has changed after a minute, force it. That erases the on-disk history of file events (macOS uses it to find changes faster; your documents and photos are not in it): `sudo kill -9 "$(pgrep -x fseventsd)"`.
- **Why it happens:** a bug in macOS, in effect a memory leak, not in your apps. `fseventsd` keeps recent file events in a table and removes old ones in cleanup passes. After 8,388,607 passes the cleanup stops. Once the table is at its largest size, old events are never removed, and memory and CPU use climb until `fseventsd` is restarted. Builds, tests and coding agents only make it happen sooner. [Evidence](docs/cause.md).
- **It can come back** after days or weeks. Apple has not fixed it as of macOS 27.3.1 (checked on 28 December 2026). Posts on Apple's developer forum report the same code in 15.7.9 and 26.7.1. To restart `fseventsd` before the cleanup stops, see [Prevent it](#prevent-it).

## Do you have it?

| What `fseventsd` shows | What it means |
|---|---|
| up to 200 MB | Fine. A rise to a hundred or so can drain by itself, and Apple's soft limit of 30 MB changes nothing. |
| 200 MB to 1 GB | Look again in an hour. If it stays or grows, [restart it](#how-to-restart-fseventsd). |
| more than 1 GB | The runaway. [Restart it](#how-to-restart-fseventsd). |
| busy CPU, normal memory | Probably something else: a program writing files in a loop. Find that program first. |

Read MEM in `top`, or Memory in Activity Monitor (View, All Processes). `ps` understates it, because it leaves out compressed memory.

This script does the check for you. It needs no sudo, changes nothing, and prints `OK`, `WARN` or `RUNAWAY`:

```sh
curl -fsSLO https://raw.githubusercontent.com/talkstream/fseventsd-runaway/main/fseventsd-check.sh
bash fseventsd-check.sh
```

## How to restart fseventsd

First quit Docker Desktop, dev servers, test watchers and Claude Code sessions ([why](#what-stops-working-after-fseventsd-is-restarted)). Then this line is enough: `sudo kill -TERM "$(pgrep -x fseventsd)"`. [`fseventsd-restart.sh`](fseventsd-restart.sh) does the same with more care:

1. It lists what to quit and waits until you press Return.
2. It saves a report (memory, a list of the event history, a sample) in a new `fseventsd-evidence-…` folder in your home folder. Nothing leaves your Mac. If it cannot save the list, it restarts nothing and says so; `--no-evidence` skips the report.
3. It sends SIGTERM and waits up to a minute.
4. Only if the old process is still there does it use SIGKILL (`kill -9`), which erases the event history.

```sh
curl -fsSLO https://raw.githubusercontent.com/talkstream/fseventsd-runaway/main/fseventsd-restart.sh
sudo bash fseventsd-restart.sh
```

`sudo launchctl kickstart -k system/com.apple.fseventsd` is refused with `Operation not permitted while System Integrity Protection is engaged`. Leave that protection (SIP) on; the fix does not need it off.

## What stops working after fseventsd is restarted

| Program | After the restart | What to do | Source |
|---|---|---|---|
| Claude Code sessions already open | do not notice changed settings and hooks | quit before the restart, `claude --resume` after it. If it is too late for that, do both now | my tests in a VM, headless, 10 of 10 (2.1.358) |
| Node and Bun `fs.watch`: dev servers, test watchers | silent, no error | stop them before the restart and start them again after it. If it is too late for that, restart them now; opening any new watch in the same program also revives the old ones | my tests in a VM, 8 of 8 |
| Docker Desktop | crashed within minutes | quit it before the restart and open it afterwards. If it has already crashed, choose Quit: the other button, "Reset to factory defaults", deletes your containers, images and volumes | [one user](https://github.com/docker/desktop-feedback/issues/938), 3 times out of 3 |
| Finder, git with `fsmonitor`, `fswatch` | reconnected by themselves | nothing | my tests |

I have not tested design or cloud-sync apps. If an app stops noticing changed files, quit it and open it again. On [one Mac with Xcode](https://github.com/anthropics/claude-code/issues/98769) a restart brought up a request to enable a system extension; "Not now" is fine. Whether the next Time Machine backup takes longer, I have not measured.

## Why fseventsd uses so much memory

`fseventsd` cleans its event table in passes and counts them in a number that only grows. At 8,388,607 passes the number reaches its limit and the cleaning stops. Two things set it back to zero: a restart of `fseventsd`, and the table doubling in size.

So at first a stop usually does little harm: events pile up, the table doubles, the cleaning starts again. That can happen six times at most. At the largest size nothing starts it again, every old event stays in memory, and `fseventsd` may write this line to the log:

```
event table has grown too large. (filled 196608 / mask 0x3ffff)
```

The code addresses and both tests are in [docs/cause.md](docs/cause.md).

## Prevent it

Only Apple can fix the bug. You can get ahead of it by restarting `fseventsd` before its cleanup stops for good. It has up to seven rounds of 8,388,607 passes, one for each table size. The passes cannot be read on a normal Mac, but the context switches of `fseventsd` grow with them ([about 2.6 per pass on mine](docs/cause.md#how-wear-shows-from-outside), so about 150 million in all). The CSW column shows them, without sudo, and a restart sets them to zero:

```sh
top -l 1 -pid "$(pgrep -x fseventsd)" -stats pid,csw,mem
```

- **Plan a restart at about 80 million,** in a quiet minute and not during a Time Machine backup. First quit Docker Desktop, dev servers, test watchers and Claude Code sessions ([why](#what-stops-working-after-fseventsd-is-restarted)), then run `sudo kill -TERM "$(pgrep -x fseventsd)"`. My three runaways came at roughly 120 to 164 million, reconstructed from logs. That is one Mac, so it is a rule of thumb. A higher number does not mean `fseventsd` is broken; memory shows that. `fseventsd-check.sh` prints both.
- **Simpler: restart the Mac once a week.** Here an ordinary week adds 36 million and the heaviest about 100 million. Once a week is not enough for everyone: in [claude-code#98769](https://github.com/anthropics/claude-code/issues/98769) people who run many agents and test suites had a runaway within 3 to 5 days of a start. Then go by the number, not by the calendar. For light use I have no data.
- **Fewer small file events postpone it:** fewer throwaway copies of whole projects in tests. Closing programs that watch files hardly helps ([measured](docs/cause.md#how-wear-shows-from-outside)).
- **What does not help:** a separate volume, a RAM disk, or `.fseventsd/no_log`. One `fseventsd` serves every volume.

## Has Apple fixed it? Which macOS versions have the bug

No. As of macOS 27.3.1 (checked on 28 December 2026) Apple has not fixed `fseventsd`, and no release with a fix has been named.

| macOS | Status of the bug |
|---|---|
| 27.3 and 27.3.1 | in the code; [I checked the binary](docs/cause.md#in-the-code) |
| 27.0, 27.0.1, 27.2.1 | `fseventsd` ran away on my Mac |
| 27.2, 26.7, 26.6.2, 26.5.1 | the same runaway, reported by others in [claude-code#98769](https://github.com/anthropics/claude-code/issues/98769) |
| 26.7.1, 15.7.9 | the same code, found by others ([forum thread 849819](https://developer.apple.com/forums/thread/849819)) |
| 27.4 beta | not checked; its release notes do not mention it |

Reported to Apple as FB25046068; [others reported it too](docs/cause.md#reported-to-apple).

## Questions

### What is fseventsd on my Mac? Is it a virus?
No, `fseventsd` is a part of macOS. It records which files changed, so that Finder, Spotlight, Time Machine and developer tools do not have to search the whole disk.

### Can I kill fseventsd? Is it safe?
Yes. First quit Docker Desktop, dev servers, test watchers and Claude Code sessions, because they can crash or stop noticing file changes ([details](#what-stops-working-after-fseventsd-is-restarted)). Then use `sudo kill -TERM`; macOS starts a new `fseventsd` at once. In my tests SIGTERM kept the event history on disk and SIGKILL (`kill -9`) erased it.

### Can I disable fseventsd or delete the .fseventsd folder?
Do not. Without `fseventsd` apps miss file changes, and deleting `.fseventsd` does not free the memory, because the running process holds it. A `.fseventsd` folder on a USB stick is the same kind of history and does no harm.

### Is it Claude Code, or Docker?
No, the bug is in `fseventsd`. Coding agents, containers, builds and tests make many file events and bring it on sooner. Removing one of them does not cure it.

### Why does fseventsd use a lot of CPU when its memory is normal?
Usually because a program is writing files in a loop. `sudo fs_usage -w -f filesys` shows which one; press Control-C to stop it. Restarting `fseventsd` does not stop that program. If no program stands out, [restart `fseventsd`](#how-to-restart-fseventsd) anyway: in one reported case the CPU was high with the cleanup stopped and the table not yet at its largest size, and a restart cleared it.

## What is here

- [`fseventsd-check.sh`](fseventsd-check.sh): the check, no sudo. `--json` for scripts, `--fast` skips the CPU sample.
- [`fseventsd-restart.sh`](fseventsd-restart.sh): what to quit, a report, then a careful restart. Needs sudo.
- [Claude Code plugin](plugin/fseventsd-health/README.md): warns at every session start while `fseventsd` is bloated, and never restarts anything. Claude Code 2.1.352 and later warns about it too, when you run `/doctor`.

  ```
  /plugin marketplace add talkstream/fseventsd-runaway
  /plugin install fseventsd-health@fseventsd-runaway
  ```
- [Cause and evidence](docs/cause.md), [steps to reproduce it in a VM](repro/README.md), and [the October 2026 investigation](docs/october-2026-investigation.md).

## What is proven, and what is not

- **Proven in a VM (macOS 27.3):** under a synthetic load the cleanup stopped by itself four times in one night, each time at exactly 8,388,607 passes. With the table at its largest size, changing only that counter made memory grow, and setting it back brought memory down.
- **Not shown in my VM:** a full runaway at the largest table without touching the counter. rossc719, who opened the forum thread, saw exactly that on a live Mac on 6 October 2026: counter at its limit, largest table, and memory from 26.6 MB to 2.31 GB in about six minutes. On my Mac the line `event table has grown too large` appeared in the log at the start of a real runaway on 6 December 2026.
- **Not confirmed by Apple:** an Apple engineer wrote "there are definitely bugs here" on the forum, but not that this is the cause.

## Credit

The cause was first found by rossc719, who opened [Apple Developer Forums thread 849819](https://developer.apple.com/forums/thread/849819) (FB25090184), read the counter on a live Mac and saw it stop at exactly this value. The author of FB25224901 found the same code in 15.7.9, and [Hixie](https://github.com/Hixie/contraptions/tree/main/fseventsd-watchdog) published the same analysis for 26.6.2 (FB25346707). [GustavoWidman](https://github.com/GustavoWidman/nix/pull/252) and [leonsilicon](https://github.com/leonsilicon/fseventsd-guard) confirmed it by experiment before me. Many people measured it in [claude-code#98769](https://github.com/anthropics/claude-code/issues/98769).

MIT license. If your numbers differ, please [open an issue](https://github.com/talkstream/fseventsd-runaway/issues).
